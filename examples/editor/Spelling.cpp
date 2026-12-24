#include "Spelling.hpp"
#include "Text.hpp"
#include <spellcheck.h>
#include <algorithm>
#include <cmath>

using namespace composia;

namespace editor {
namespace {
constexpr std::chrono::milliseconds typingPause{250};

wil::com_ptr<ISpellChecker> make_checker() {
    wil::com_ptr<ISpellCheckerFactory> factory;
    if (FAILED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put())))) { return {}; }
    wchar_t user[LOCALE_NAME_MAX_LENGTH]{};
    GetUserDefaultLocaleName(user, ARRAYSIZE(user));
    for (const wchar_t* locale : {static_cast<const wchar_t*>(user), L"en-US"}) {
        BOOL supported{};
        wil::com_ptr<ISpellChecker> checker;
        if (SUCCEEDED(factory->IsSupported(locale, &supported)) && supported && SUCCEEDED(factory->CreateSpellChecker(locale, checker.put()))) { return checker; }
    }
    return {};
}

std::vector<Misspelling> misspellings(ISpellChecker& checker, const std::wstring& text) {
    std::vector<Misspelling> found;
    wil::com_ptr<IEnumSpellingError> errors;
    if (FAILED(checker.Check(text.c_str(), errors.put()))) { return found; }
    for (wil::com_ptr<ISpellingError> error; errors->Next(error.put()) == S_OK;) {
        ULONG start{}, length{};
        CORRECTIVE_ACTION action{};
        if (FAILED(error->get_StartIndex(&start)) || FAILED(error->get_Length(&length)) || FAILED(error->get_CorrectiveAction(&action))) { continue; }
        Misspelling mark{static_cast<long>(start), static_cast<long>(start + length)};
        wil::unique_cotaskmem_string correction;
        if (action == CORRECTIVE_ACTION_REPLACE && SUCCEEDED(error->get_Replacement(correction.put())) && correction) { mark.correction = correction.get(); }
        // Deleting a repeated word is left to the writer.
        if (action != CORRECTIVE_ACTION_DELETE && length) { found.push_back(std::move(mark)); }
    }
    return found;
}
}

Spelling::Spelling(Application& app) : app_(app), worker_([this](std::stop_token stop) { work(stop); }) {}
Spelling::~Spelling() = default;   // Where ISpellChecker is complete.

void Spelling::add(Task task) {
    {
        const std::scoped_lock lock{mutex_};
        if (task.check) { std::erase_if(tasks_, [](const Task& waiting) { return waiting.check; }); }
        tasks_.push_back(std::move(task));
    }
    wake_.notify_one();
}

void Spelling::check(std::wstring text, Reply reply) {
    // The guard is made here, on the thread that ends the lifetime.
    add({true, [this, text = std::move(text), answer = lifetime_.guard(std::move(reply))](ISpellChecker& checker) mutable {
        app_.post([answer = std::move(answer), found = misspellings(checker, text)]() mutable { answer(std::move(found)); });
    }});
}

void Spelling::learn(std::wstring word) {
    add({false, [word = std::move(word)](ISpellChecker& checker) { LOG_IF_FAILED(checker.Add(word.c_str())); }});
}
void Spelling::ignore(std::wstring word) {
    add({false, [word = std::move(word)](ISpellChecker& checker) { LOG_IF_FAILED(checker.Ignore(word.c_str())); }});
}

std::vector<std::wstring> Spelling::suggest(const std::wstring& word, std::size_t most) {
    if (!checker_) { checker_ = make_checker(); }
    std::vector<std::wstring> words;
    wil::com_ptr<IEnumString> list;
    if (!checker_ || FAILED(checker_->Suggest(word.c_str(), list.put()))) { return words; }
    for (wil::unique_cotaskmem_string next; words.size() < most && list->Next(1, next.put(), nullptr) == S_OK;) { words.emplace_back(next.get()); }
    return words;
}

void Spelling::work(std::stop_token stop) {
    const auto com = wil::CoInitializeEx_failfast(COINIT_MULTITHREADED);
    wil::com_ptr<ISpellChecker> checker;
    std::unique_lock lock{mutex_};
    while (wake_.wait(lock, stop, [this] { return !tasks_.empty(); }) && !stop.stop_requested()) {
        auto task = std::move(tasks_.front());
        tasks_.pop_front();
        lock.unlock();
        if (!checker) { checker = make_checker(); }
        if (checker) { task.run(*checker); }
        lock.lock();
    }
}

Proofreader::Proofreader(Application& app, Spelling& spelling) : spelling_(spelling), pause_(app, [this] { check(); }) {}

void Proofreader::attach(std::shared_ptr<TextBox> field) {
    if (field == field_) { return; }
    field_ = std::move(field);
    found_.clear();
    checkedAt_.reset();
    typedAt_ = -1;
    ++revision_;
    pause_.stop();
    if (!field_) { return; }
    length_ = length_of(*field_);
    pause_.start(std::chrono::milliseconds{1});
}

void Proofreader::text_changed() {
    if (!field_) { return; }
    ++revision_;
    const auto length = length_of(*field_);
    const auto grown = static_cast<long>(length) - static_cast<long>(length_);
    length_ = length;
    // The caret stands behind the edit. Marks after it move, marks it touched go.
    const long caret = field_->selection().end, before = std::min(caret, caret - grown);
    std::erase_if(found_, [&](const Misspelling& m) { return m.end >= before && m.start <= caret - std::max(0L, grown); });
    for (auto& mark : found_) { if (mark.start >= before) { mark.start += grown; mark.end += grown; } }
    typedAt_ = -1;
    // Fast typing reports a few characters at once. More than that was pasted.
    if (grown >= 1 && grown <= 4 && caret > 1) {
        const auto typed = text_range(*field_, caret - 1, caret);
        if (!typed.empty() && !iswalnum(typed[0]) && typed[0] != L'\'') { typedAt_ = caret - 1; }
    }
    // A finished word is worth correcting before the next one hides it.
    pause_.start(typedAt_ >= 0 && autocorrect_ ? std::chrono::milliseconds{1} : typingPause);
}

void Proofreader::view_changed() {
    if (field_ && !pause_.running()) { pause_.start(typingPause); }
}

void Proofreader::check() {
    if (!field_ || field_->bounds().height <= 0) { return; }
    const auto b = field_->bounds();
    POINT scrolled{};
    field_->send(EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrolled));
    checkedAt_ = layout::Point{static_cast<float>(scrolled.x), static_cast<float>(scrolled.y)};
    POINTL top{0, 0}, bottom{std::lround(b.width), std::lround(b.height)};
    const auto first = static_cast<long>(field_->send(EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&top)));
    const auto last = static_cast<long>(field_->send(EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&bottom)));
    // Whole words, with enough around them for the checker to see a repeated word or a sentence.
    const long from = std::max(0L, first - 200), to = std::min(static_cast<long>(length_), last + 200);
    auto text = text_range(*field_, from, to);
    const auto skip = from ? std::min(text.find_first_of(L" \t\r"), text.size()) : 0;
    if (to < static_cast<long>(length_)) { text.resize(std::min(text.find_last_of(L" \t\r") + 1, text.size())); }
    text.erase(0, std::min(skip, text.size()));
    if (text.empty()) { return; }
    std::ranges::replace(text, L'\r', L'\n');
    spelling_.check(std::move(text), [this, start = from + static_cast<long>(skip), revision = revision_, field = std::weak_ptr{field_}](auto found) {
        if (field.lock() == field_ && field_) { take(start, revision, std::move(found)); }
    });
}

void Proofreader::take(long from, std::size_t revision, std::vector<Misspelling> found) {
    if (revision != revision_) { return; }   // Written over meanwhile. The next pause checks again.
    for (auto& mark : found) { mark.start += from; mark.end += from; }
    if (autocorrect_ && typedAt_ >= 0 && field_->focused() && !field_->composing()) {
        const auto slip = std::ranges::find_if(found, [&](const Misspelling& m) { return m.end == typedAt_ && !m.correction.empty(); });
        if (slip != found.end()) {
            const auto caret = field_->selection();
            const auto by = static_cast<long>(slip->correction.size()) - (slip->end - slip->start);
            typedAt_ = -1;
            // An edit of its own, so one undo brings back what was typed.
            field_->select(slip->start, slip->end);
            field_->replace_selection(slip->correction);
            field_->select(caret.start + by, caret.end + by);
            return;
        }
    }
    if (found != found_) {
        found_ = std::move(found);
        field_->invalidate();
    }
}

void Proofreader::forget(const std::wstring& word) {
    if (!field_) { return; }
    std::erase_if(found_, [&](const Misspelling& m) { return text_range(*field_, m.start, m.end) == word; });
    field_->invalidate();
    pause_.start(typingPause);
}

const Misspelling* Proofreader::at(long position) const noexcept {
    const auto mark = std::ranges::find_if(found_, [&](const Misspelling& m) { return position >= m.start && position <= m.end; });
    return mark == found_.end() ? nullptr : &*mark;
}

void Proofreader::draw(ScopedSurfaceDraw& draw, std::uint32_t rgb) {
    if (!field_) { return; }
    // Every scroll paints. So does the first layout, which a check needs too.
    POINT scrolled{};
    field_->send(EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrolled));
    if (!checkedAt_ || checkedAt_->x != static_cast<float>(scrolled.x) || checkedAt_->y != static_cast<float>(scrolled.y)) { view_changed(); }
    if (found_.empty()) { return; }
    const long caret = field_->focused() ? field_->selection().end : -1;
    const float line = std::round(field_->options().fontSize * 1.17f), height = field_->bounds().height;
    auto* brush = draw.solid_brush(rgb);
    for (const auto& mark : found_) {
        if (mark.end == caret) { continue; }   // Still being typed.
        POINTL from{}, to{};
        field_->send(EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&from), mark.start);
        field_->send(EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&to), mark.end);
        const float y = static_cast<float>(from.y) + line;
        if (to.y != from.y || to.x <= from.x || y < 0 || y > height + line) { continue; }
        bool up{};
        for (float x = static_cast<float>(from.x), end = static_cast<float>(to.x); x < end; x += 2, up = !up) {
            draw.context()->DrawLine({x, y + (up ? 0 : 1.5f)}, {std::min(x + 2, end), y + (up ? 1.5f : 0)}, brush, 1);
        }
    }
}
}
