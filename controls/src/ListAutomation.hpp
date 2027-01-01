#pragma once
#include <composia/List.hpp>
#include <composia/ElementAccessibility.hpp>

namespace composia::controls {

struct List::Automation {
    static wil::com_ptr<IRawElementProviderSimple> item_provider(List&, std::size_t,
                                                                 const wil::com_ptr<IRawElementProviderSimple>& parent);
    static std::vector<wil::com_ptr<IRawElementProviderSimple>> selection_providers(List&);
    static wil::com_ptr<IRawElementProviderSimple> selection_item(List&, ElementAccessibility::Selection::Item);
    static HRESULT find_item(List&, IRawElementProviderSimple* startAfter, PROPERTYID propertyId,
                             const VARIANT& value, IRawElementProviderSimple** out);
    static HRESULT item_runtime_id(const List&, std::size_t, SAFEARRAY**);
};

} // namespace composia::controls
