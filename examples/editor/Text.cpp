#include "Text.hpp"
#include <algorithm>

namespace editor {
std::size_t length_of(composia::TextBox& box) {
    GETTEXTLENGTHEX query{GTL_DEFAULT, 1200};
    return static_cast<std::size_t>(std::max<LRESULT>(0, box.send(EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&query))));
}

std::wstring text_range(composia::TextBox& box, long from, long to) {
    if (to <= from) { return {}; }
    std::wstring text(static_cast<std::size_t>(to - from) + 1, L'\0');
    TEXTRANGEW range{{from, to}, text.data()};
    const auto count = box.send(EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range));
    text.resize(static_cast<std::size_t>(std::max<LRESULT>(0, count)));
    return text;
}

wil::com_ptr<ITextRange> text_object(composia::TextBox& box, long at) {
    wil::com_ptr<ITextDocument> document;
    THROW_IF_FAILED(box.text_services()->QueryInterface(__uuidof(ITextDocument), document.put_void()));
    wil::com_ptr<ITextRange> range;
    THROW_IF_FAILED(document->Range(at, at, range.put()));
    return range;
}
}
