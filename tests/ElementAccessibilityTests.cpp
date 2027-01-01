#include <composia/Accessible.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/HostedWindow.hpp>
#include <composia/NativeControl.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextBox.hpp>
#include <composia/TextLayout.hpp>
#include "support/TestSupport.hpp"
#include <algorithm>
#include <limits>
#include <mutex>
#include <thread>

using namespace composia;
using testing::require;

namespace {
class Row : public Element {
public:
    Row(Application& app, std::wstring name, long role, std::wstring id)
        : label(app.graphics().text_factory().get(), name, 16) {
        set_accessibility({.name = std::move(name), .automationId = std::move(id), .controlType = role});
        set_preferred_size({160, 34});
    }
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        label.resize(b.width, b.height);
        draw.context()->FillRectangle({0, 0, b.width, b.height}, draw.solid_brush(focused() ? 0x287078 : 0x243348));
        if (auto* range = std::get_if<ElementAccessibility::RangeValue>(&accessibility()->value)) {
            draw.context()->FillRectangle({b.width / 2, 10, b.width - 12, 16}, draw.solid_brush(0x526070));
            const float end = b.width / 2 + float(range->value / 100) * (b.width / 2 - 12);
            draw.context()->FillRectangle({b.width / 2, 10, end, 16}, draw.solid_brush(0x99e3ce));
        }
        if (accessibility()->selected.value_or(false)) {
            draw.context()->FillRectangle({0, 0, 4, b.height}, draw.solid_brush(0x99e3ce));
        }
        draw.context()->DrawTextLayout({8, 5}, label.layout().get(), draw.solid_brush(0xf4f6fa));
    }

private:
    TextLayout label;
};
struct Controls {
    Application app;
    std::shared_ptr<Element> root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::flex});
    std::shared_ptr<Element> wrapper = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    std::shared_ptr<Element> list = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::scroll});
    std::shared_ptr<Element> rows = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    std::shared_ptr<Row> heading, slider, button, last;
    std::shared_ptr<TextBox> editor;
    std::unique_ptr<ElementWindow> window;
    unsigned calls{};
    explicit Controls(bool warp) : app(warp) {
        testing::reset_keyboard();
        root->set_accessibility(
            {.name = L"Preferences", .automationId = L"preferences", .controlType = UIA_GroupControlTypeId});
        heading = std::make_shared<Row>(app, L"Sound level", UIA_TextControlTypeId, L"label");
        slider = std::make_shared<Row>(app, L"Volume", UIA_SliderControlTypeId, L"volume");
        auto s = *slider->accessibility();
        s.labeledBy = heading;
        s.describedBy = {heading};
        s.value = ElementAccessibility::RangeValue{
            25, 0, 100, 1, 10, [this](double level) {
            slider->set_accessible_value(level); }};
        slider->set_accessibility(std::move(s));
        slider->set_focusable(true);
        root->add(heading);
        wrapper->add(slider);
        root->add(wrapper);
        list->set_accessibility({.name = L"Playback devices",
                                 .automationId = L"devices",
                                 .controlType = UIA_ListControlTypeId,
                                 .selection = ElementAccessibility::Selection{false, true, {}}});
        list->set_preferred_size({160, 72});
        list->add(rows);
        root->add(list);
        for (int i = 0; i < 7; ++i) {
            last = std::make_shared<Row>(app, L"Device " + std::to_wstring(i + 1), UIA_ListItemControlTypeId,
                                         L"device" + std::to_wstring(i + 1));
            auto item = *last->accessibility();
            item.selected = (i == 0);
            item.level = 1 + i % 2;
            item.positionInSet = i + 1;
            item.sizeOfSet = 7;
            item.value = ElementAccessibility::Value{L"Stereo", {}};
            last->set_accessibility(std::move(item));
            last->set_focusable(true);
            rows->add(last);
        }
        auto divider = std::make_shared<Row>(app, L"", UIA_SeparatorControlTypeId, L"divider");
        divider->set_preferred_size({160, 9});
        rows->add(divider);
        editor = std::make_shared<TextBox>(TextBox::Options{.name = L"Notes"}, L"Surround sound");
        root->add(editor);
        button = std::make_shared<Row>(app, L"Apply", UIA_ButtonControlTypeId, L"apply");
        auto a = *button->accessibility();
        a.invoke = [this] { ++calls; };
        a.controllerFor = {slider};
        a.acceleratorKey = L"Ctrl+Enter";
        button->set_accessibility(std::move(a));
        button->set_focusable(true);
        button->set_tooltip(L"Apply the device settings");
        root->add(button);
        window = std::make_unique<ElementWindow>(app, L"Composia accessibility test", 360, 310, root);
        window->show(SW_SHOWNOACTIVATE);
        window->elements().update_layout();
        UpdateWindow(window->hwnd());
        window->focus_element(*slider);
    }
};
using Node = wil::com_ptr<IUIAutomationElement>;
struct PropertyChanges : winrt::implements<PropertyChanges, IUIAutomationPropertyChangedEventHandler> {
    wil::unique_event rangeChanged, editorRenamed, editorChanged, statusChanged, scrolled;
    PropertyChanges() {
        rangeChanged.create();
        editorRenamed.create();
        editorChanged.create();
        statusChanged.create();
        scrolled.create();
    }
    HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement*, PROPERTYID id,
                                                         VARIANT value) noexcept override {
        if (id == UIA_ScrollVerticalScrollPercentPropertyId && value.vt == VT_R8 && value.dblVal == 100) {
            SetEvent(scrolled.get());
        } else if (id == UIA_RangeValueValuePropertyId && value.vt == VT_R8 && value.dblVal == 62) {
            SetEvent(rangeChanged.get());
        } else if (id == UIA_NamePropertyId && value.vt == VT_BSTR && value.bstrVal &&
                   std::wstring_view(value.bstrVal) == L"Listening notes") {
            SetEvent(editorRenamed.get());
        } else if (id == UIA_ValueValuePropertyId && value.vt == VT_BSTR && value.bstrVal &&
                   std::wstring_view(value.bstrVal) == L"Stereo mix") {
            SetEvent(editorChanged.get());
        } else if (id == UIA_ItemStatusPropertyId && value.vt == VT_BSTR && value.bstrVal &&
                   std::wstring_view(value.bstrVal) == L"Applied") {
            SetEvent(statusChanged.get());
        }
        return S_OK;
    }
};
Node find(IUIAutomation* client, IUIAutomationElement* parent, PROPERTYID id, const wchar_t* text) {
    wil::unique_bstr b{SysAllocString(text)};
    VARIANT v{};
    v.vt = VT_BSTR;
    v.bstrVal = b.get();
    wil::com_ptr<IUIAutomationCondition> condition;
    THROW_IF_FAILED(client->CreatePropertyCondition(id, v, condition.put()));
    Node found;
    THROW_IF_FAILED(parent->FindFirst(TreeScope_Descendants, condition.get(), found.put()));
    require(!!found, "Accessible child missing");
    return found;
}
void same(IUIAutomation* client, IUIAutomationElement* a, IUIAutomationElement* b, const char* why) {
    BOOL equal{};
    THROW_IF_FAILED(client->CompareElements(a, b, &equal));
    require(equal, why);
}
template <class T> wil::com_ptr<T> pattern(IUIAutomationElement* node, int id) {
    wil::com_ptr<T> result;
    THROW_IF_FAILED(node->GetCurrentPatternAs(id, IID_PPV_ARGS(result.put())));
    require(!!result, "Missing UIA pattern");
    return result;
}

// UIA queries can force layout. A virtualized row may be removed by the very pass
// that was supposed to resolve its geometry.
void removed_during_layout(Controls& f) {
    struct Transient : Element {
        Transient() : Element(ElementLayout{ElementLayout::Kind::scroll}) { set_accessibility({.name = L"Preview"}); }
        void arm() { observe_layout(); invalidate_measure(); }
        void on_layout_updated() override { parent()->remove(*this); }
    };
    const auto next = [&] {
        auto row = std::make_shared<Transient>();
        f.wrapper->add(row);
        auto peer = automation_peer(*row);
        require(!!peer, "Missing transient provider");
        row->arm();
        return peer;
    };
    constexpr auto gone = static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
    UiaRect bounds{};
    wil::unique_variant property;
    double percent{};
    require(next().query<IRawElementProviderFragment>()->get_BoundingRectangle(&bounds) == gone &&
            next()->GetPropertyValue(UIA_IsOffscreenPropertyId, property.addressof()) == gone,
            "A geometry query survived the removal of its element");
    require(next().query<IScrollProvider>()->get_VerticalScrollPercent(&percent) == gone &&
            next().query<IScrollProvider>()->SetScrollPercent(UIA_ScrollPatternNoScroll, 50) == gone &&
            next().query<IScrollProvider>()->Scroll(ScrollAmount_NoAmount, ScrollAmount_SmallIncrement) == gone,
            "A scroll request survived the removal of its element");
}

void provider_contracts(Controls& f) {
    auto previous = *f.slider->accessibility();
    auto locked = previous;
    locked.value = ElementAccessibility::RangeValue{4, 1, 8, 0.5, 2, {}};
    const auto range = automation_peer(*f.slider).query<IRangeValueProvider>();
    f.slider->set_accessibility(std::move(locked));
    BOOL readOnly{};
    double low{}, high{}, smallStep{}, largeStep{};
    THROW_IF_FAILED(range->get_IsReadOnly(&readOnly));
    THROW_IF_FAILED(range->get_Minimum(&low));
    THROW_IF_FAILED(range->get_Maximum(&high));
    THROW_IF_FAILED(range->get_SmallChange(&smallStep));
    THROW_IF_FAILED(range->get_LargeChange(&largeStep));
    require(readOnly && low == 1 && high == 8 && smallStep == 0.5 && largeStep == 2 &&
            range->SetValue(5) == static_cast<HRESULT>(UIA_E_INVALIDOPERATION), "A retained range ignored new limits");
    f.slider->set_accessibility(std::move(previous));

    const auto list = automation_peer(*f.list);
    const auto item = automation_peer(*f.last).query<ISelectionItemProvider>();
    BOOL selected{}, required{}, multiple{};
    wil::com_ptr<IRawElementProviderSimple> owner;
    THROW_IF_FAILED(item->get_SelectionContainer(owner.put()));
    THROW_IF_FAILED(item->get_IsSelected(&selected));
    const auto selection2 = list.query<ISelectionProvider2>();
    THROW_IF_FAILED(selection2->get_IsSelectionRequired(&required));
    THROW_IF_FAILED(selection2->get_CanSelectMultiple(&multiple));
    require(owner.get() == list.get() && selected && required && !multiple, "Selection provider disagreed with its item");
    int count{};
    wil::com_ptr<IRawElementProviderSimple> firstSel, lastSel, curSel;
    THROW_IF_FAILED(selection2->get_ItemCount(&count));
    THROW_IF_FAILED(selection2->get_FirstSelectedItem(firstSel.put()));
    THROW_IF_FAILED(selection2->get_LastSelectedItem(lastSel.put()));
    THROW_IF_FAILED(selection2->get_CurrentSelectedItem(curSel.put()));
    const auto lastPeer = automation_peer(*f.last);
    require(count == 1 && firstSel.get() == lastPeer.get() && lastSel.get() == lastPeer.get() &&
            curSel.get() == lastPeer.get(), "Selection2 did not report the selected retained item");
    wil::unique_variant countProp, firstProp;
    THROW_IF_FAILED(list->GetPropertyValue(UIA_Selection2ItemCountPropertyId, countProp.addressof()));
    THROW_IF_FAILED(list->GetPropertyValue(UIA_Selection2FirstSelectedItemPropertyId, firstProp.addressof()));
    require(countProp.vt == VT_I4 && countProp.lVal == 1 &&
            firstProp.vt == VT_UNKNOWN && firstProp.punkVal == lastPeer.get(),
            "Selection2 properties disagreed with ISelectionProvider2");
    require(selection2->get_ItemCount(nullptr) == E_POINTER &&
            selection2->get_FirstSelectedItem(nullptr) == E_POINTER &&
            selection2->get_LastSelectedItem(nullptr) == E_POINTER &&
            selection2->get_CurrentSelectedItem(nullptr) == E_POINTER,
            "Missing Selection2 output arguments");
    wil::com_ptr<IUnknown> containerPat;
    THROW_IF_FAILED(list->GetPatternProvider(UIA_ItemContainerPatternId, containerPat.put()));
    wil::com_ptr<IRawElementProviderSimple> foundItem;
    VARIANT empty{};
    require(!containerPat &&
            list.query<IItemContainerProvider>()->FindItemByProperty(nullptr, 0, empty, nullptr) == E_POINTER &&
            list.query<IItemContainerProvider>()->FindItemByProperty(nullptr, 0, empty, foundItem.put()) ==
                static_cast<HRESULT>(UIA_E_NOTSUPPORTED),
            "A non-virtualized container advertised ItemContainer");
    const auto other = automation_peer(*f.rows->children().front()).query<ISelectionItemProvider>();
    require(other->AddToSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION),
        "A single-selection provider added a second item");

    const auto scroll = list.query<IScrollProvider>();
    BOOL horizontal{}, vertical{};
    double width{}, height{};
    THROW_IF_FAILED(scroll->get_HorizontallyScrollable(&horizontal));
    THROW_IF_FAILED(scroll->get_VerticallyScrollable(&vertical));
    THROW_IF_FAILED(scroll->get_HorizontalViewSize(&width));
    THROW_IF_FAILED(scroll->get_VerticalViewSize(&height));
    require(!horizontal && vertical && width == 100 && height > 0 && height < 100, "Wrong scroll axes or view size");
    THROW_IF_FAILED(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 0));
    require(FAILED(scroll->Scroll(ScrollAmount_SmallIncrement, ScrollAmount_NoAmount)) &&
            FAILED(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 101)) && !f.list->scroll_offset(),
            "An invalid scroll moved the list");
    const auto step = [&](ScrollAmount amount, double expected) {
        THROW_IF_FAILED(scroll->Scroll(ScrollAmount_NoAmount, amount));
        require(f.list->scroll_offset() == expected, "Automation scrolled by the wrong amount");
    };
    step(ScrollAmount_SmallIncrement, 16);
    step(ScrollAmount_SmallDecrement, 0);
    step(ScrollAmount_LargeIncrement, std::min(double(f.list->bounds().height), f.list->scroll_limit()));
    step(ScrollAmount_LargeDecrement, 0);

    // A client can keep a pattern while its metadata and editability change.
    auto field = std::make_shared<Element>();
    field->set_accessibility({.name = L"Mode", .value = ElementAccessibility::Value{L"Stereo", {}}});
    f.wrapper->add(field);
    auto value = automation_peer(*field).query<IValueProvider>();
    require(value->SetValue(L"Mono") == static_cast<HRESULT>(UIA_E_INVALIDOPERATION), "A read-only field was writable");
    auto description = *field->accessibility();
    std::get<ElementAccessibility::Value>(description.value).set = [&](std::wstring text) {
        field->set_accessible_value(std::move(text));
    };
    field->set_accessibility(std::move(description));
    THROW_IF_FAILED(value->SetValue(L"Mono"));
    wil::unique_bstr text;
    THROW_IF_FAILED(value->get_Value(text.put()));
    require(text && std::wstring_view{text.get()} == L"Mono", "The retained pattern missed a change to editable");

    // A virtual item can switch to the element's default runtime ID during the query.
    auto custom = *field->accessibility();
    custom.runtimeId = [node = field.get(), token = std::make_shared<int>()](SAFEARRAY** out) -> HRESULT {
        const std::weak_ptr<int> held = token;
        const auto fragment = automation_peer(*node).query<IRawElementProviderFragment>();
        node->set_accessibility({.name = L"Realized"});
        if (held.expired()) { return E_ABORT; }
        return fragment->GetRuntimeId(out);
    };
    field->set_accessibility(std::move(custom));
    wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy> id;
    THROW_IF_FAILED(automation_peer(*field).query<IRawElementProviderFragment>()->GetRuntimeId(id.put()));
    require(id && id.get()->rgsabound[0].cElements == 2 && static_cast<LONG*>(id.get()->pvData)[0] == UiaAppendRuntimeId,
            "The runtime ID callback did not survive replacement of its own description");
    field->clear_accessibility();
    require(!automation_peer(*field) && value->get_Value(text.put()) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE),
        "Clearing accessibility left a live pattern");
    f.wrapper->remove(*field);

    // Selection2 providers-only fallback (no count/item callbacks) and detachment/unsupported checks
    // regardless of what an external current provider's get_IsSelected returns.
    struct MockItem : winrt::implements<MockItem, IRawElementProviderSimple, ISelectionItemProvider, winrt::non_agile> {
        std::function<HRESULT(BOOL*)> onSelected;
        HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) noexcept override {
            if (!out) { return E_POINTER; }
            *out = ProviderOptions_ServerSideProvider;
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown** out) noexcept override {
            if (!out) { return E_POINTER; }
            *out = nullptr;
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID, VARIANT* out) noexcept override {
            if (!out) { return E_POINTER; }
            VariantInit(out);
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept override {
            if (!out) { return E_POINTER; }
            *out = nullptr;
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE Select() noexcept override { return S_OK; }
        HRESULT STDMETHODCALLTYPE AddToSelection() noexcept override { return S_OK; }
        HRESULT STDMETHODCALLTYPE RemoveFromSelection() noexcept override { return S_OK; }
        HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) noexcept override {
            if (!out) { return E_POINTER; }
            *out = FALSE;
            return onSelected ? onSelected(out) : S_OK;
        }
        HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) noexcept override {
            if (!out) { return E_POINTER; }
            *out = nullptr;
            return S_OK;
        }
    };
    auto make_mock = [](std::function<HRESULT(BOOL*)> fn) {
        auto m = winrt::make_self<MockItem>();
        m->onSelected = std::move(fn);
        wil::com_ptr<IRawElementProviderSimple> p;
        THROW_IF_FAILED(m->QueryInterface(IID_PPV_ARGS(p.put())));
        return p;
    };
    auto firstMock = make_mock([](BOOL* out) { *out = TRUE; return S_OK; });
    auto lastMock = make_mock([](BOOL* out) { *out = TRUE; return S_OK; });
    auto unselectedMock = make_mock([](BOOL* out) { *out = FALSE; return S_OK; });
    wil::com_ptr<IRawElementProviderSimple> currentMock = lastMock;
    auto customSel = std::make_shared<Element>();
    ElementAccessibility::Selection selCfg{true, false};
    selCfg.providers = [&] { return std::vector{firstMock, lastMock}; };
    selCfg.current = [&] { return currentMock; };
    customSel->set_accessibility({.name = L"VirtualGroup", .selection = selCfg});
    f.wrapper->add(customSel);
    const auto detachCustom = wil::scope_exit([&] { if (customSel->parent()) { f.wrapper->remove(*customSel); } });
    const auto customSel2 = automation_peer(*customSel).query<ISelectionProvider2>();
    int customCount{};
    wil::com_ptr<IRawElementProviderSimple> cFirst, cLast, cCur;
    THROW_IF_FAILED(customSel2->get_ItemCount(&customCount));
    THROW_IF_FAILED(customSel2->get_FirstSelectedItem(cFirst.put()));
    THROW_IF_FAILED(customSel2->get_LastSelectedItem(cLast.put()));
    THROW_IF_FAILED(customSel2->get_CurrentSelectedItem(cCur.put()));
    require(customCount == 2 && cFirst.get() == firstMock.get() &&
            cLast.get() == lastMock.get() && cCur.get() == lastMock.get(),
            "Selection2 providers-only fallback disagreed on count or selected items");
    currentMock = unselectedMock;
    THROW_IF_FAILED(customSel2->get_CurrentSelectedItem(cCur.put()));
    require(!cCur, "Selection2 providers-only fallback returned an unselected current item");
    // If providers() replaces the Selection descriptor with a new current callback, the obsolete
    // callback must not run and the replacement callback must supply CurrentSelectedItem.
    {
        bool obsoleteCalled{};
        auto replacementMock = make_mock([](BOOL* out) { *out = TRUE; return S_OK; });
        ElementAccessibility::Selection swappedCfg{true, false};
        swappedCfg.providers = [&] {
            ElementAccessibility::Selection nextCfg{true, false};
            nextCfg.providers = [&] { return std::vector{replacementMock}; };
            nextCfg.current = [&] { return replacementMock; };
            customSel->set_accessibility({.name = L"VirtualGroup", .selection = nextCfg});
            return std::vector{firstMock, lastMock};
        };
        swappedCfg.current = [&] {
            obsoleteCalled = true;
            return firstMock;
        };
        customSel->set_accessibility({.name = L"VirtualGroup", .selection = swappedCfg});
        THROW_IF_FAILED(customSel2->get_CurrentSelectedItem(cCur.put()));
        require(!obsoleteCalled && cCur.get() == replacementMock.get(),
            "Selection2 providers-only fallback ran an obsolete current callback after descriptor replacement");
        customSel->set_accessibility({.name = L"VirtualGroup", .selection = selCfg});
    }
    // Clearing selection inside get_IsSelected while returning FALSE must surface UIA_E_NOTSUPPORTED.
    currentMock = make_mock([&](BOOL* out) {
        customSel->set_accessibility({.name = L"VirtualGroup"});
        *out = FALSE;
        return S_OK;
    });
    require(customSel2->get_CurrentSelectedItem(cCur.put()) == static_cast<HRESULT>(UIA_E_NOTSUPPORTED) && !cCur,
            "Selection2 fallback masked removal of Selection inside get_IsSelected");
    // Detaching inside get_IsSelected while returning FALSE or failing must surface UIA_E_ELEMENTNOTAVAILABLE.
    for (const HRESULT hr : {S_OK, E_FAIL}) {
        customSel->set_accessibility({.name = L"VirtualGroup", .selection = selCfg});
        if (!customSel->parent()) { f.wrapper->add(customSel); }
        const auto peer2 = automation_peer(*customSel).query<ISelectionProvider2>();
        currentMock = make_mock([&, hr](BOOL* out) {
            f.wrapper->remove(*customSel);
            *out = FALSE;
            return hr;
        });
        require(peer2->get_CurrentSelectedItem(cCur.put()) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE) && !cCur,
                "Selection2 fallback masked container detachment inside get_IsSelected");
    }
}

// Clients can retain pattern interfaces while a recycled control changes role.
void recycled_patterns(Controls& f) {
    using A = ElementAccessibility;
    auto group = std::make_shared<Element>();
    group->set_accessibility({.name = L"Sources", .selection = A::Selection{true, false}});
    auto row = std::make_shared<Element>();
    int changes{};
    const auto update = [&](auto member, bool on) {
        auto info = *row->accessibility();
        (info.*member)->on = on;
        row->set_accessibility(std::move(info));
        ++changes;
    };
    row->set_accessibility({.name = L"Inputs", .invoke = [&] { ++changes; }, .selected = false,
        .toggle = A::Switch{false, [&](bool on) { update(&A::toggle, on); }},
        .expansion = A::Switch{false, [&](bool on) { update(&A::expansion, on); }}});
    group->add(row);
    f.wrapper->add(group);
    const auto detach = wil::scope_exit([&] { if (group->parent()) { f.wrapper->remove(*group); } });
    const auto peer = automation_peer(*row);
    const auto check_patterns = [&](bool present) {
        for (auto id : {UIA_TogglePatternId, UIA_ExpandCollapsePatternId, UIA_InvokePatternId, UIA_SelectionItemPatternId}) {
            wil::com_ptr<IUnknown> result;
            THROW_IF_FAILED(peer->GetPatternProvider(id, result.put()));
            require(!!result == present, "The recycled element advertised the wrong patterns");
        }
    };
    check_patterns(true);
    const auto toggle = peer.query<IToggleProvider>();
    const auto expand = peer.query<IExpandCollapseProvider>();
    const auto invoke = peer.query<IInvokeProvider>();
    const auto item = peer.query<ISelectionItemProvider>();
    const auto selection = automation_peer(*group).query<ISelectionProvider>();
    group->set_enabled(false);
    constexpr auto disabled = static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED);
    require(invoke->Invoke() == disabled && toggle->Toggle() == disabled && expand->Expand() == disabled &&
            item->Select() == disabled && !changes, "Disabling the parent left its item actionable");
    group->set_enabled(true);
    THROW_IF_FAILED(toggle->Toggle());
    THROW_IF_FAILED(expand->Expand());
    THROW_IF_FAILED(expand->Expand());
    THROW_IF_FAILED(item->AddToSelection());
    ToggleState checked{};
    ExpandCollapseState expanded{};
    THROW_IF_FAILED(toggle->get_ToggleState(&checked));
    THROW_IF_FAILED(expand->get_ExpandCollapseState(&expanded));
    require(changes == 2 && checked == ToggleState_On && expanded == ExpandCollapseState_Expanded,
            "A repeated expansion toggled an already open item");
    THROW_IF_FAILED(expand->Collapse());
    require(changes == 3 && !row->accessibility()->expansion->on, "Collapse did not reach the setter");
    group->set_accessibility({.name = L"Sources", .selection = A::Selection{false, true}});
    require(item->RemoveFromSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION),
            "The retained item ignored its new required selection");

    row->set_accessibility({.name = L"Divider", .controlType = UIA_SeparatorControlTypeId});
    group->set_accessibility({.name = L"Sources"});
    check_patterns(false);
    const auto unavailable = [&](HRESULT error) {
        BOOL flag{};
        require(invoke->Invoke() == error && toggle->Toggle() == error && expand->Expand() == error &&
                toggle->get_ToggleState(&checked) == error && expand->get_ExpandCollapseState(&expanded) == error &&
                item->get_IsSelected(&flag) == error && selection->get_CanSelectMultiple(&flag) == error &&
                selection->get_IsSelectionRequired(&flag) == error && changes == 3, "A stale pattern remained active");
    };
    unavailable(static_cast<HRESULT>(UIA_E_NOTSUPPORTED));
    f.wrapper->remove(*group);
    unavailable(static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
}

// A client may hold the original pattern when a row becomes read-only or changes role.
void retained_values(Controls& f) {
    const auto peer = automation_peer(*f.slider);
    const auto range = peer.query<IRangeValueProvider>();
    require(range->get_IsReadOnly(nullptr) == E_POINTER && range->get_Value(nullptr) == E_POINTER,
            "Missing range outputs");
    for (double invalid : {-1., 101., std::numeric_limits<double>::quiet_NaN()}) {
        require(range->SetValue(invalid) == E_INVALIDARG, "Invalid level accepted");
    }
    double level{};
    THROW_IF_FAILED(range->get_Value(&level));
    require(level == 25, "Invalid writes changed the level");
    f.slider->set_accessibility({.name = L"Mode", .value = ElementAccessibility::Value{L"Stereo", {}}});
    const auto value = peer.query<IValueProvider>();
    BOOL locked{};
    THROW_IF_FAILED(value->get_IsReadOnly(&locked));
    require(locked && value->SetValue(nullptr) == E_INVALIDARG && value->get_Value(nullptr) == E_POINTER,
            "Invalid value arguments or editability");
    constexpr auto unsupported = static_cast<HRESULT>(UIA_E_NOTSUPPORTED);
    require(range->SetValue(0) == unsupported && range->get_Value(&level) == unsupported,
            "The previous range still worked on a text value");

    f.slider->set_accessibility({.name = L"Heading"});
    wil::unique_bstr text;
    const auto stale = [&](HRESULT expected) {
        require(value->get_IsReadOnly(&locked) == expected && value->get_Value(text.put()) == expected &&
                !text && value->SetValue(L"Mono") == expected && range->get_Minimum(&level) == expected,
                "Stale value patterns exposed a different control");
    };
    stale(unsupported);
    f.wrapper->remove(*f.slider);
    stale(static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
}

void collapsed_navigation(Controls& f) {
    using Fragment = wil::com_ptr<IRawElementProviderFragment>;
    const auto navigate = [](const Fragment& from, NavigateDirection direction) {
        Fragment next;
        THROW_IF_FAILED(from->Navigate(direction, next.put()));
        return next;
    };
    const auto list = automation_peer(*f.list).query<IRawElementProviderFragment>();
    const auto first = navigate(list, NavigateDirection_FirstChild);
    require(!!first, "The list had no first item");
    const auto second = navigate(first, NavigateDirection_NextSibling);
    require(!!second, "The list had no second item");
    const auto editor = navigate(list, NavigateDirection_NextSibling);
    const auto group = navigate(list, NavigateDirection_Parent);
    require(!!editor && !!group, "Missing editor or preferences group");
    f.list->set_collapsed(true);
    require(!navigate(list, NavigateDirection_FirstChild) && !navigate(list, NavigateDirection_LastChild),
            "A retained provider entered a collapsed list");
    require(!navigate(list, NavigateDirection_NextSibling) && !navigate(list, NavigateDirection_PreviousSibling) &&
            navigate(list, NavigateDirection_Parent).get() == group.get(), "A collapsed list could not leave by Parent alone");
    require(!navigate(first, NavigateDirection_NextSibling) && !navigate(second, NavigateDirection_PreviousSibling),
            "A retained item reached another hidden item");
    require(navigate(first, NavigateDirection_Parent).get() == list.get(), "A hidden item lost its parent");
    f.rows->set_collapsed(true);
    f.list->set_collapsed(false);
    require(!navigate(list, NavigateDirection_FirstChild), "Reopening a list revealed collapsed rows");
    f.rows->set_collapsed(false);
    require(navigate(list, NavigateDirection_FirstChild).get() == first.get() &&
            navigate(first, NavigateDirection_NextSibling).get() == second.get(), "Reopening lost list navigation");

    const auto slider = automation_peer(*f.slider).query<IRawElementProviderFragment>();
    const auto parent = navigate(slider, NavigateDirection_Parent);
    require(!!parent, "The slider had no parent");
    f.wrapper->set_collapsed(true);
    require(!navigate(slider, NavigateDirection_NextSibling) &&
            navigate(slider, NavigateDirection_Parent).get() == parent.get(), "A hidden layout wrapper changed navigation");
    f.wrapper->set_collapsed(false);

    f.root->set_collapsed(true);
    require(!navigate(editor, NavigateDirection_PreviousSibling) &&
            navigate(editor, NavigateDirection_Parent).get() == group.get(), "A hidden editor lost its navigation boundary");
    f.root->set_collapsed(false);
}

void retained_list(Controls& f) {
    auto peer = automation_peer(*f.list);
    auto scroll = peer.query<IScrollProvider>();
    auto selection = peer.query<ISelectionProvider>();
    auto item = automation_peer(*f.last).query<ISelectionItemProvider>();
    require(scroll->get_HorizontallyScrollable(nullptr) == E_POINTER &&
            scroll->get_VerticallyScrollable(nullptr) == E_POINTER && scroll->get_VerticalViewSize(nullptr) == E_POINTER,
            "Missing scroll outputs");
    require(selection->GetSelection(nullptr) == E_POINTER && selection->get_IsSelectionRequired(nullptr) == E_POINTER &&
            selection->get_CanSelectMultiple(nullptr) == E_POINTER && item->get_IsSelected(nullptr) == E_POINTER &&
            item->get_SelectionContainer(nullptr) == E_POINTER, "Missing selection outputs");
    THROW_IF_FAILED(scroll->Scroll(ScrollAmount_NoAmount, ScrollAmount_NoAmount));
    THROW_IF_FAILED(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 100));
    require(f.list->scroll_limit() > 0 && f.list->scroll_offset() == f.list->scroll_limit(),
            "The final row did not scroll into view");

    f.list->remove(*f.rows);
    BOOL enabled{};
    THROW_IF_FAILED(scroll->get_VerticallyScrollable(&enabled));
    constexpr auto invalid = static_cast<HRESULT>(UIA_E_INVALIDOPERATION);
    require(!enabled && !f.list->scroll_offset() && scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 50) == invalid &&
            scroll->Scroll(ScrollAmount_NoAmount, ScrollAmount_SmallIncrement) == invalid,
            "An empty list accepted a scroll");
    constexpr auto gone = static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
    wil::com_ptr<IRawElementProviderSimple> owner;
    require(item->get_SelectionContainer(owner.put()) == gone && !owner, "A removed item kept its selection owner");
    // Layout reflows the same viewport horizontally while the provider resolves the action.
    struct Wide : Element {
        Wide() { set_preferred_size({2048, 48}); observe_layout(); }
        void on_layout_updated() override {
            observe_layout(false);
            parent()->set_layout({ElementLayout::Kind::scroll, layout::Axis::horizontal});
        }
    };
    f.list->add(std::make_shared<Wide>());
    THROW_IF_FAILED(scroll->SetScrollPercent(50, UIA_ScrollPatternNoScroll));
    double percent{};
    THROW_IF_FAILED(scroll->get_HorizontalScrollPercent(&percent));
    require(percent == 50 && f.list->scroll_offset() == f.list->scroll_limit() / 2, "Wrong horizontal percentage");
    const auto offset = f.list->scroll_offset();
    require(scroll->SetScrollPercent(0, 0) == invalid &&
            scroll->Scroll(ScrollAmount_NoAmount, ScrollAmount_SmallIncrement) == invalid &&
            f.list->scroll_offset() == offset, "A vertical request moved a horizontal viewport");
    THROW_IF_FAILED(scroll->Scroll(ScrollAmount_LargeIncrement, ScrollAmount_NoAmount));
    require(f.list->scroll_offset() == offset + f.list->bounds().width, "Horizontal page did not use viewport width");
    f.list->set_layout({.kind = ElementLayout::Kind::scroll, .axis = layout::Axis::horizontal, .padding = {8, 0, 16, 0}});
    THROW_IF_FAILED(scroll->SetScrollPercent(0, UIA_ScrollPatternNoScroll));
    const auto page = f.list->bounds().width - 24;
    double view{};
    THROW_IF_FAILED(scroll->get_HorizontalViewSize(&view));
    require(view == 100.0 * page / 2048, "Horizontal view size included padding");
    wil::unique_variant reported;
    THROW_IF_FAILED(peer->GetPropertyValue(UIA_ScrollHorizontalViewSizePropertyId, reported.addressof()));
    require(reported.vt == VT_R8 && reported.dblVal == view, "The view size property disagreed with the scroll pattern");
    THROW_IF_FAILED(scroll->Scroll(ScrollAmount_LargeIncrement, ScrollAmount_NoAmount));
    require(f.list->scroll_offset() == page, "Horizontal page included padding");
    THROW_IF_FAILED(scroll->Scroll(ScrollAmount_LargeDecrement, ScrollAmount_NoAmount));
    require(f.list->scroll_offset() == 0, "Horizontal page back did not restore the origin");
    f.list->set_enabled(false);
    constexpr auto disabled = static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED);
    require(scroll->Scroll(ScrollAmount_SmallIncrement, ScrollAmount_NoAmount) == disabled &&
            scroll->SetScrollPercent(0, UIA_ScrollPatternNoScroll) == disabled, "A disabled viewport accepted scrolling");
    f.list->set_enabled(true);
    f.list->set_layout({});
    constexpr auto unsupported = static_cast<HRESULT>(UIA_E_NOTSUPPORTED);
    require(scroll->get_HorizontalScrollPercent(&percent) == unsupported &&
            scroll->Scroll(ScrollAmount_SmallDecrement, ScrollAmount_NoAmount) == unsupported &&
            scroll->SetScrollPercent(0, UIA_ScrollPatternNoScroll) == unsupported, "A former viewport still scrolled");

    f.list->set_accessibility({.name = L"Placeholder"});
    wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy> selected;
    const auto selection2 = peer.query<ISelectionProvider2>();
    int selCount{};
    wil::com_ptr<IRawElementProviderSimple> selItem;
    require(selection->GetSelection(selected.put()) == static_cast<HRESULT>(UIA_E_NOTSUPPORTED) && !selected &&
            selection2->get_ItemCount(&selCount) == static_cast<HRESULT>(UIA_E_NOTSUPPORTED) &&
            selection2->get_FirstSelectedItem(selItem.put()) == static_cast<HRESULT>(UIA_E_NOTSUPPORTED),
            "A placeholder advertised the original selection");
    f.root->remove(*f.list);
    double size{};
    require(scroll->get_VerticalViewSize(&size) == gone && selection->GetSelection(selected.put()) == gone && !selected &&
            selection2->get_ItemCount(&selCount) == gone && selection2->get_LastSelectedItem(selItem.put()) == gone &&
            peer.query<IItemContainerProvider>()->FindItemByProperty(nullptr, 0, VARIANT{}, selItem.put()) == gone,
            "A detached list still exposed scroll or selection state");
}

// A UIA Invoke is posted. The control can change before the dispatcher runs it.
void queued_invoke(Controls& f) {
    const auto queue = [&] {
        auto row = std::make_shared<Element>();
        row->set_accessibility({.name = L"Action", .invoke = [] { throw std::runtime_error("Stale Invoke"); }});
        f.wrapper->add(row);
        THROW_IF_FAILED(automation_peer(*row).query<IInvokeProvider>()->Invoke());
        return row;
    };
    queue()->set_enabled(false);
    f.wrapper->remove(*queue());
    queue()->set_accessibility({.name = L"Label"});
    const auto before = f.calls;
    queue()->set_accessibility({.name = L"Action", .invoke = [&] { ++f.calls; }});
    require(f.app.post([] { PostQuitMessage(0); }), "Could not queue exit after Invoke");
    require(f.app.run() == 0 && f.calls == before + 1, "Queued Invoke missed the current handler");
}

// Automation clients retain both the HWND root and its fragments after a window closes.
int fragments(const testing::Options& options) {
    Controls f(options.warp);
    SendMessageW(f.window->hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
    auto button = automation_peer(*f.button);
    require(!!button, "The window did not attach its automation tree");
    // Moving a window many times before the next dispatcher turn needs just one geometry pass.
    const auto update = RegisterWindowMessageW(L"Composia.ElementWindow.Update");
    const auto drain = [&] {
        MSG msg{};
        int count{};
        while (PeekMessageW(&msg, f.window->hwnd(), update, update, PM_REMOVE)) {
            DispatchMessageW(&msg);
            ++count;
        }
        return count;
    };
    drain();
    WINDOWPOS position{};
    position.hwnd = f.window->hwnd();
    position.flags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
    for (int x = 0; x < 32; ++x) {
        position.x = x;
        SendMessageW(position.hwnd, WM_WINDOWPOSCHANGED, 0, reinterpret_cast<LPARAM>(&position));
    }
    require(drain() == 1, "A burst of moves queued more than one update");
    f.window->elements().focus(nullptr);
    drain();  // The focus change schedules a repaint of its own.
    f.window->set_enabled(false);
    f.window->set_enabled(true);
    require(drain() == 1, "Window enable changes did not share a deferred geometry update");
    auto child = button.query<IRawElementProviderFragment>();
    wil::com_ptr<IRawElementProviderFragmentRoot> root;
    THROW_IF_FAILED(child->get_FragmentRoot(root.put()));
    auto host = root.query<IRawElementProviderFragment>();
    auto simple = root.query<IRawElementProviderSimple>();
    for (auto* provider : {simple.get(), button.get()}) {
        require(provider->get_ProviderOptions(nullptr) == E_POINTER &&
                provider->get_HostRawElementProvider(nullptr) == E_POINTER &&
                provider->GetPatternProvider(UIA_InvokePatternId, nullptr) == E_POINTER &&
                provider->GetPropertyValue(UIA_NamePropertyId, nullptr) == E_POINTER, "Missing provider output");
    }
    for (auto* fragment : {host.get(), child.get()}) {
        require(fragment->Navigate(NavigateDirection_Parent, nullptr) == E_POINTER &&
                fragment->GetRuntimeId(nullptr) == E_POINTER && fragment->GetEmbeddedFragmentRoots(nullptr) == E_POINTER &&
                fragment->get_BoundingRectangle(nullptr) == E_POINTER && fragment->get_FragmentRoot(nullptr) == E_POINTER,
                "Missing fragment output");
    }
    require(root->GetFocus(nullptr) == E_POINTER && root->ElementProviderFromPoint(0, 0, nullptr) == E_POINTER,
            "Missing fragment root output");

    UiaRect box{};
    RECT window{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(f.window->hwnd(), &window));
    THROW_IF_FAILED(host->get_BoundingRectangle(&box));
    require(box.left == window.left && box.top == window.top && box.width == window.right - window.left &&
            box.height == window.bottom - window.top, "The automation root lost the window's screen coordinates");
    wil::com_ptr<IRawElementProviderFragment> hit;
    THROW_IF_FAILED(root->ElementProviderFromPoint(box.left - 1, box.top - 1, hit.put()));
    require(hit.get() == host.get(), "The window returned a child outside its bounds");
    wil::com_ptr<IUnknown> invoke;
    THROW_IF_FAILED(simple->GetPatternProvider(UIA_InvokePatternId, invoke.put()));
    require(!invoke, "The window advertised its child's Invoke pattern");
    THROW_IF_FAILED(child->SetFocus());
    THROW_IF_FAILED(host->SetFocus());
    THROW_IF_FAILED(root->GetFocus(hit.put()));
    require(hit.get() == child.get(), "The root lost logical focus");
    require(f.window->elements().key({VK_RETURN, true}) && f.calls == 1, "Enter did not invoke the focused button");

    collapsed_navigation(f);
    retained_values(f);
    retained_list(f);
    queued_invoke(f);
    f.window.reset();
    constexpr auto gone = static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
    for (auto* fragment : {host.get(), child.get()}) {
        box = {1, 2, 3, 4};
        require(fragment->get_BoundingRectangle(&box) == gone && !box.width && !box.height &&
                fragment->SetFocus() == gone && fragment->Navigate(NavigateDirection_Parent, hit.put()) == gone &&
                !hit, "A closed window left a live fragment");
    }
    require(root->GetFocus(hit.put()) == gone && root->ElementProviderFromPoint(0, 0, hit.put()) == gone &&
            child->get_FragmentRoot(root.put()) == gone && !root &&
            simple->GetPatternProvider(UIA_InvokePatternId, invoke.put()) == gone &&
            button->GetPatternProvider(UIA_InvokePatternId, invoke.put()) == gone,
            "A disconnected provider still exposed its tree");
    return 0;
}

int inspect(const testing::Options& options) {
    Controls f(options.warp);
    const auto hwnd = f.window->hwnd();
    // The UI callback can finish after the inspector's wait times out.
    wil::unique_event done;
    done.create();
    std::exception_ptr geometryError;
    std::exception_ptr error;
    f.window->invalidate();
    UpdateWindow(hwnd);
    const auto b = f.slider->viewport_bounds();
    const auto scale = f.window->scale();
    const auto pixel = testing::surface_pixel(f.app, f.window->composition_target().surface(),
                                              LONG((b.x + b.width - 5) * scale), LONG((b.y + 5) * scale));
    require(testing::matches(pixel, 0x287078), "Keyboard focus was missing from the painted slider");
    std::jthread inspector([&] {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
            wil::com_ptr<IUIAutomation> client;
            THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                             IID_PPV_ARGS(client.put())));
            Node pane;
            THROW_IF_FAILED(client->ElementFromHandle(hwnd, pane.put()));
            auto byId = [&](const wchar_t* id) {
                return find(client.get(), pane.get(), UIA_AutomationIdPropertyId, id);
            };
            auto group = byId(L"preferences"), slider = byId(L"volume"), list = byId(L"devices"),
                 item = byId(L"device7"), button = byId(L"apply");
            auto editor = find(client.get(), group.get(), UIA_NamePropertyId, L"Notes");
            wil::com_ptr<IUIAutomationTreeWalker> walker;
            THROW_IF_FAILED(client->get_ControlViewWalker(walker.put()));
            Node parent;
            THROW_IF_FAILED(walker->GetParentElement(slider.get(), parent.put()));
            same(client.get(), parent.get(), group.get(), "Layout-only wrapper exposed");
            THROW_IF_FAILED(walker->GetParentElement(editor.get(), parent.put()));
            same(client.get(), parent.get(), group.get(), "Rich Edit parent mismatch");
            Node sibling;
            THROW_IF_FAILED(walker->GetPreviousSiblingElement(editor.get(), sibling.put()));
            same(client.get(), sibling.get(), list.get(), "Mixed native/custom siblings");
            Node label;
            THROW_IF_FAILED(slider->get_CurrentLabeledBy(label.put()));
            same(client.get(), label.get(), byId(L"label").get(), "Label relation");
            wil::unique_bstr help;
            THROW_IF_FAILED(button->get_CurrentHelpText(help.put()));
            require(help && std::wstring_view{help.get()} == L"Apply the device settings",
                "The tooltip was not the help text of an element without one");
            wil::com_ptr<IUIAutomationElementArray> targets;
            THROW_IF_FAILED(button->get_CurrentControllerFor(targets.put()));
            Node target;
            THROW_IF_FAILED(targets->GetElement(0, target.put()));
            same(client.get(), target.get(), slider.get(), "Controller relation");
            auto range = pattern<IUIAutomationRangeValuePattern>(slider.get(), UIA_RangeValuePatternId);
            auto listener = winrt::make_self<PropertyChanges>();
            PROPERTYID properties[] = {UIA_RangeValueValuePropertyId, UIA_NamePropertyId,
                                       UIA_ItemStatusPropertyId, UIA_ValueValuePropertyId, UIA_ScrollVerticalScrollPercentPropertyId};
            THROW_IF_FAILED(client->AddPropertyChangedEventHandlerNativeArray(
                group.get(), TreeScope_Subtree, nullptr, listener.get(), properties, static_cast<int>(std::size(properties))));
            auto unsubscribe =
                wil::scope_exit([&] { client->RemovePropertyChangedEventHandler(group.get(), listener.get()); });
            SendMessageW(hwnd, WM_KEYDOWN, VK_RIGHT, 1);
            double current{};
            THROW_IF_FAILED(range->get_CurrentValue(&current));
            require(current == 26, "Keyboard range action");
            THROW_IF_FAILED(range->SetValue(62));
            THROW_IF_FAILED(range->get_CurrentValue(&current));
            require(current == 62 && FAILED(range->SetValue(101)), "Range write or bounds check");
            require(WaitForSingleObject(listener->rangeChanged.get(), 5000) == WAIT_OBJECT_0,
                    "Missing range property event");
            auto scroll = pattern<IUIAutomationScrollPattern>(list.get(), UIA_ScrollPatternId);
            THROW_IF_FAILED(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 100));
            THROW_IF_FAILED(scroll->get_CurrentVerticalScrollPercent(&current));
            require(current == 100, "Scrolling did not use arranged extent");
            require(WaitForSingleObject(listener->scrolled.get(), 5000) == WAIT_OBJECT_0,
                    "The scroll event did not report the new percentage");
            auto selection = pattern<IUIAutomationSelectionItemPattern>(item.get(), UIA_SelectionItemPatternId);
            auto value = pattern<IUIAutomationValuePattern>(item.get(), UIA_ValuePatternId);
            wil::unique_bstr mode;
            BOOL readOnly{};
            THROW_IF_FAILED(value->get_CurrentValue(mode.put()));
            THROW_IF_FAILED(value->get_CurrentIsReadOnly(&readOnly));
            wil::unique_bstr mono{SysAllocString(L"Mono")};
            require(std::wstring_view(mode.get()) == L"Stereo" && readOnly && FAILED(value->SetValue(mono.get())),
                    "Read-only item value");
            VARIANT level{};
            THROW_IF_FAILED(item->GetCurrentPropertyValue(UIA_LevelPropertyId, &level));
            require(level.vt == VT_I4 && level.lVal == 1, "An item's level was not exposed");
            VARIANT position{}, size{};
            THROW_IF_FAILED(item->GetCurrentPropertyValue(UIA_PositionInSetPropertyId, &position));
            THROW_IF_FAILED(item->GetCurrentPropertyValue(UIA_SizeOfSetPropertyId, &size));
            require(position.vt == VT_I4 && position.lVal == 7 && size.vt == VT_I4 && size.lVal == 7,
                    "An item's place in its set was not exposed");
            wil::unique_bstr accelerator;
            THROW_IF_FAILED(button->get_CurrentAcceleratorKey(accelerator.put()));
            require(accelerator && std::wstring_view(accelerator.get()) == L"Ctrl+Enter", "An accelerator key was not exposed");
            auto divider = byId(L"divider");
            BOOL content{TRUE}, control{FALSE};
            THROW_IF_FAILED(divider->get_CurrentIsContentElement(&content));
            THROW_IF_FAILED(divider->get_CurrentIsControlElement(&control));
            require(!content && control, "A separator was reported as content, or not as a control");
            THROW_IF_FAILED(selection->Select());
            require(FAILED(selection->RemoveFromSelection()), "Required selection was cleared");
            auto container = pattern<IUIAutomationSelectionPattern>(list.get(), UIA_SelectionPatternId);
            wil::com_ptr<IUIAutomationElementArray> selected;
            THROW_IF_FAILED(container->GetCurrentSelection(selected.put()));
            Node choice;
            THROW_IF_FAILED(selected->GetElement(0, choice.put()));
            same(client.get(), choice.get(), item.get(), "Selected option mismatch");
            auto container2 = pattern<IUIAutomationSelectionPattern2>(list.get(), UIA_SelectionPattern2Id);
            int selCount{};
            Node firstSel, lastSel, curSel;
            THROW_IF_FAILED(container2->get_CurrentItemCount(&selCount));
            THROW_IF_FAILED(container2->get_CurrentFirstSelectedItem(firstSel.put()));
            THROW_IF_FAILED(container2->get_CurrentLastSelectedItem(lastSel.put()));
            THROW_IF_FAILED(container2->get_CurrentCurrentSelectedItem(curSel.put()));
            require(selCount == 1 && firstSel && lastSel && curSel, "SelectionPattern2 missed retained selection");
            same(client.get(), firstSel.get(), item.get(), "SelectionPattern2 first mismatch");
            same(client.get(), lastSel.get(), item.get(), "SelectionPattern2 last mismatch");
            same(client.get(), curSel.get(), item.get(), "SelectionPattern2 current mismatch");
            THROW_IF_FAILED(item->SetFocus());
            BOOL focused{};
            THROW_IF_FAILED(item->get_CurrentHasKeyboardFocus(&focused));
            require(focused, "UIA logical focus");
            SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 1);
            THROW_IF_FAILED(editor->get_CurrentHasKeyboardFocus(&focused));
            require(focused, "Tab to native text fragment");
            auto text = pattern<IUIAutomationTextPattern>(editor.get(), UIA_TextPatternId);
            wil::com_ptr<IUIAutomationTextRange> doc;
            THROW_IF_FAILED(text->get_DocumentRange(doc.put()));
            wil::unique_bstr contents;
            THROW_IF_FAILED(doc->GetText(-1, contents.put()));
            require(std::wstring_view(contents.get()).starts_with(L"Surround sound"), "Text range");
            // Removing an editor listener must leave the group subscription active.
            auto second = winrt::make_self<PropertyChanges>();
            PROPERTYID property = UIA_ValueValuePropertyId;
            THROW_IF_FAILED(client->AddPropertyChangedEventHandlerNativeArray(
                editor.get(), TreeScope_Element, nullptr, second.get(), &property, 1));
            THROW_IF_FAILED(client->RemovePropertyChangedEventHandler(editor.get(), second.get()));
            auto replacement = wil::make_bstr(L"Stereo mix");
            THROW_IF_FAILED(pattern<IUIAutomationValuePattern>(editor.get(), UIA_ValuePatternId)->SetValue(replacement.get()));
            require(WaitForSingleObject(listener->editorChanged.get(), 5000) == WAIT_OBJECT_0,
                    "An editor update did not reach the remaining group subscription");
            THROW_IF_FAILED(pattern<IUIAutomationInvokePattern>(button.get(), UIA_InvokePatternId)->Invoke());
            // Order this mutation after the queued Invoke and before the next UIA read.
            require(f.app.post([&] {
                const auto signal = wil::scope_exit([&] { done.SetEvent(); });
                try {
                    wil::com_ptr<IRawElementProviderFragmentRoot> provider;
                    THROW_IF_FAILED(f.window->automation_provider()->QueryInterface(IID_PPV_ARGS(provider.put())));
                    auto rect = f.slider->viewport_bounds(true);
                    POINT origin{};
                    ClientToScreen(hwnd, &origin);
                    wil::com_ptr<IRawElementProviderFragment> hit;
                    THROW_IF_FAILED(provider->ElementProviderFromPoint(origin.x + (rect.x + 2) * f.window->scale(),
                                                                       origin.y + (rect.y + 2) * f.window->scale(),
                                                                       hit.put()));
                    VARIANT id{};
                    const auto clear = wil::scope_exit([&] { VariantClear(&id); });
                    THROW_IF_FAILED(
                        hit.query<IRawElementProviderSimple>()->GetPropertyValue(UIA_AutomationIdPropertyId, &id));
                    require(id.vt == VT_BSTR && std::wstring_view(id.bstrVal) == L"volume",
                            "Screen hit returned wrong fragment");
                    require(f.window->focus_element(*f.editor), "Could not focus the editor before deactivation");
                    SetFocus(nullptr);
                    require(!f.window->focused() && !f.window->elements().focused(),
                            "Focus loss left a stale tab stop");
                    f.window->focus();
                    require(f.editor->focused(), "Returning HWND focus lost the last retained tab stop");
                    provider_contracts(f);
                    removed_during_layout(f);
                    recycled_patterns(f);
                    f.wrapper->set_enabled(false);
                    f.rows->remove(*f.last);
                    f.editor->set_accessibility({.name = L"Listening notes"});
                    auto applied = *f.button->accessibility();
                    applied.itemStatus = L"Applied";
                    applied.helpText = L"Settings saved";
                    applied.acceleratorKey.clear();
                    applied.describedBy = {f.heading};
                    f.button->set_accessibility(std::move(applied));
                } catch (...) { geometryError = std::current_exception(); }
            }),
                    "Mutation scheduling");
            require(WaitForSingleObject(done.get(), 5000) == WAIT_OBJECT_0, "Mutation timeout");
            if (geometryError) {
                std::rethrow_exception(geometryError);
            }
            require(WaitForSingleObject(listener->editorRenamed.get(), 5000) == WAIT_OBJECT_0,
                    "Missing name change on the native text fragment");
            require(WaitForSingleObject(listener->statusChanged.get(), 5000) == WAIT_OBJECT_0,
                    "The Apply button did not publish its status");
            THROW_IF_FAILED(button->get_CurrentHelpText(help.put()));
            THROW_IF_FAILED(button->get_CurrentAcceleratorKey(accelerator.put()));
            require(help && std::wstring_view(help.get()) == L"Settings saved" && !SysStringLen(accelerator.get()),
                    "A retained button exposed stale instructions");
            THROW_IF_FAILED(button->get_CurrentDescribedBy(targets.put()));
            require(!!targets, "Missing description relation");
            THROW_IF_FAILED(targets->GetElement(0, target.put()));
            same(client.get(), target.get(), label.get(), "Updated description relation");
            BOOL enabled{};
            THROW_IF_FAILED(slider->get_CurrentIsEnabled(&enabled));
            require(!enabled && FAILED(range->SetValue(50)), "Disabled ancestor accepted an action");
            require(FAILED(selection->Select()), "Detached pattern still usable");
        } catch (...) { error = std::current_exception(); }
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    });
    f.app.run();
    inspector.join();
    if (error) {
        std::rethrow_exception(error);
    }
    require(f.calls == 1, "Invoke did not execute on application thread");
    return 0;
}
int fixture(const testing::Options& options) {
    Controls f(options.warp);
    auto apply = *f.button->accessibility();
    apply.invoke = [&] {
        THROW_IF_FAILED(announce(automation_peer(*f.button).get(), L"Audio settings applied", L"audio.apply"));
    };
    f.button->set_accessibility(std::move(apply));
    std::cout << reinterpret_cast<UINT_PTR>(f.window->hwnd()) << std::endl;
    return f.app.run();
}
void range_input() {
    using Range = ElementAccessibility::RangeValue;
    auto slider = std::make_shared<Element>();
    slider->set_focusable(true);
    slider->set_accessibility({.value = Range{25, 0, 100, 2, 10, [&](double v) { slider->set_accessible_value(v); }}});
    ElementTree tree(slider);
    tree.set_viewport({100, 40});
    require(tree.focus(slider.get()), "Custom slider did not take focus");
    const auto value = [&] { return std::get<Range>(slider->accessibility()->value).value; };
    struct Step { unsigned key; double expected; };
    for (const auto step : {Step{VK_PRIOR, 35}, Step{VK_NEXT, 25}, Step{VK_HOME, 0}, Step{VK_LEFT, 0},
                            Step{VK_UP, 2}, Step{VK_END, 100}, Step{VK_RIGHT, 100}, Step{VK_DOWN, 98}}) {
        require(tree.key({step.key, true}) && value() == step.expected, "Custom slider did not clamp or step correctly");
    }
    // Held arrow keys must keep stepping range controls.
    require(tree.key({VK_LEFT, true, false, false, false, 1LL << 30}) && value() == 96 &&
            tree.key({VK_RIGHT, true, false, false, false, 1LL << 30}) && value() == 98,
            "Held arrow key repeats stopped stepping a range control");
    require(!tree.key({VK_F2, true}) && !tree.key({VK_HOME, true, true}) && value() == 98,
            "A slider consumed an unrelated key");
    for (auto invalid : {-1.0, 101.0, std::numeric_limits<double>::quiet_NaN()}) {
        require(testing::throws<std::invalid_argument>([&] { slider->set_accessible_value(invalid); }) &&
                testing::throws<std::invalid_argument>([&] { slider->set_accessibility({.value = Range{invalid}}); }) &&
                value() == 98, "An invalid range update replaced the previous value");
    }
    require(testing::throws<std::logic_error>([&] { slider->set_accessible_value(L"text"); }),
            "A range accepted a string value");
    slider->clear_accessibility();
    slider->clear_accessibility();
    require(testing::throws<std::logic_error>([&] { slider->set_accessible_value(1); }) && !tree.key({VK_HOME, true}),
            "A cleared range remained editable");
}
int selection_model(const testing::Options&) {
    range_input();
    auto group = std::make_shared<Element>(), nested = std::make_shared<Element>();
    unsigned changes{};
    group->set_accessibility({.selection = ElementAccessibility::Selection{true, true, [&] { ++changes; }}});
    nested->set_accessibility({.selection = ElementAccessibility::Selection{false, false, {}}});
    auto item = [] {
        auto e = std::make_shared<Element>();
        e->set_accessibility({.selected = false});
        return e;
    };
    auto a = item(), b = item(), c = item();
    group->add(a);
    group->add(b);
    group->add(nested);
    nested->add(c);
    require(a->select_item(SelectionAction::select) && b->select_item(SelectionAction::add) &&
                *a->accessibility()->selected && *b->accessibility()->selected,
            "Multi-selection");
    c->select_item(SelectionAction::select);
    require(a->select_item(SelectionAction::remove) && !b->select_item(SelectionAction::remove) &&
                *c->accessibility()->selected && changes == 2,
            "Selection group isolation or required selection");
    require(a->select_item(SelectionAction::select) && !*b->accessibility()->selected, "Exclusive selection");
    b->set_focusable(true);
    ElementTree tree(group);
    tree.set_viewport({100, 40});
    require(tree.focus(b.get()) && tree.key({VK_SPACE, true, false, true}) &&
            *a->accessibility()->selected && *b->accessibility()->selected, "Ctrl+Space did not extend selection");
    // Held Ctrl+Space repeats are consumed without toggling selection again.
    require(tree.key({VK_SPACE, true, false, true, false, 1LL << 30}) && *b->accessibility()->selected,
            "Held Ctrl+Space repeated selection toggle");
    require(tree.key({VK_SPACE, true, false, true}) && !*b->accessibility()->selected &&
            tree.key({VK_SPACE, true}) && !*a->accessibility()->selected, "Keyboard selection ignored its modifiers");
    a->select_item(SelectionAction::select);
    group->remove(*a);
    require(*b->accessibility()->selected, "Removing the selected item left a required group empty");

    // Held Enter and Space repeats are consumed without re-invoking an element's invoke action.
    unsigned invokes{};
    auto button = std::make_shared<Element>();
    button->set_focusable(true);
    button->set_accessibility({.invoke = [&] { ++invokes; }});
    group->add(button);
    require(tree.focus(button.get()), "Could not focus invokable element");
    require(tree.key({VK_RETURN, true}) && invokes == 1 &&
            tree.key({VK_RETURN, true, false, false, false, 1LL << 30}) && invokes == 1 &&
            tree.key({VK_SPACE, true}) && invokes == 2 &&
            tree.key({VK_SPACE, true, false, false, false, 1LL << 30}) && invokes == 2,
            "Held Enter or Space repeated an element's invoke action");

    // Outside any selection container, Space falls through to invoke (still ignoring repeats).
    unsigned unownedInvokes{};
    auto standalone = std::make_shared<Element>();
    standalone->set_focusable(true);
    standalone->set_accessibility({.invoke = [&] { ++unownedInvokes; }, .selected = false});
    ElementTree standaloneTree(standalone);
    standaloneTree.set_viewport({100, 40});
    require(standaloneTree.focus(standalone.get()) &&
            standaloneTree.key({VK_SPACE, true}) && unownedInvokes == 1 &&
            standaloneTree.key({VK_SPACE, true, false, false, false, 1LL << 30}) && unownedInvokes == 1,
            "Space did not fall through to invoke outside a selection container");
    return 0;
}
}
// A relationship can name an element in another window, as a field names its popup's list.
int relations(const testing::Options& options) {
    Application app{options.warp};
    auto trigger = std::make_shared<Row>(app, L"Trigger", UIA_ComboBoxControlTypeId, L"trigger");
    auto choices = std::make_shared<Row>(app, L"Choices", UIA_ListControlTypeId, L"choices");
    trigger->set_focusable(true);
    auto described = *trigger->accessibility();
    described.controllerFor = {choices};
    described.labeledBy = choices;
    trigger->set_accessibility(std::move(described));
    ElementWindow first{app, L"First", 200, 100, trigger};
    auto second = std::make_unique<ElementWindow>(app, L"Second", 200, 100, choices);
    first.show(SW_SHOWNOACTIVATE);
    second->show(SW_SHOWNOACTIVATE);
    const auto hwnd = first.hwnd();
    std::exception_ptr error;
    wil::unique_event destroyed{wil::EventOptions::ManualReset};
    std::jthread inspector([&] {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
            wil::com_ptr<IUIAutomation> client;
            THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(client.put())));
            Node pane;
            THROW_IF_FAILED(client->ElementFromHandle(hwnd, pane.put()));
            auto node = find(client.get(), pane.get(), UIA_AutomationIdPropertyId, L"trigger");
            wil::com_ptr<IUIAutomationElementArray> controlled;
            THROW_IF_FAILED(node->get_CurrentControllerFor(controlled.put()));
            int count{};
            if (controlled) { THROW_IF_FAILED(controlled->get_Length(&count)); }
            require(count == 1, "A relationship to another window's element was dropped");
            Node target;
            THROW_IF_FAILED(controlled->GetElement(0, target.put()));
            wil::unique_bstr name;
            THROW_IF_FAILED(target->get_CurrentName(name.put()));
            require(name && std::wstring_view(name.get()) == L"Choices", "The relationship named the wrong element");
            Node label;
            THROW_IF_FAILED(node->get_CurrentLabeledBy(label.put()));
            require(!!label, "A label in another window was dropped");
            app.post([&] {
                second.reset();
                destroyed.SetEvent();
            });
            require(WaitForSingleObject(destroyed.get(), 5000) == WAIT_OBJECT_0, "The second window was not destroyed");
            controlled.reset();
            THROW_IF_FAILED(node->get_CurrentControllerFor(controlled.put()));
            count = 0;
            if (controlled) { THROW_IF_FAILED(controlled->get_Length(&count)); }
            require(count == 0, "A relationship outlived the window of its element");

            // Multiple child insertions in one update coalesce to the same StructureChanged count as one,
            // structure changes flush before synchronous FocusChanged, and moving a hidden window
            // suppresses offscreen BoundingRectangle updates until the window is shown again.
            struct EventRecorder : winrt::implements<EventRecorder,
                IUIAutomationStructureChangedEventHandler,
                IUIAutomationFocusChangedEventHandler,
                IUIAutomationPropertyChangedEventHandler> {
                std::mutex lock;
                std::string order;
                int structureEvents{};
                int boundsEvents{};
                std::optional<double> lastLeft;
                std::optional<bool> lastOffscreen;
                std::wstring lastName;
                wil::unique_event sentinel{wil::EventOptions::ManualReset};
                wil::unique_event structureSeen{wil::EventOptions::ManualReset};
                wil::unique_event focused{wil::EventOptions::ManualReset};
                wil::unique_event offscreenChanged{wil::EventOptions::ManualReset};
                wil::unique_event boundsChanged{wil::EventOptions::ManualReset};
                HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(
                    IUIAutomationElement*, StructureChangeType type, SAFEARRAY*) noexcept override {
                    if (type == StructureChangeType_ChildrenInvalidated) {
                        std::lock_guard g(lock);
                        ++structureEvents;
                        order.push_back('S');
                        structureSeen.SetEvent();
                    }
                    return S_OK;
                }
                HRESULT STDMETHODCALLTYPE HandleFocusChangedEvent(IUIAutomationElement* sender) noexcept override {
                    if (!sender) { return S_OK; }
                    wil::unique_bstr id;
                    if (SUCCEEDED(sender->get_CurrentAutomationId(id.put())) && id &&
                        std::wstring_view{id.get()} == L"focus-new") {
                        std::lock_guard g(lock);
                        order.push_back('F');
                        focused.SetEvent();
                    }
                    return S_OK;
                }
                HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(
                    IUIAutomationElement*, PROPERTYID id, VARIANT value) noexcept override {
                    std::lock_guard g(lock);
                    if (id == UIA_NamePropertyId && value.vt == VT_BSTR && value.bstrVal) {
                        lastName = value.bstrVal;
                        sentinel.SetEvent();
                    } else if (id == UIA_IsOffscreenPropertyId && value.vt == VT_BOOL) {
                        lastOffscreen = value.boolVal == VARIANT_TRUE;
                        offscreenChanged.SetEvent();
                    } else if (id == UIA_BoundingRectanglePropertyId && value.vt == (VT_ARRAY | VT_R8) && value.parray) {
                        double* coords{};
                        if (SUCCEEDED(SafeArrayAccessData(value.parray, reinterpret_cast<void**>(&coords)))) {
                            lastLeft = coords[0];
                            SafeArrayUnaccessData(value.parray);
                        }
                        ++boundsEvents;
                        boundsChanged.SetEvent();
                    }
                    return S_OK;
                }
            };
            auto recorder = winrt::make_self<EventRecorder>();
            PROPERTYID watchedProps[] = {UIA_NamePropertyId, UIA_IsOffscreenPropertyId, UIA_BoundingRectanglePropertyId};
            THROW_IF_FAILED(client->AddStructureChangedEventHandler(node.get(), TreeScope_Element, nullptr, recorder.get()));
            THROW_IF_FAILED(client->AddFocusChangedEventHandler(nullptr, recorder.get()));
            THROW_IF_FAILED(client->AddPropertyChangedEventHandlerNativeArray(
                node.get(), TreeScope_Element, nullptr, recorder.get(), watchedProps, static_cast<int>(std::size(watchedProps))));
            auto unhook = wil::scope_exit([&] {
                client->RemovePropertyChangedEventHandler(node.get(), recorder.get());
                client->RemoveFocusChangedEventHandler(recorder.get());
                client->RemoveStructureChangedEventHandler(node.get(), recorder.get());
            });
            const auto run_on_ui = [&](auto fn) {
                auto done = std::make_shared<wil::unique_event>(wil::EventOptions::ManualReset);
                require(app.post([f = std::move(fn), done]() mutable {
                    f();
                    done->SetEvent();
                }), "Could not post work to the UI thread");
                require(WaitForSingleObject(done->get(), 5000) == WAIT_OBJECT_0, "UI thread work timed out");
            };
            const auto drain_uia = [&](std::wstring tag) {
                recorder->sentinel.ResetEvent();
                run_on_ui([&trigger, &first, tag]() {
                    // Drain any queued ElementWindow update message first, then raise a Name sentinel.
                    MSG msg{};
                    while (PeekMessageW(&msg, first.hwnd(), 0xC000, 0xFFFF, PM_REMOVE)) { DispatchMessageW(&msg); }
                    auto info = *trigger->accessibility();
                    info.name = tag;
                    trigger->set_accessibility(std::move(info));
                });
                require(WaitForSingleObject(recorder->sentinel.get(), 5000) == WAIT_OBJECT_0,
                    "UIA sentinel event did not arrive");
            };
            // Adding a focusable child and immediately focusing it must flush StructureChanged before FocusChanged.
            {
                std::lock_guard g(recorder->lock);
                recorder->order.clear();
            }
            recorder->focused.ResetEvent();
            run_on_ui([&app, &trigger, &first]() {
                auto added = std::make_shared<Row>(app, L"Focused item", UIA_ListItemControlTypeId, L"focus-new");
                added->set_focusable(true);
                trigger->add(added);
                first.focus();
                require(first.focus_element(*added), "Newly added child did not take focus");
            });
            require(WaitForSingleObject(recorder->focused.get(), 5000) == WAIT_OBJECT_0,
                "FocusChanged did not arrive for newly added child");
            drain_uia(L"Trigger-focus");
            {
                std::lock_guard g(recorder->lock);
                const auto sPos = recorder->order.find('S');
                const auto fPos = recorder->order.find('F');
                require(sPos != std::string::npos && fPos != std::string::npos && sPos < fPos,
                    ("Expected StructureChanged before FocusChanged, observed order: " + recorder->order).c_str());
            }

            // Multiple child insertions in one update coalesce instead of firing per child.
            {
                std::lock_guard g(recorder->lock);
                recorder->structureEvents = 0;
            }
            recorder->structureSeen.ResetEvent();
            run_on_ui([&app, &trigger]() {
                for (int i = 0; i < 20; ++i) {
                    trigger->add(std::make_shared<Row>(app, L"Item " + std::to_wstring(i), UIA_ListItemControlTypeId,
                        L"item-" + std::to_wstring(i)));
                }
            });
            require(WaitForSingleObject(recorder->structureSeen.get(), 5000) == WAIT_OBJECT_0,
                "Coalesced StructureChanged event did not arrive");
            drain_uia(L"Trigger-batch");
            {
                std::lock_guard g(recorder->lock);
                require(recorder->structureEvents > 0 && recorder->structureEvents < 8,
                    ("Expected coalesced StructureChanged events for 20 insertions, got " +
                     std::to_string(recorder->structureEvents)).c_str());
            }

            // Moving a hidden window must not raise BoundingRectangle while hidden, and must report
            // the moved coordinates once shown again.
            RECT initialRect{};
            THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &initialRect));
            recorder->offscreenChanged.ResetEvent();
            run_on_ui([&first]() { ShowWindow(first.hwnd(), SW_HIDE); });
            drain_uia(L"Trigger-hide");
            require(WaitForSingleObject(recorder->offscreenChanged.get(), 5000) == WAIT_OBJECT_0,
                "Hiding window did not raise IsOffscreen");
            {
                std::lock_guard g(recorder->lock);
                recorder->boundsEvents = 0;
            }
            run_on_ui([&first, initialRect]() {
                THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(first.hwnd(), nullptr,
                    initialRect.left + 40, initialRect.top + 30, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
            });
            drain_uia(L"Trigger-hidden-move");
            {
                std::lock_guard g(recorder->lock);
                require(recorder->boundsEvents == 0,
                    "Moving a hidden window raised offscreen-to-offscreen BoundingRectangle");
            }
            recorder->offscreenChanged.ResetEvent();
            recorder->boundsChanged.ResetEvent();
            run_on_ui([&first]() { ShowWindow(first.hwnd(), SW_SHOWNOACTIVATE); });
            drain_uia(L"Trigger-show");
            require(WaitForSingleObject(recorder->boundsChanged.get(), 5000) == WAIT_OBJECT_0,
                "Showing a window moved while hidden did not publish updated BoundingRectangle");
            {
                std::lock_guard g(recorder->lock);
                require(recorder->lastLeft && std::abs(*recorder->lastLeft - (initialRect.left + 40)) < 20,
                    "Published BoundingRectangle after show did not reflect the hidden move");
            }
        } catch (...) { error = std::current_exception(); }
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    });
    app.run();
    inspector.join();
    if (error) { std::rethrow_exception(error); }

    // HostedWindow native controls and child ElementWindow panes must appear at their exact
    // logical position in the UI Automation tree via IRawElementProviderHwndOverride.
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto firstBtn = std::make_shared<Row>(app, L"First", UIA_ButtonControlTypeId, L"first");
        auto group = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        group->set_accessibility({.name = L"HostGroup", .automationId = L"host-group", .controlType = UIA_GroupControlTypeId});
        auto groupBefore = std::make_shared<Row>(app, L"GroupBefore", UIA_ButtonControlTypeId, L"group-before");
        auto groupAfter = std::make_shared<Row>(app, L"GroupAfter", UIA_ButtonControlTypeId, L"group-after");
        auto lastBtn = std::make_shared<Row>(app, L"Last", UIA_ButtonControlTypeId, L"last");
        root->add(firstBtn);
        root->add(group);
        root->add(lastBtn);

        ElementWindow hostWin(app, L"Hosted UIA", 320, 280, root);
        NativeControl nativeEdit(hostWin, L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, L"NativeField");
        auto hostedEdit = std::make_shared<HostedWindow>(nativeEdit.hwnd());
        hostedEdit->set_preferred_size({160, 28});
        hostedEdit->set_accessibility({.name = L"HostEditLabel", .automationId = L"host-edit-id", .helpText = L"HostEditHelp"});

        auto paneRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto paneInner = std::make_shared<Row>(app, L"PaneInner", UIA_ButtonControlTypeId, L"pane-inner");
        paneRoot->add(paneInner);
        ElementWindow childPane(app, L"ChildPane", 160, 40, paneRoot, hostWin.hwnd());
        auto hostedPane = std::make_shared<HostedWindow>(childPane.hwnd());
        hostedPane->set_preferred_size({160, 40});

        group->add(groupBefore);
        group->add(hostedEdit);
        group->add(hostedPane);
        group->add(groupAfter);
        const auto flush_host = [&] {
            MSG msg{};
            while (PeekMessageW(&msg, hostWin.hwnd(), 0xC000, 0xFFFF, PM_REMOVE)) {
                DispatchMessageW(&msg);
            }
            UpdateWindow(hostWin.hwnd());
        };
        hostWin.show(SW_SHOWNOACTIVATE);
        flush_host();

        // Direct provider check: GetOverrideProviderForHwnd returns override for hosted HWNDs
        // and null for unhosted or collapsed/hidden ones.
        SendMessageW(hostWin.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
        const auto rootOverride = wil::com_ptr<IRawElementProviderSimple>{hostWin.automation_provider()}
            .query<IRawElementProviderHwndOverride>();
        wil::com_ptr<IRawElementProviderSimple> editOverride;
        THROW_IF_FAILED(rootOverride->GetOverrideProviderForHwnd(nativeEdit.hwnd(), editOverride.put()));
        require(!!editOverride, "GetOverrideProviderForHwnd returned null for visible HostedWindow");

        const auto hostHwnd = hostWin.hwnd();
        const auto editHwnd = nativeEdit.hwnd();
        wil::unique_event collapsedDone, restoredDone;
        collapsedDone.create();
        restoredDone.create();
        std::exception_ptr hostedErr;
        std::jthread walkerThread([&] {
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
                wil::com_ptr<IUIAutomation> uia;
                THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                                 IID_PPV_ARGS(uia.put())));
                wil::com_ptr<IUIAutomationTreeWalker> walker;
                THROW_IF_FAILED(uia->get_ControlViewWalker(walker.put()));
                Node pane;
                THROW_IF_FAILED(uia->ElementFromHandle(hostHwnd, pane.put()));

                const auto child_info = [&](IUIAutomationElement* parent) {
                    std::vector<std::pair<CONTROLTYPEID, std::wstring>> items;
                    Node cur;
                    THROW_IF_FAILED(walker->GetFirstChildElement(parent, cur.put()));
                    while (cur) {
                        CONTROLTYPEID type{};
                        wil::unique_bstr name;
                        THROW_IF_FAILED(cur->get_CurrentControlType(&type));
                        THROW_IF_FAILED(cur->get_CurrentName(name.put()));
                        items.emplace_back(type, name ? name.get() : L"");
                        Node next;
                        THROW_IF_FAILED(walker->GetNextSiblingElement(cur.get(), next.put()));
                        cur = std::move(next);
                    }
                    return items;
                };
                const auto child_names = [&](IUIAutomationElement* parent) {
                    std::vector<std::wstring> names;
                    for (const auto& [type, name] : child_info(parent)) {
                        if (type != UIA_TitleBarControlTypeId) { names.push_back(name); }
                    }
                    return names;
                };
                const auto topItems = child_info(pane.get());
                std::vector<std::pair<CONTROLTYPEID, std::wstring>> topContent;
                for (const auto& item : topItems) {
                    if (item.first != UIA_TitleBarControlTypeId) { topContent.push_back(item); }
                }
                const std::vector<std::pair<CONTROLTYPEID, std::wstring>> expectedTop{
                    {UIA_ButtonControlTypeId, L"First"},
                    {UIA_GroupControlTypeId, L"HostGroup"},
                    {UIA_ButtonControlTypeId, L"Last"},
                };
                if (topContent != expectedTop) {
                    std::string msg = "HostedWindow child HWNDs were hoisted out of retained tree order at root:";
                    for (const auto& [type, name] : topContent) {
                        msg += " (" + std::to_string(type) + ")";
                    }
                    require(false, msg.c_str());
                }

                auto hostGroup = find(uia.get(), pane.get(), UIA_AutomationIdPropertyId, L"host-group");
                Node c1, c2, c3, c4, c5;
                THROW_IF_FAILED(walker->GetFirstChildElement(hostGroup.get(), c1.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(c1.get(), c2.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(c2.get(), c3.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(c3.get(), c4.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(c4.get(), c5.put()));
                require(c1 && c2 && c3 && c4 && !c5, "HostGroup child count mismatch");

                wil::unique_bstr n1, n2, id2, help2, n4;
                CONTROLTYPEID t2{};
                THROW_IF_FAILED(c1->get_CurrentName(n1.put()));
                THROW_IF_FAILED(c2->get_CurrentName(n2.put()));
                THROW_IF_FAILED(c2->get_CurrentAutomationId(id2.put()));
                THROW_IF_FAILED(c2->get_CurrentHelpText(help2.put()));
                THROW_IF_FAILED(c2->get_CurrentControlType(&t2));
                THROW_IF_FAILED(c4->get_CurrentName(n4.put()));
                auto valPat = pattern<IUIAutomationValuePattern>(c2.get(), UIA_ValuePatternId);
                wil::unique_bstr editVal;
                THROW_IF_FAILED(valPat->get_CurrentValue(editVal.put()));
                require(n1 && std::wstring_view{n1.get()} == L"GroupBefore" &&
                        n2 && std::wstring_view{n2.get()} == L"HostEditLabel" &&
                        id2 && std::wstring_view{id2.get()} == L"host-edit-id" &&
                        help2 && std::wstring_view{help2.get()} == L"HostEditHelp" &&
                        t2 == UIA_EditControlTypeId && editVal && std::wstring_view{editVal.get()} == L"NativeField" &&
                        n4 && std::wstring_view{n4.get()} == L"GroupAfter",
                    "Hosted native EDIT was out of order or lost native/element UIA properties");

                // Hosted child ElementWindow pane keeps its own retained child subtree.
                const auto paneChildren = child_names(c3.get());
                require(paneChildren == std::vector<std::wstring>{L"PaneInner"},
                    "Hosted child ElementWindow pane lost its UIA children");

                // Backward walk and GetParentElement from native EDIT match logical HostGroup.
                Node backFrom4, parentOfEdit;
                THROW_IF_FAILED(walker->GetLastChildElement(hostGroup.get(), backFrom4.put()));
                same(uia.get(), backFrom4.get(), c4.get(), "LastChild of HostGroup mismatch");
                THROW_IF_FAILED(walker->GetParentElement(c2.get(), parentOfEdit.put()));
                same(uia.get(), parentOfEdit.get(), hostGroup.get(), "Hosted native EDIT parent mismatch");

                // ElementFromHandle on the native EDIT also resolves inside HostGroup.
                Node fromHwnd, fromHwndParent;
                THROW_IF_FAILED(uia->ElementFromHandle(editHwnd, fromHwnd.put()));
                THROW_IF_FAILED(walker->GetParentElement(fromHwnd.get(), fromHwndParent.put()));
                same(uia.get(), fromHwndParent.get(), hostGroup.get(), "ElementFromHandle(editHwnd) escaped HostGroup");

                // Collapsing the HostedWindow hides it and removes it from HostGroup's UIA children.
                require(app.post([&] {
                    hostedEdit->set_collapsed(true);
                    flush_host();
                    collapsedDone.SetEvent();
                }), "Post HostedWindow collapse");
                require(WaitForSingleObject(collapsedDone.get(), 5000) == WAIT_OBJECT_0, "Collapse timed out");
                Node k1, k2, k3, k4;
                THROW_IF_FAILED(walker->GetFirstChildElement(hostGroup.get(), k1.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(k1.get(), k2.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(k2.get(), k3.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(k3.get(), k4.put()));
                require(k1 && k2 && k3 && !k4, "Collapsed HostedWindow stayed in UIA children");
                same(uia.get(), k2.get(), c3.get(), "Skipping collapsed HostedWindow did not reach hosted pane");

                require(app.post([&] {
                    hostedEdit->set_collapsed(false);
                    flush_host();
                    editOverride.reset();
                    THROW_IF_FAILED(rootOverride->GetOverrideProviderForHwnd(nativeEdit.hwnd(), editOverride.put()));
                    require(!!editOverride, "GetOverrideProviderForHwnd returned null after restore");
                    restoredDone.SetEvent();
                }), "Post HostedWindow restore");
                require(WaitForSingleObject(restoredDone.get(), 5000) == WAIT_OBJECT_0, "Restore timed out");
                Node r1, r2;
                THROW_IF_FAILED(walker->GetFirstChildElement(hostGroup.get(), r1.put()));
                THROW_IF_FAILED(walker->GetNextSiblingElement(r1.get(), r2.put()));
                CONTROLTYPEID rt2{};
                THROW_IF_FAILED(r2->get_CurrentControlType(&rt2));
                require(rt2 == UIA_EditControlTypeId, "Restored HostedWindow did not return to its UIA slot");
            } catch (...) { hostedErr = std::current_exception(); }
            PostMessageW(hostHwnd, WM_CLOSE, 0, 0);
        });
        app.run();
        walkerThread.join();
        if (hostedErr) { std::rethrow_exception(hostedErr); }
        // Disconnected override provider must fail cleanly after window closure.
        wil::unique_variant v;
        require(editOverride->GetPropertyValue(UIA_NamePropertyId, v.addressof()) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE),
            "HostedWindow override provider survived host window teardown");

        // Reentrant removal of a sole-owned HostedWindow during disconnect()'s lastFocus release
        // must not leave a retained hosted override provider dereferencing a freed element.
        {
            struct ReentrantFocusPeer final : IRawElementProviderSimple {
                std::atomic<ULONG> refs{1};
                std::atomic<bool> armed{};
                DWORD uiThread{};
                std::function<void()> onRelease;
                ReentrantFocusPeer(DWORD thread, std::function<void()> fn) : uiThread(thread), onRelease(std::move(fn)) {}
                HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) noexcept override {
                    if (!out) { return E_POINTER; }
                    if (riid == IID_IUnknown || riid == __uuidof(IRawElementProviderSimple)) {
                        *out = static_cast<IRawElementProviderSimple*>(this);
                        AddRef();
                        return S_OK;
                    }
                    *out = nullptr;
                    return E_NOINTERFACE;
                }
                ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
                ULONG STDMETHODCALLTYPE Release() noexcept override {
                    if (GetCurrentThreadId() == uiThread && armed.exchange(false)) {
                        if (onRelease) { onRelease(); }
                    }
                    const auto left = --refs;
                    if (!left) { delete this; }
                    return left;
                }
                HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) noexcept override {
                    if (!out) { return E_POINTER; }
                    *out = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
                    return S_OK;
                }
                HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown** out) noexcept override {
                    if (!out) { return E_POINTER; }
                    *out = nullptr;
                    return S_OK;
                }
                HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID, VARIANT* out) noexcept override {
                    if (!out) { return E_POINTER; }
                    VariantInit(out);
                    return S_OK;
                }
                HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept override {
                    if (!out) { return E_POINTER; }
                    *out = nullptr;
                    return S_OK;
                }
            };
            auto tdRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            auto tdFocus = std::make_shared<Row>(app, L"FocusHost", UIA_ListControlTypeId, L"focus-host");
            tdFocus->set_focusable(true);
            bool detachProbed{};
            IRawElementProviderSimple* providerDuringDetach{};
            struct DetachProbe final : Element {
                std::function<void()> onDetach;
                void on_detaching() noexcept override {
                    if (onDetach) { onDetach(); }
                }
            };
            auto tdDetachProbe = std::make_shared<DetachProbe>();
            auto tdWin = std::make_unique<ElementWindow>(app, L"Hosted Teardown Reentry", 240, 160, tdRoot);
            auto* tdWinRaw = tdWin.get();
            tdDetachProbe->onDetach = [&] {
                detachProbed = true;
                SendMessageW(tdWinRaw->hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
                providerDuringDetach = tdWinRaw->automation_provider();
            };
            const auto tdEditHwnd = CreateWindowExW(0, L"EDIT", L"Transient", WS_CHILD | WS_TABSTOP,
                0, 0, 120, 28, tdWinRaw->hwnd(), nullptr, GetModuleHandleW(nullptr), nullptr);
            THROW_LAST_ERROR_IF_NULL(tdEditHwnd);
            auto tdHosted = std::make_shared<HostedWindow>(tdEditHwnd);
            tdHosted->set_preferred_size({120, 28});
            tdHosted->set_accessibility({.name = L"TransientHosted"});
            auto* tdHostedRaw = tdHosted.get();
            tdRoot->add(tdFocus);
            tdRoot->add(tdHosted);
            tdRoot->add(tdDetachProbe);
            tdHosted.reset(); // Tree now holds the sole owning reference.

            wil::com_ptr<IRawElementProviderSimple> retainedOverride;
            wil::com_ptr<IRawElementProviderSimple> rootDuringTeardown;
            wil::com_ptr<ReentrantFocusPeer> focusPeer;
            IRawElementProviderSimple* originalRoot{};
            bool peerCreated{}, reentered{};
            HRESULT queryHr = S_OK;
            auto focusDesc = *tdFocus->accessibility();
            ElementAccessibility::Selection sel{};
            sel.current = [&]() -> wil::com_ptr<IRawElementProviderSimple> {
                peerCreated = true;
                wil::com_ptr<ReentrantFocusPeer> peer;
                peer.attach(new ReentrantFocusPeer(GetCurrentThreadId(), [&] {
                    reentered = true;
                    // Destroy the sole-owned HostedWindow while disconnect() is releasing lastFocus
                    // (while both HWNDs are still open), then query the retained hosted override provider
                    // and send a reentrant WM_GETOBJECT to verify no fresh root attaches during teardown.
                    if (tdHostedRaw->parent() == tdRoot.get()) { tdRoot->remove(*tdHostedRaw); }
                    wil::unique_variant out;
                    queryHr = retainedOverride->GetPropertyValue(UIA_NamePropertyId, out.addressof());
                    SendMessageW(tdWinRaw->hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
                    rootDuringTeardown = tdWinRaw->automation_provider();
                }));
                focusPeer = peer;
                return peer;
            };
            focusDesc.selection = std::move(sel);
            tdFocus->set_accessibility(std::move(focusDesc));

            tdWin->show(SW_SHOWNORMAL);
            tdWin->elements().focus(nullptr);
            MSG msg{};
            while (PeekMessageW(&msg, tdWin->hwnd(), 0xC000, 0xFFFF, PM_REMOVE)) { DispatchMessageW(&msg); }
            UpdateWindow(tdWin->hwnd());
            SendMessageW(tdWin->hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
            originalRoot = tdWin->automation_provider();
            const auto tdRootOverride = wil::com_ptr<IRawElementProviderSimple>{originalRoot}
                .query<IRawElementProviderHwndOverride>();
            THROW_IF_FAILED(tdRootOverride->GetOverrideProviderForHwnd(tdEditHwnd, retainedOverride.put()));
            require(!!retainedOverride, "GetOverrideProviderForHwnd returned null in teardown reentry test");

            // Connect a UIA listener so UiaClientsAreListening() is true and lastFocus is populated,
            // then destroy tdWin via ~ElementWindow() so disconnect() releases lastFocus while HWNDs are open.
            wil::unique_event focusedDone;
            focusedDone.create();
            std::exception_ptr tdErr;
            const auto tdHwnd = tdWin->hwnd();

            std::jthread listener([&] {
                try {
                    winrt::init_apartment(winrt::apartment_type::multi_threaded);
                    const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
                    {
                        wil::com_ptr<IUIAutomation> uia;
                        THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                                         IID_PPV_ARGS(uia.put())));
                        struct FocusWatcher : winrt::implements<FocusWatcher, IUIAutomationFocusChangedEventHandler> {
                            HRESULT STDMETHODCALLTYPE HandleFocusChangedEvent(IUIAutomationElement*) noexcept override {
                                return S_OK;
                            }
                        };
                        auto rec = winrt::make_self<FocusWatcher>();
                        THROW_IF_FAILED(uia->AddFocusChangedEventHandler(nullptr, rec.get()));
                        Node tdNode;
                        THROW_IF_FAILED(uia->ElementFromHandle(tdHwnd, tdNode.put()));
                        require(app.post([&] {
                            require(tdWin->focus_element(*tdFocus), "Focus tdFocus");
                            focusedDone.SetEvent();
                        }), "Post focus tdFocus");
                        require(WaitForSingleObject(focusedDone.get(), 5000) == WAIT_OBJECT_0,
                            "Focus tdFocus timed out");
                        THROW_IF_FAILED(uia->RemoveFocusChangedEventHandler(rec.get()));
                    }
                    require(app.post([&] {
                        if (focusPeer) { focusPeer->armed.store(true); }
                        tdWin.reset();
                        if (focusPeer) {
                            focusPeer->armed.store(false);
                            focusPeer->onRelease = {};
                            UiaDisconnectProvider(focusPeer.get());
                        }
                        focusPeer.reset();
                        PostQuitMessage(0);
                    }), "Post tdWin destroy");
                } catch (...) {
                    tdErr = std::current_exception();
                    (void)app.post([&] {
                        tdWin.reset();
                        if (focusPeer) {
                            focusPeer->armed.store(false);
                            focusPeer->onRelease = {};
                            UiaDisconnectProvider(focusPeer.get());
                        }
                        focusPeer.reset();
                        PostQuitMessage(0);
                    });
                }
            });
            app.run();
            listener.join();
            if (tdErr) { std::rethrow_exception(tdErr); }
            require(peerCreated && reentered && queryHr == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE),
                "Hosted override provider remained active during reentrant disconnect()");
            require(rootDuringTeardown.get() == originalRoot,
                "Reentrant WM_GETOBJECT during disconnect() attached a replacement automation root");
            require(detachProbed && providerDuringDetach == nullptr,
                "WM_GETOBJECT after disconnect() during on_detaching() reattached an automation root");
            if (rootDuringTeardown) {
                wil::unique_variant vRoot;
                require(rootDuringTeardown->GetPropertyValue(UIA_NamePropertyId, vRoot.addressof()) ==
                            static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE),
                    "Automation root seen during disconnect() stayed active after ~ElementWindow()");
                wil::com_ptr<IRawElementProviderFragment> fragChild;
                require(rootDuringTeardown.query<IRawElementProviderFragment>()->Navigate(
                            NavigateDirection_FirstChild, fragChild.put()) ==
                            static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE),
                    "Automation root Navigate succeeded after ~ElementWindow()");
            }
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"inspect", inspect}, {"fragments", fragments}, {"selection", selection_model}, {"fixture", fixture}, {"relations", relations}});
}
