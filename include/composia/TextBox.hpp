#pragma once

#include <composia/Element.hpp>
#include <composia/Native.hpp>
#include <composia/Signal.hpp>
#include <richedit.h>
#include <textserv.h>
#include <string>
#include <string_view>

namespace composia {

// A text editor painted into its ElementWindow's composition surface. Windows Rich Edit
// owns the document, shaping, IME composition, selection, wrapping, scrolling and edit history.
// Construct and use it on the Application thread. Positions count UTF-16 code units; Rich Edit
// uses one carriage return per paragraph in its document and selection coordinates. In rich text a
// picture counts as one unit, the marks of a table and a link's address as what text() has for them.
class TextBox final : public Element {
public:
    struct Options {
        std::wstring name;
        bool multiline{};
        bool readOnly{};
        std::wstring fontFamily{L"Segoe UI"};
        float fontSize{16}; // DIPs
        float padding{6};   // DIPs on each edge
        COLORREF foreground{GetSysColor(COLOR_WINDOWTEXT)};
        COLORREF background{GetSysColor(COLOR_WINDOW)};
        COLORREF selectionColor{GetSysColor(COLOR_HIGHLIGHT)};
        COLORREF selectedTextColor{GetSysColor(COLOR_HIGHLIGHTTEXT)};
        // A password field shows this character for each one typed, refuses copy and cut, and
        // tells UI Automation it is a password, whose value it then keeps to itself. 0: plain text.
        wchar_t passwordChar{};
        // The most UTF-16 code units the user can enter; 0 for no limit. set_text is not limited.
        long maxLength{};
        // Hint for an empty field, never inserted into the document. Also fallback UIA help text.
        std::wstring placeholder{};
        COLORREF placeholderColor{GetSysColor(COLOR_GRAYTEXT)};
        // Multiline text wraps at the element's width. Without it, lines keep their length and
        // the view follows the caret sideways.
        bool wordWrap{true};
        int fontWeight{FW_NORMAL}; // 1 to 1000, as DWRITE_FONT_WEIGHT.
        bool italic{};
        // Text keeps fonts, colors, paragraphs, lists, tables and pictures of its own, and the
        // clipboard brings them along. The font above is then only what a new document starts
        // with, and set_style leaves the text as it is. Format it through send() or the Text
        // Object Model of text_services(). Lists, tables and more than one paragraph need a
        // multiline box. Fixed at construction, and not for a password.
        bool richText{};
    };
    struct Selection {
        long start{}, end{};
    };
    // Draw arbitrary chrome and call draw_text and draw_caret at the element's local origin.
    using Painter = std::function<void(ScopedSurfaceDraw&, TextBox&)>;

    explicit TextBox(Options, std::wstring_view initialText = {}, Painter = {});
    ~TextBox() override;
    [[nodiscard]] std::wstring text() const; // Without the paragraph mark that ends every rich document.
    // Leave the keyboard with the input method while it is composing text.
    [[nodiscard]] bool composing() const;
    void set_text(std::wstring_view); // Replaces the document and resets undo history.
    // The document as RTF. Setting it replaces the document and resets the undo history, as
    // set_text does. Throws std::invalid_argument for what Rich Edit cannot read, such as a file
    // that breaks off, and leaves an empty document. An embedded object of another program comes in
    // as its picture and never runs. Both throw std::logic_error unless the box is a rich one.
    [[nodiscard]] std::string rtf() const;
    void set_rtf(std::string_view);
    [[nodiscard]] bool modified() const; // Rich Edit's modification flag, available during input dispatch.
    void mark_saved();
    [[nodiscard]] Selection selection() const;
    void select(long start, long end); // (0, -1) selects all.
    void replace_selection(std::wstring_view);
    bool undo();
    bool redo();
    void copy();
    void cut();
    void paste(); // With its format into rich text. send(EM_PASTESPECIAL, CF_UNICODETEXT) pastes only the words.
    void set_read_only(bool);
    // The most UTF-16 code units the user can enter from now on (Options::maxLength); 0 for none.
    void set_max_length(long);
    // Rewraps a multiline document (Options::wordWrap), keeping its selection and undo history.
    void set_word_wrap(bool);
    // Whether undo() or redo() has something to do now.
    [[nodiscard]] bool can_undo() const;
    [[nodiscard]] bool can_redo() const;
    // Changes the font, colors and padding. Font or padding changes reset the preferred size.
    // Color changes alone preserve it. Throws std::invalid_argument for an invalid font or padding.
    // Rich text keeps its fonts. Its automatic color follows the foreground.
    void set_style(const Options& style);
    // A message straight to Rich Edit's text services, for what this class does not cover, such
    // as EM_GETLINECOUNT or EM_SETLIMITTEXT. TextBox keeps the text mode, the event mask and the
    // read-only state itself: change those through it, or it loses track of them.
    LRESULT send(UINT message, WPARAM wparam = 0, LPARAM lparam = 0);
    // Rich Edit's text services, under the same terms as send().
    [[nodiscard]] ITextServices2* text_services() const noexcept;
    [[nodiscard]] const Options& options() const noexcept { return options_; }
    void set_painter(Painter);
    void draw_text(ScopedSurfaceDraw&); // Includes native selection and IME decorations.
    void draw_caret(ScopedSurfaceDraw&);
    [[nodiscard]] bool caret_visible() const noexcept;
    [[nodiscard]] bool pointer_pressed() const noexcept;
    [[nodiscard]] layout::Rect caret_bounds() const noexcept;
    // Visible selection rectangles in local DIPs, including wrapped and bidirectional runs.
    [[nodiscard]] std::vector<layout::Rect> selection_rectangles() const;
    Connection on_text_changed(std::function<void()> f) { return changed_.connect(std::move(f)); }
    // After the caret or the selection moves, from the keyboard, the pointer, UI Automation, an edit
    // or select(). Moves before the callback runs coalesce, as text changes do.
    Connection on_selection_changed(std::function<void()> f) { return selectionChanged_.connect(std::move(f)); }
    // Raised when the editor takes or loses the keyboard: once per change, after Rich Edit knows.
    Connection on_focus(std::function<void(bool)> f) { return focusChanged_.connect(std::move(f)); }

private:
    friend class ElementWindow;
    friend struct ElementAutomation;
    struct Host;
    std::optional<LRESULT> window_message(UINT, WPARAM, LPARAM);
    void paint(ScopedSurfaceDraw&) override;
    bool on_pointer(const PointerEvent&) override;
    void on_capture_lost() noexcept override;
    bool on_key(const KeyEvent&) override;
    bool accepts_ime() const noexcept override;
    void on_focus_changed(bool) override;
    void on_hover_changed(bool) override { if (painter_) { invalidate(); } }
    void on_detaching() noexcept override;
    Options options_;
    Painter painter_;
    Signal<> changed_, selectionChanged_;
    Signal<bool> focusChanged_;
    wil::com_ptr<Host> host_;
};

}
