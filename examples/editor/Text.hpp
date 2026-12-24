#pragma once

#include <composia/TextBox.hpp>
#include <tom.h>
#include <string>

namespace editor {
// Parts of a document without copying the rest of it.
[[nodiscard]] std::size_t length_of(composia::TextBox&);
// The reading order of the whole document. It is a way to show the text, not an edit.
[[nodiscard]] bool right_to_left(composia::TextBox&);
void set_right_to_left(composia::TextBox&, bool);
[[nodiscard]] std::wstring text_range(composia::TextBox&, long from, long to);
// Rich Edit's object for a position, which knows its paragraph.
[[nodiscard]] wil::com_ptr<ITextRange> text_object(composia::TextBox&, long at);
}
