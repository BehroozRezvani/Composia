#pragma once

#include <composia/TextBox.hpp>
#include <tom.h>
#include <string>

namespace editor {
// Parts of a document without copying the rest of it.
[[nodiscard]] std::size_t length_of(composia::TextBox&);
[[nodiscard]] std::wstring text_range(composia::TextBox&, long from, long to);
// Rich Edit's object for a position, which knows its paragraph.
[[nodiscard]] wil::com_ptr<ITextRange> text_object(composia::TextBox&, long at);
}
