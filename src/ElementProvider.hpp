#pragma once
#include <composia/ElementWindow.hpp>
#include <composia/ElementAccessibility.hpp>

template<> inline bool winrt::is_guid_of<ISelectionProvider2>(guid const& id) noexcept {
    return is_guid_of<ISelectionProvider2, ISelectionProvider>(id);
}

namespace composia {
struct ElementProvider : winrt::implements<ElementProvider, IRawElementProviderSimple, IRawElementProviderFragment,
                                           IInvokeProvider, IValueProvider, IRangeValueProvider, ISelectionProvider2,
                                           ISelectionItemProvider, IScrollProvider, IToggleProvider,
                                           IExpandCollapseProvider, IItemContainerProvider, winrt::non_agile> {
    explicit ElementProvider(Element&, ElementWindow&);
    static auto retain(ElementWindow& owner, Element& control) { return owner.elements().reference(&control); }
    Element* element;
    ElementWindow& window; // Only accessed while element is connected.
    LONG id;
    const ElementAccessibility& info() const { return *element->accessibility(); }
    bool enabled() const { return element->enabled() && window.enabled(); }
    HRESULT actionable() const noexcept;
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions*) noexcept override;
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown**) noexcept override;
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID, VARIANT*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple**) noexcept override;
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection, IRawElementProviderFragment**) noexcept override;
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY**) noexcept override;
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect*) noexcept override;
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY**) noexcept override;
    HRESULT STDMETHODCALLTYPE SetFocus() noexcept override;
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot**) noexcept override;

    HRESULT STDMETHODCALLTYPE Invoke() noexcept override;
    HRESULT STDMETHODCALLTYPE Toggle() noexcept override;
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState*) noexcept override;
    HRESULT STDMETHODCALLTYPE Expand() noexcept override;
    HRESULT STDMETHODCALLTYPE Collapse() noexcept override;
    HRESULT STDMETHODCALLTYPE get_ExpandCollapseState(ExpandCollapseState*) noexcept override;
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR) noexcept override;
    HRESULT STDMETHODCALLTYPE get_Value(BSTR*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL*) noexcept override;
    HRESULT STDMETHODCALLTYPE SetValue(double) noexcept override;
    HRESULT STDMETHODCALLTYPE get_Value(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_Maximum(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_Minimum(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_LargeChange(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_SmallChange(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY**) noexcept override;
    HRESULT STDMETHODCALLTYPE get_CanSelectMultiple(BOOL*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_IsSelectionRequired(BOOL*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_FirstSelectedItem(IRawElementProviderSimple**) noexcept override;
    HRESULT STDMETHODCALLTYPE get_LastSelectedItem(IRawElementProviderSimple**) noexcept override;
    HRESULT STDMETHODCALLTYPE get_CurrentSelectedItem(IRawElementProviderSimple**) noexcept override;
    HRESULT STDMETHODCALLTYPE get_ItemCount(int*) noexcept override;
    HRESULT STDMETHODCALLTYPE FindItemByProperty(IRawElementProviderSimple*, PROPERTYID, VARIANT,
                                                 IRawElementProviderSimple**) noexcept override;
    HRESULT STDMETHODCALLTYPE Select() noexcept override;
    HRESULT STDMETHODCALLTYPE AddToSelection() noexcept override;
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() noexcept override;
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple**) noexcept override;
    HRESULT STDMETHODCALLTYPE Scroll(ScrollAmount horizontal, ScrollAmount vertical) noexcept override;
    HRESULT STDMETHODCALLTYPE SetScrollPercent(double horizontal, double vertical) noexcept override;
    HRESULT STDMETHODCALLTYPE get_HorizontallyScrollable(BOOL*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_VerticallyScrollable(BOOL*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_HorizontalScrollPercent(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_VerticalScrollPercent(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_HorizontalViewSize(double*) noexcept override;
    HRESULT STDMETHODCALLTYPE get_VerticalViewSize(double*) noexcept override;

    struct Metrics {
        UiaRect rect{};
        double percent[2]{-1, -1}, view[2]{100, 100};
        bool enabled{}, focusable{}, offscreen{};
    };
    struct WindowMetrics {
        explicit WindowMetrics(const ElementWindow&);
        POINT origin{};
        float scale;
        bool visible, enabled;
    };
    Metrics scroll_metrics() const;
    Metrics metrics(const WindowMetrics&) const;
    Metrics metrics() const { return metrics(WindowMetrics{window}); }
    Metrics last;
    void refresh(const WindowMetrics&);
    void property(PROPERTYID, VARIANT previous = {}) noexcept;
    static void notify_property(IRawElementProviderSimple&, PROPERTYID, VARIANT previous = {}) noexcept;

private:
    HRESULT set_switch(const std::optional<ElementAccessibility::Switch>&, bool) noexcept;
    HRESULT range_property(double*, double ElementAccessibility::RangeValue::*) noexcept;
    HRESULT selection_action(SelectionAction) noexcept;
    HRESULT selection_item(ElementAccessibility::Selection::Item, IRawElementProviderSimple**) noexcept;
    HRESULT scroll_value(bool vertical, bool viewSize, double*) noexcept;
};
}
