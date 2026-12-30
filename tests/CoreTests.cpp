#include <composia/Layout.hpp>
#include <composia/Lifetime.hpp>
#include <composia/Log.hpp>
#include <composia/Signal.hpp>
#include <composia/TextLayout.hpp>
#include <composia/Text.hpp>
#include <composia/ElementAccessibility.hpp>
#include "support/TestSupport.hpp"
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

// The parts of Composia that need no window, graphics device, or desktop: signals, layout, and
// text measurement.
using namespace composia;
using testing::require;
using testing::throws;

namespace {
int signals(const testing::Options&) {
    bool released{};
    struct Reset {
        bool& released;
        ~Reset() {
            set_log_handler(nullptr);
            released = true;
        }
    };
    set_log_handler([guard = std::make_shared<Reset>(released)](LogLevel, std::string_view) {});
    set_log_handler(nullptr);
    require(released, "Replacing a log handler retained its captures");

    Signal<int> signal;
    signal.emit(0);
    int observed{};
    auto listener = signal.connect([&](int value) { observed += value; });
    signal.emit(3);
    require(observed == 3, "Connected listener did not run");
    auto moved = std::move(listener);
    signal.emit(4);
    require(observed == 7, "Moving the connection disconnected it");
    moved.disconnect();
    moved.disconnect();  // Disconnecting twice is harmless.
    signal.emit(10);
    require(observed == 7, "Disconnected listener ran");
    {
        auto scoped = signal.connect([&](int value) { observed += value; });
        signal.emit(1);
    }
    signal.emit(100);
    require(observed == 8, "A destroyed Connection did not disconnect its listener");
    Connection reassigned = signal.connect([&](int value) { observed += value; });
    reassigned = signal.connect([&](int value) { observed -= value; });
    signal.emit(1);
    require(observed == 7, "Reassigning a Connection did not disconnect its previous listener");
    auto& alias = reassigned;
    reassigned = std::move(alias);
    signal.emit(1);
    require(observed == 6, "Self-assignment disconnected the listener");
    Connection empty;
    empty.disconnect();

    Connection second;
    auto first = signal.connect([&](int) { second.disconnect(); });
    second = signal.connect([](int) { throw std::runtime_error("Listener removed during dispatch ran"); });
    signal.emit(1);

    Signal<> one;
    Connection only, next;
    int notifications{};
    only = one.connect([&] {
        only.disconnect();
        next = one.connect([&] { ++notifications; });
        throw std::runtime_error("Only listener failed");
    });
    require(throws<std::runtime_error>([&] { one.emit(); }) && !notifications, "A failing listener changed its snapshot");
    one.emit();
    require(notifications == 1, "A replacement listener missed the next emission");

    Signal<> failureSignal;
    bool secondNotified{};
    auto failing = failureSignal.connect([] { throw std::runtime_error("subscriber failure"); });
    auto following = failureSignal.connect([&] { secondNotified = true; });
    require(throws<std::runtime_error>([&] { failureSignal.emit(); }) && secondNotified,
        "Subscriber failure prevented remaining notifications");

    Signal<bool> stateful;
    std::vector<int> counts;
    auto counter = stateful.connect([&, count = 0](bool nested) mutable {
        counts.push_back(++count);
        if (nested) { stateful.emit(false); }
    });
    stateful.emit(true);
    stateful.emit(false);
    require(counts == std::vector{1, 2, 3}, "Callback state was lost between nested or successive emissions");

    Signal<> changing;
    Connection original, replacement;
    std::vector<int> calls;
    original = changing.connect([&] {
        original.disconnect();
        replacement = changing.connect([&, count = 0]() mutable { calls.push_back(++count); });
        calls.push_back(0);
    });
    auto other = changing.connect([] {});
    changing.emit();
    require(calls == std::vector{0}, "A new callback ran in the emission that connected it");
    changing.emit();
    changing.emit();
    require(calls == std::vector{0, 1, 2}, "Replacing a callback during emission lost its state or lifetime");

    Signal<> publisher;
    auto payload = std::make_shared<int>(42);
    std::weak_ptr<int> observedPayload = payload;
    auto subscription = publisher.connect([payload] {});
    payload.reset();
    subscription.disconnect();
    require(observedPayload.expired() && !publisher.connected(), "Disconnect retained an idle listener's captures");

    payload = std::make_shared<int>(42);
    observedPayload = payload;
    Signal<bool> recursive;
    Connection self;
    self = recursive.connect([&, payload](bool nested) {
        if (nested) {
            recursive.emit(false);
            require(!observedPayload.expired(), "Nested disconnect destroyed the outer callback's captures");
        } else {
            self.disconnect();
            require(!recursive.connected() && !observedPayload.expired(), "Self-disconnect lost state or execution lifetime");
        }
    });
    payload.reset();
    recursive.emit(true);
    require(observedPayload.expired(), "A self-disconnected callback survived its last invocation");

    auto owner = std::make_unique<Signal<>>();
    payload = std::make_shared<int>(42);
    observedPayload = payload;
    auto destroy = owner->connect([&, payload] {
        owner.reset();
        require(!observedPayload.expired(), "Destroying the signal destroyed its executing callback");
    });
    bool finished{};
    auto last = owner->connect([&] { finished = true; });
    payload.reset();
    owner->emit();
    require(finished, "Destroying the signal interrupted its snapshot");
    require(observedPayload.expired(), "A surviving connection kept a destroyed signal's captures alive");
    destroy.disconnect();

    // Disconnecting down to one listener then emitting must keep working across nested emissions
    // and destruction during emission.
    {
        auto pruned = std::make_unique<Signal<bool>>();
        int runs{};
        auto keep = pruned->connect([&](bool nested) {
            ++runs;
            if (nested) { pruned->emit(false); }
        });
        auto dropped = pruned->connect([&](bool) { runs += 100; });
        dropped.disconnect();
        pruned->emit(true);
        require(runs == 2, "Pruning dead slots broke nested single-listener emission");
        auto killer = pruned->connect([&](bool) { pruned.reset(); });
        keep.disconnect();
        pruned->emit(false);
        require(!pruned && runs == 2, "Pruning dead slots failed when callback destroyed signal");
        killer.disconnect();
    }

    auto lifetime = std::make_unique<Lifetime>();
    const auto alive = lifetime->watch();
    int total{};
    auto guarded = lifetime->guard([&, increment = std::make_unique<int>(2)](std::unique_ptr<int> value) {
        total += *value + *increment;
    });
    auto movedGuard = std::move(guarded);
    movedGuard(std::make_unique<int>(3));
    require(alive() && total == 5, "A guarded callback lost a move-only capture or argument");
    lifetime.reset();
    movedGuard(std::make_unique<int>(4));
    require(!alive() && total == 5, "A callback ran after its owner was gone");

    Lifetime window;
    auto onClose = window.guard([&] { window.end(); ++total; });
    onClose();
    onClose();
    window.guard([&] { ++total; })();
    require(total == 6, "Ending a lifetime did not cancel both existing and later callbacks");
    return 0;
}

int stacking(const testing::Options&) {
    const auto rows = layout::stack({10, 20, 100, 90}, std::array{40.0f, 60.0f}, 10);
    require(rows.size() == 2 && rows[0].y == 20 && rows[0].height == 40 && rows[1].y == 70 && rows[1].height == 40 && rows[1].width == 100,
        "Vertical layout failed to respect available space");
    const auto columns = layout::stack({10, 20, 90, 100}, std::array{40.0f, 60.0f}, 10, layout::Axis::horizontal);
    require(columns[1].x == 60 && columns[1].width == 40 && columns[1].height == 100, "Horizontal layout failed to respect available space");
    const auto crowded = layout::stack({0, 0, 50, 70}, std::array{40.0f, 40.0f, 40.0f}, 10);
    require(crowded[1].y == 50 && crowded[1].height == 20 && crowded[2].y == 70 && crowded[2].height == 0,
        "Items past the far edge were not shortened, down to zero");
    require(layout::stack({0, 0, 10, 10}, std::span<const float>{}).empty(), "No lengths did not give no items");
    require(rows[0].contains(10, 20) && !rows[0].contains(110, 20) && !rows[0].contains(9, 20) && !rows[0].contains(10, 60),
        "Hit-test boundaries are incorrect");
    constexpr auto infinity = std::numeric_limits<float>::infinity();
    const auto invalid = [](auto&& action) { return throws<std::invalid_argument>(action); };
    require(invalid([&] { (void)layout::stack({0, 0, 100, 100}, std::array{infinity}); }), "A non-finite length was accepted");
    require(invalid([&] { (void)layout::stack({0, 0, 100, 100}, std::array{-1.0f}); }), "A negative length was accepted");
    require(invalid([&] { (void)layout::stack({std::nanf(""), 0, 100, 100}, std::array{1.0f}); }), "A non-finite origin was accepted");
    require(invalid([&] { (void)layout::stack({0, 0, -1, 100}, std::array{1.0f}); }), "A negative width was accepted");
    require(invalid([&] { (void)layout::stack({0, 0, 100, 100}, std::array{1.0f}, -2); }), "A negative gap was accepted");
    return 0;
}

int retained_text(const testing::Options&) {
    auto panel = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto label = std::make_shared<Text>(L"One two three four five six");
    panel->add(label);
    ElementTree tree(panel);
    tree.set_viewport({500, 200});
    tree.update_layout();
    const auto line = label->desired_size();
    require(line.width > 50 && line.width < 500 && line.height > 0, "Text did not measure its contents");
    auto centered = label->style();
    centered.alignment = DWRITE_TEXT_ALIGNMENT_CENTER;
    centered.vertical = DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
    label->set_style(centered);
    tree.update_layout();
    require(label->desired_size().width == line.width && label->desired_size().height == line.height,
            "Centering changed the label's intrinsic dimensions");
    tree.set_viewport({32, 200});
    tree.update_layout();
    require(label->desired_size().width == 32, "An unwrapped label ignored its constraint");
    label->set_preferred_size({400, 60});
    tree.set_viewport({500, 200});
    tree.update_layout();
    require(label->desired_size().width == 400 && label->desired_size().height == 60, "Text measurement lost the preferred size");
    label->set_preferred_size({});
    tree.update_layout();
    require(label->desired_size().width == line.width && label->desired_size().height == line.height,
            "The narrow or preferred size replaced the text's own dimensions");
    auto larger = centered;
    larger.fontSize *= 2;
    label->set_style(larger);
    tree.update_layout();
    require(label->desired_size().width > line.width && label->desired_size().height > line.height,
            "An unwrapped label kept the old font's dimensions");
    label->set_style(centered);
    const std::wstring original{label->text()};
    label->set_text(L"Hi");
    tree.update_layout();
    require(label->desired_size().width < line.width, "The old label kept its width");
    label->set_text(original);
    auto info = *label->accessibility();
    info.automationId = L"summary";
    label->set_accessibility(std::move(info));
    auto style = label->style();
    style.wrap = true;
    label->set_style(style);
    tree.set_viewport({64, 200});
    tree.update_layout();
    require(label->desired_size().height > line.height, "Text did not wrap to a narrower viewport");
    label->set_style(centered);
    tree.update_layout();
    require(label->desired_size().height == line.height, "Turning off wrapping kept the wrapped height");
    label->set_style(style);
    label->set_text(L"Hi");
    tree.update_layout();
    require(label->desired_size().height == line.height && label->desired_size().width < 64, "Stale text size");
    const auto& a = *label->accessibility();
    require(a.name == L"Hi" && a.automationId == L"summary" && a.controlType == UIA_TextControlTypeId &&
            !tree.next_focus(), "Changing a label lost its accessibility information or added a tab stop");
    (void)tree.take_dirty_bounds();
    label->set_text(L"Hi");
    label->set_style(style);
    require(!tree.take_dirty_bounds(), "Identical text or style caused a repaint");

    // Wrapped text preserves exact measurements across same-width relayouts and width changes.
    label->set_text(original);
    style.wrap = true;
    style.alignment = DWRITE_TEXT_ALIGNMENT_CENTER;
    label->set_style(style);
    tree.set_viewport({64, 200});
    tree.update_layout();
    const auto wrapped64 = label->desired_size();
    tree.set_viewport({64, 180});
    tree.update_layout();
    require(label->desired_size().width == wrapped64.width && label->desired_size().height == wrapped64.height,
        "Same-width vertical relayout changed wrapped text size");
    tree.set_viewport({128, 180});
    tree.update_layout();
    const auto wrapped128 = label->desired_size();
    require(wrapped128.height < wrapped64.height, "Widening viewport did not unwrap text");
    tree.set_viewport({64, 180});
    tree.update_layout();
    require(label->desired_size().width == wrapped64.width && label->desired_size().height == wrapped64.height,
        "Restoring narrow viewport did not restore wrapped text size");
    style.fontSize *= 1.5f;
    label->set_style(style);
    tree.update_layout();
    require(label->desired_size().height > line.height, "Font size did not affect measurement");
    label->clear_accessibility();
    label->set_text(L"");
    require(!label->accessibility(), "Decorative text reappeared in UI Automation");
    tree.update_layout();
    require(label->desired_size().width == 0 && label->desired_size().height == 0, "Empty label took space");
    return 0;
}

int text(const testing::Options&) {
    // Text measurement needs DirectWrite only, not a window or a graphics device.
    wil::com_ptr<IDWriteFactory7> factory;
    THROW_IF_FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory7), reinterpret_cast<IUnknown**>(factory.put())));
    TextLayout shortText{factory.get(), L"Hi", 20};
    TextLayout longText{factory.get(), L"Hello, wide world", 20};
    shortText.resize(1000, 200);
    longText.resize(1000, 200);
    const auto shortSize = shortText.metrics(), longSize = longText.metrics();
    require(shortSize.width > 0 && longSize.width > shortSize.width && shortSize.lineCount == 1 && std::abs(shortSize.height - longSize.height) <= 0.01f,
        "Single-line text was not measured");
    longText.resize(60, 400);
    const auto wrapped = longText.metrics();
    require(wrapped.lineCount >= 2 && wrapped.height > longSize.height && wrapped.width <= 60.5f, "Wrapped text was not measured at the new width");
    require(longText.layout()->GetMaxWidth() == 60 && longText.layout()->GetMaxHeight() == 400, "The layout box was not applied");

    TextLayout proportional{factory.get(), L"iiiiiiii", 20};
    TextLayout monospaced{factory.get(), L"iiiiiiii", 20, DWRITE_FONT_WEIGHT_BOLD, L"Consolas", L"fr-FR"};
    proportional.resize(1000, 200);
    monospaced.resize(1000, 200);
    require(monospaced.metrics().width > proportional.metrics().width * 1.5f, "The requested font family was not used");
    const auto& format = monospaced.format();
    wchar_t family[32]{}, locale[16]{};
    THROW_IF_FAILED(format->GetFontFamilyName(family, 32));
    THROW_IF_FAILED(format->GetLocaleName(locale, 16));
    // DirectWrite reports locale names in lowercase.
    require(format->GetFontSize() == 20 && format->GetFontWeight() == DWRITE_FONT_WEIGHT_BOLD &&
        std::wstring_view{family} == L"Consolas" && _wcsicmp(locale, L"fr-FR") == 0,
        "The text format did not keep the size, weight, family, and locale");

    const auto invalid = [](auto&& action) { return testing::rejects(E_INVALIDARG, action); };
    require(invalid([&] { TextLayout layout{factory.get(), L"x", 12, DWRITE_FONT_WEIGHT_NORMAL, L""}; }), "An empty font family was accepted");
    require(invalid([&] { TextLayout layout{nullptr, L"x", 12}; }), "A missing factory was accepted");
    require(invalid([&] { TextLayout layout{factory.get(), L"x", 0}; }), "A zero font size was accepted");
    require(invalid([&] { TextLayout layout{factory.get(), L"x", std::nanf("")}; }), "A non-finite font size was accepted");
    require(invalid([&] { shortText.resize(0, 10); }) && invalid([&] { shortText.resize(10, -1); }), "An empty layout box was accepted");
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {
        {"signal", signals},
        {"layout", stacking},
        {"text", text},
        {"retained-text", retained_text},
    });
}
