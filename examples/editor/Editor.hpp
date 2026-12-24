#pragma once

#include "Document.hpp"
#include <composia/ElementWindow.hpp>
#include <composia/TextBox.hpp>
#include <composia/Timer.hpp>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {
namespace detail {
struct Palette;
class ChromePanel;
class ActionButton;
class StatusText;
}

class Editor final : public composia::ElementWindow {
public:
    struct CaretLocation {
        long line{1};
        long column{1};
        long selected{};
    };

    explicit Editor(composia::Application&);
    ~Editor() override;
    void open(const std::filesystem::path&, std::optional<Encoding> encoding = {});

    [[nodiscard]] composia::TextBox& document() noexcept { return *field_; }
    [[nodiscard]] composia::TextBox& find_input() noexcept { return *findInput_; }
    [[nodiscard]] composia::TextBox& replace_input() noexcept { return *replaceInput_; }
    [[nodiscard]] bool find_visible() const noexcept { return findVisible_; }
    [[nodiscard]] bool replace_visible() const noexcept { return replaceVisible_; }
    [[nodiscard]] bool match_case() const noexcept { return matchCase_; }
    [[nodiscard]] bool whole_word() const noexcept { return wholeWord_; }
    [[nodiscard]] int zoom_percent() const noexcept { return zoomPercent_; }
    [[nodiscard]] CaretLocation caret_location() const noexcept { return caret_; }
    [[nodiscard]] std::size_t line_count() const noexcept { return lineCount_; }
    [[nodiscard]] std::size_t character_count() const noexcept { return charCount_; }
    [[nodiscard]] std::optional<std::size_t> word_count() const noexcept { return wordCount_; }
    [[nodiscard]] const std::vector<std::filesystem::path>& recent_files() const noexcept { return recentFiles_; }

    void set_zoom(int percent);
    void show_find(bool withReplace);
    void hide_find();
    void set_match_case(bool enabled);
    void set_whole_word(bool enabled);
    bool find_next(bool forward = true);
    bool replace_current();
    std::size_t replace_all();
    void refresh_word_count();

private:
    Editor(composia::Application&, std::shared_ptr<composia::Element> root);
    void on_appearance_changed() override;
    void on_resize() override;
    void on_paint() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;
    bool on_key_shortcut(const composia::KeyEvent&);
    bool save(bool choosePath);
    bool may_discard();
    void replace(const std::filesystem::path&, Document);
    void update_title();
    void apply_appearance();
    void update_editor_style();
    void update_menu_state(HMENU);
    void record_recent_file(const std::filesystem::path&);
    void rebuild_recent_menu();
    void refresh_caret_and_actions();
    void update_stats_status();
    void update_meta_status();
    void set_find_status(std::wstring text);
    void sync_find_toggles();
    void run_command(unsigned id);
    void command(unsigned id);
    [[nodiscard]] composia::TextBox& active_text_box() noexcept;

    std::shared_ptr<detail::Palette> palette_;
    std::shared_ptr<composia::Element> root_;
    std::shared_ptr<detail::ChromePanel> toolbar_;
    std::shared_ptr<detail::ChromePanel> findBar_;
    std::shared_ptr<composia::Element> findRow_;
    std::shared_ptr<composia::Element> replaceRow_;
    std::shared_ptr<detail::ChromePanel> statusBar_;
    std::shared_ptr<composia::TextBox> field_;
    std::shared_ptr<composia::TextBox> findInput_;
    std::shared_ptr<composia::TextBox> replaceInput_;
    std::shared_ptr<detail::ActionButton> undoButton_;
    std::shared_ptr<detail::ActionButton> redoButton_;
    std::shared_ptr<detail::ActionButton> findButton_;
    std::shared_ptr<detail::ActionButton> replaceButton_;
    std::shared_ptr<detail::ActionButton> zoomOutButton_;
    std::shared_ptr<detail::ActionButton> zoomResetButton_;
    std::shared_ptr<detail::ActionButton> zoomInButton_;
    std::shared_ptr<detail::ActionButton> matchCaseButton_;
    std::shared_ptr<detail::ActionButton> wholeWordButton_;
    std::shared_ptr<detail::StatusText> findStatus_;
    std::shared_ptr<detail::StatusText> caretLabel_;
    std::shared_ptr<detail::StatusText> statsLabel_;
    std::shared_ptr<detail::StatusText> metaLabel_;

    HMENU recentMenu_{};
    std::filesystem::path path_;
    std::vector<std::filesystem::path> recentFiles_;
    Encoding encoding_{Encoding::utf8};
    LineEnding ending_{LineEnding::crlf};
    bool dirty_{};
    bool arranged_{};
    bool findVisible_{};
    bool replaceVisible_{};
    bool matchCase_{};
    bool wholeWord_{};
    int zoomPercent_{100};
    CaretLocation caret_{};
    std::size_t lineCount_{1};
    std::size_t charCount_{};
    std::optional<std::size_t> wordCount_{0};

    composia::Timer statsTimer_;
    composia::Connection change_;
    composia::Connection findChange_;
    composia::Connection replaceChange_;
    composia::Connection keyPreview_;
    composia::Connection destroy_;
};
}
