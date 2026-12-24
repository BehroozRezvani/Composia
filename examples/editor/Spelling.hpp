#pragma once

#include "Theme.hpp"
#include <composia/Application.hpp>
#include <composia/Lifetime.hpp>
#include <composia/Timer.hpp>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct ISpellChecker;

namespace editor {

struct Misspelling {
    long start{}, end{};
    std::wstring correction{};   // Set for a slip Windows would fix without asking, such as "teh".
    bool operator==(const Misspelling&) const = default;
};

// Windows' spell checker on a worker thread. Without a dictionary for the user's language or
// English it finds nothing.
class Spelling {
public:
    explicit Spelling(composia::Application&);
    ~Spelling();
    using Reply = std::function<void(std::vector<Misspelling>)>;
    // Offsets in the reply are relative to the text. A newer check drops one still waiting.
    void check(std::wstring text, Reply);
    // On the calling thread: a menu is about to show them.
    [[nodiscard]] std::vector<std::wstring> suggest(const std::wstring& word, std::size_t most);
    void learn(std::wstring word);    // Adds it to the user's dictionary in Windows.
    void ignore(std::wstring word);   // Until the editor closes.

private:
    struct Task { bool check; std::function<void(ISpellChecker&)> run; };
    void add(Task);
    void work(std::stop_token);
    composia::Application& app_;
    composia::Lifetime lifetime_;
    wil::com_ptr<ISpellChecker> checker_;   // For suggest.
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Task> tasks_;
    std::jthread worker_;
};

// Marks the visible misspellings of one document at a time. It checks what is on screen once
// typing pauses, and moves the marks along with an edit until then.
class Proofreader {
public:
    Proofreader(composia::Application&, Spelling&);
    // Null for a document that is not checked.
    void attach(std::shared_ptr<composia::TextBox>);
    void set_autocorrect(bool value) noexcept { autocorrect_ = value; }
    void text_changed();
    void view_changed();
    void draw(composia::ScopedSurfaceDraw&, std::uint32_t rgb);
    [[nodiscard]] const Misspelling* at(long position) const noexcept;
    [[nodiscard]] std::span<const Misspelling> found() const noexcept { return found_; }
    void forget(const std::wstring& word);   // After learn or ignore.

private:
    void check();
    void take(long from, std::size_t revision, std::vector<Misspelling>);
    Spelling& spelling_;
    std::shared_ptr<composia::TextBox> field_;
    std::vector<Misspelling> found_;
    std::size_t length_{}, revision_{};
    std::optional<composia::layout::Point> checkedAt_;
    long typedAt_{-1};                       // Behind a separator just typed, where a word ended.
    bool autocorrect_{true};
    composia::Timer pause_;
};
}
