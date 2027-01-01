#pragma once

#include <composia/Element.hpp>
#include <composia/Native.hpp>
#include <UIAutomation.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace composia {
// The element's UI Automation peer, or null while detached.
wil::com_ptr<IRawElementProviderSimple> automation_peer(Element&);

// Describe a retained control on the UI thread. Control types and property values use the
// Windows UI Automation conventions. Layout-only elements need no description.
struct ElementAccessibility {
    struct Value {
        std::wstring text{};
        std::function<void(std::wstring)> set{}; // Absent for read-only controls.
    };
    struct RangeValue {
        double value{}, minimum{}, maximum{100}, smallChange{1}, largeChange{10};
        std::function<void(double)> set{};
    };
    struct Selection {
        enum class Item { first, last, current };
        bool multiple{}, required{};
        std::function<void()> changed{}; // After a successful select_item operation.
        // A virtualized container can supply peers for selected items outside its element tree.
        std::function<std::vector<wil::com_ptr<IRawElementProviderSimple>>()> providers{};
        // While the container owns the keyboard, expose its current item as the UIA focus.
        std::function<wil::com_ptr<IRawElementProviderSimple>()> current{};
        // Optional Selection2 queries for virtualized containers without building every selected peer.
        std::function<int()> count{};
        std::function<wil::com_ptr<IRawElementProviderSimple>(Item)> item{};
    };

    std::wstring name{}, automationId{}, helpText{}, localizedControlType{}, itemStatus{};
    long controlType{UIA_CustomControlTypeId};
    std::weak_ptr<Element> labeledBy{};
    std::vector<std::weak_ptr<Element>> describedBy{}, controllerFor{};
    std::function<void()> invoke{};
    std::variant<std::monostate, Value, RangeValue> value{};
    std::optional<Selection> selection{}; // Owns items under it, through layout-only wrappers and groups.
    std::optional<bool> selected{};       // Present on a selection item.
    // Optional Text pattern for a custom document with its own text layout. TextBox supplies this natively.
    std::function<wil::com_ptr<ITextProvider>()> textProvider{};
    struct Switch {
        bool on{};
        std::function<void(bool)> set{};
    };
    std::optional<Switch> toggle{}, expansion{};
    // An item's depth in a tree or an outline, from 1 for the top level; 0 for none.
    int level{};
    // The keys that run the command without the UI showing, such as L"Ctrl+R" on a menu item.
    std::wstring acceleratorKey{};
    // An item's place among its peers, from 1, and how many peers there are, itself included.
    // Zero leaves these unspecified. Use Element::position_in_set() to include computed positions.
    int positionInSet{}, sizeOfSet{};
    // A model-backed selection item can apply actions to its container's full selection.
    std::function<bool(SelectionAction)> select{};
    // A virtual item and its realized element share a fragment runtime ID.
    std::function<HRESULT(SAFEARRAY**)> runtimeId{};
    // Optional ItemContainer pattern for virtualized containers to locate items without realizing them.
    std::function<HRESULT(IRawElementProviderSimple* startAfter, PROPERTYID propertyId, const VARIANT& value,
                          IRawElementProviderSimple** found)> findItem{};
};
}
