#include "TextBoxPeer.hpp"

namespace composia {
static wil::com_ptr<ITfCompositionView> active_composition(ITfContext& context) {
    wil::com_ptr<ITfContextComposition> compositions;
    THROW_IF_FAILED(context.QueryInterface(IID_PPV_ARGS(compositions.put())));
    wil::com_ptr<IEnumITfCompositionView> list;
    THROW_IF_FAILED(compositions->EnumCompositions(list.put()));
    wil::com_ptr<ITfCompositionView> span;
    ULONG count{};
    THROW_IF_FAILED(list->Next(1, span.put(), &count));
    return span;
}
static bool same(IUnknown* a, IUnknown* b) {
    if (a == b) { return true; }
    if (!a || !b) { return false; }
    wil::com_ptr<IUnknown> first, second;
    THROW_IF_FAILED(a->QueryInterface(IID_PPV_ARGS(first.put())));
    THROW_IF_FAILED(b->QueryInterface(IID_PPV_ARGS(second.put())));
    return first.get() == second.get();
}
static wil::com_ptr<ITfThreadMgr> thread_manager() {
    wil::com_ptr<ITfThreadMgr> manager;
    THROW_IF_FAILED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(manager.put())));
    return manager;
}
static wil::com_ptr<ITfContext> editor_context(HWND window, ITfContext* popping = nullptr) {
    auto manager = thread_manager();
    wil::com_ptr<ITfDocumentMgr> focused;
    THROW_IF_FAILED(manager->GetFocus(focused.put()));
    if (!focused) { return {}; }
    wil::com_ptr<ITfContext> context;
    THROW_IF_FAILED(focused->GetTop(context.put()));
    // OnPopContext is delivered before GetTop changes. Rich Edit owns the base context.
    if (popping && same(context.get(), popping)) {
        THROW_IF_FAILED(focused->GetBase(context.put()));
        if (same(context.get(), popping)) { return {}; }
    }
    if (!context) { return {}; }
    wil::com_ptr<ITfContextView> view;
    THROW_IF_FAILED(context->GetActiveView(view.put()));
    HWND hwnd{};
    if (!view || FAILED(view->GetWnd(&hwnd)) || hwnd != window) { return {}; }
    return context;
}
wil::com_ptr<ITfContext> TextBox::Host::Peer::focused_context(ITfContext* popping) const {
    return editor_context(host->hwnd(), popping);
}
bool TextBox::composing() const {
    if (!focused() || !host_->active) { return false; }
    const auto window = host_->hwnd();
    if (!window || GetFocus() != window) { return false; }
    if (const auto input = ImmGetContext(window)) {
        const auto length = ImmGetCompositionStringW(input, GCS_COMPSTR, nullptr, 0);
        ImmReleaseContext(window, input);
        if (length > 0) { return true; }
    }
    // Rich Edit can still accept ordinary input when text services are unavailable.
    try {
        const auto context = editor_context(window);
        return context && active_composition(*context);
    } catch (const wil::ResultException&) { return false; }
}
struct TextBox::Host::Peer::Subscription {
    Peer* owner{}; // Inert until registration succeeds and again before UnadviseSink.
    wil::com_ptr<ITfSource> source;
    DWORD cookie = TF_INVALID_COOKIE;
    template <class Sink> void connect(wil::com_ptr<ITfSource> src, Sink* sink) {
        THROW_IF_FAILED(src->AdviseSink(__uuidof(Sink), sink, &cookie));
        source = std::move(src);
    }
    void disconnect() noexcept {
        owner = nullptr;
        auto subscribed = std::move(source);
        LOG_IF_FAILED(subscribed->UnadviseSink(cookie));
    }
};
struct TextBox::Host::Peer::Watch : winrt::implements<Watch, ITfThreadMgrEventSink, winrt::non_agile>, Subscription {
    HRESULT changed(ITfContext* popping = nullptr) noexcept {
        if (owner) { wil::com_ptr<Peer>{owner}->listen(popping); }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnInitDocumentMgr(ITfDocumentMgr*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnUninitDocumentMgr(ITfDocumentMgr*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSetFocus(ITfDocumentMgr*, ITfDocumentMgr*) noexcept override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnPushContext(ITfContext*) noexcept override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnPopContext(ITfContext* leaving) noexcept override { return changed(leaving); }
};
struct TextBox::Host::Peer::Observer : winrt::implements<Observer, ITfTextEditSink, winrt::non_agile>, Subscription {
    Selection last;
    explicit Observer(Selection selection) : last(selection) {}
    bool current() const noexcept { return owner && owner->focused(); }
    HRESULT STDMETHODCALLTYPE OnEndEdit(ITfContext* context, TfEditCookie, ITfEditRecord* record) noexcept override try {
        if (!current() || !context || !record) { return S_OK; }
        auto hold = get_strong();
        wil::com_ptr<Peer> peer{owner};
        const auto now = peer->editor().selection();
        const auto previous = std::exchange(last, now);
        // The host handles committed edits. TSF preedit may bypass EN_CHANGE and EN_SELCHANGE.
        if (!UiaClientsAreListening() || !active_composition(*context)) { return S_OK; }
        if (!same(peer->focused_context().get(), context)) {
            peer->listen();
            return S_OK;
        }
        BOOL moved{};
        THROW_IF_FAILED(record->GetSelectionStatus(&moved));
        wil::com_ptr<IEnumTfRanges> updates;
        THROW_IF_FAILED(record->GetTextAndPropertyUpdates(TF_GTP_INCL_TEXT, nullptr, 0, updates.put()));
        wil::com_ptr<ITfRange> change;
        ULONG count{};
        THROW_IF_FAILED(updates->Next(1, change.put(), &count));
        if (current() && (moved || now.start != previous.start || now.end != previous.end)) {
            peer->host->notify_edit(EN_SELCHANGE);
        }
        if (current() && change) { peer->host->notify_edit(EN_CHANGE); }
        return S_OK;
    } CATCH_RETURN()
};
bool TextBox::Host::Peer::focused() const noexcept {
    return host->provider.get() == this && host->active && host->box && host->box->focused();
}
wil::com_ptr<ITfSource> TextBox::Host::Peer::focused_source(ITfContext* popping) const {
    auto context = focused_context(popping);
    return context ? context.query<ITfSource>() : nullptr;
}
void TextBox::Host::Peer::stop() noexcept {
    retry.reset();
    delay = 16;
    auto old = std::move(watch);
    if (old) { old->owner = nullptr; }
    if (observer) { std::exchange(observer, {})->disconnect(); }
    if (old) { old->disconnect(); }
}
void TextBox::Host::Peer::schedule(bool verified) noexcept try {
    if (!focused() || (watch && verified)) {
        retry.reset();
        delay = 16;
        return;
    }
    // Bound retries for a permanently unavailable service. TSF changes and UIA queries can restart binding.
    if (delay > 512 || (retry && retry->running())) { return; }
    if (!retry) {
        retry = std::make_unique<Timer>(host->box->host_window()->application(),
                                        [this] { wil::com_ptr<Peer>{this}->listen(); });
    }
    retry->start(std::chrono::milliseconds{delay});
    delay *= 2;
} catch (...) { LOG_CAUGHT_EXCEPTION(); }
void TextBox::Host::Peer::watch_context() noexcept try {
    if (watch) { return; }
    auto sink = winrt::make_self<Watch>();
    sink->connect(thread_manager().query<ITfSource>(), static_cast<ITfThreadMgrEventSink*>(sink.get()));
    if (!focused()) { return sink->disconnect(); }
    sink->owner = this;
    watch = std::move(sink);
} catch (...) { LOG_CAUGHT_EXCEPTION(); }
void TextBox::Host::Peer::listen(ITfContext* popping) noexcept try {
    if (registering || !focused()) { return; }
    registering = true;
    bool verified = false;
    auto reset = wil::scope_exit([&] {
        registering = false;
        // A failed context lookup can leave the previous subscription installed.
        schedule(verified);
    });
    watch_context();
    // Revalidate the top context when TSF changes its stack without changing editor focus.
    for (int attempt = 0; attempt < 2 && focused(); ++attempt) {
        auto src = focused_source(popping);
        if (observer) {
            auto old = observer;
            auto source = old->source;
            if (same(src.get(), source.get()) && old == observer) {
                verified = true;
                return;
            }
            if (old == observer) { std::exchange(observer, {})->disconnect(); }
        }
        if (!src || !focused()) { return; }
        auto sink = winrt::make_self<Observer>(host->box->selection());
        sink->connect(src, static_cast<ITfTextEditSink*>(sink.get()));
        auto rollback = wil::scope_exit([&] { sink->disconnect(); });
        if (!focused()) { continue; }
        auto now = focused_source(popping);
        if (!same(src.get(), now.get()) || !focused()) { continue; }
        sink->owner = this;
        observer = std::move(sink);
        verified = true;
        rollback.release();
        return;
    }
} catch (...) { LOG_CAUGHT_EXCEPTION(); }
TextBox::Host::Peer::Peer(Host* h) : host(h) {
    focusConnection = h->box->on_focus([this](bool) {
        wil::com_ptr<Peer> hold{this};
        // An earlier listener may already have moved focus again.
        if (focused()) {
            listen();
        } else {
            stop();
        }
    });
}
TextBox::Host::Peer::~Peer() {
    focusConnection.disconnect();
    stop();
}

HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetActiveComposition(ITextRangeProvider** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    auto& field = editor();
    if (!host->active || !field.focused() || !field.host_window()->focused()) { return S_OK; }
    // Some TSF document switches have no OnSetFocus notification.
    listen();
    if (!focused()) { return S_OK; }
    auto context = focused_context();
    if (!context) { return S_OK; }
    auto composition = active_composition(*context);
    if (!composition) { return S_OK; }
    wil::com_ptr<ITfRange> span;
    THROW_IF_FAILED(composition->GetRange(span.put()));
    LONG first{}, size{};
    THROW_IF_FAILED(span.query<ITfRangeACP>()->GetExtent(&first, &size));
    if (first < 0 || size < 0 || size > length() - first) { return S_OK; }
    if (!host->active || !editor().focused()) { return S_OK; }
    *out = make(at(first, first + size)).detach();
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetConversionTarget(ITextRangeProvider** out) noexcept {
    // Native Rich Edit returned the whole span for synthetic TSF target-converted clauses.
    return GetActiveComposition(out);
}
}
