#pragma once

#include "Dialogs.hpp"
#include "Session.hpp"
#include "Settings.hpp"
#include "Spelling.hpp"
#include "Store.hpp"
#include <composia/Application.hpp>
#include <composia/Lifetime.hpp>
#include <composia/Timer.hpp>
#include <memory>
#include <span>
#include <vector>

namespace editor {
class Editor;
struct Page;

// What outlives a single window: the settings, the recent files and the windows themselves.
class Workspace {
public:
    // Keeps settings and the session in the folder. Without one, nothing outlives the program.
    explicit Workspace(composia::Application&, Dialogs = Dialogs::system(), std::filesystem::path folder = {});
    ~Workspace();
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;

    [[nodiscard]] composia::Application& application() const noexcept { return app_; }
    [[nodiscard]] std::span<const std::unique_ptr<Editor>> windows() const noexcept { return windows_; }
    // A window with one empty tab, or without tabs for a caller that brings its own.
    Editor& add_window(bool empty = false);
    // Shows the file in the window that already has it open, or opens it in this one.
    void open(Editor&, const std::filesystem::path&, std::optional<Encoding> = {});
    // A tab dropped outside its strip joins the window under it or gets one of its own.
    void drop(Editor& from, Page&, POINT screen);
    // Asks about unsaved work in every window first, unless the session keeps it. Nothing
    // closes after a Cancel.
    void exit();
    // Opens the windows and tabs of the last run. False when there is nothing to open.
    bool restore();
    // Files from the command line, Explorer or a second start of the program.
    void open_files(const std::vector<std::filesystem::path>&);
    void receive(std::wstring list);   // The same, once the sender has its answer.
    // A document, a tab or a window changed. The session follows after a pause.
    void touch();
    void save_session();
    // Whether this window may go. The last one leaves its unsaved work to the session.
    [[nodiscard]] bool may_close(Editor&);
    // Applies the settings to every window after a change, and keeps them.
    void apply();

    // Shared by the windows. The first use starts its thread.
    [[nodiscard]] Spelling& spelling();

    // Copies the document to a thread that prints it.
    void print(Editor&);

    void remember(const std::filesystem::path&);
    void forget_recent();
    [[nodiscard]] const std::vector<std::filesystem::path>& recent() const noexcept { return recent_; }

    Settings settings;
    Dialogs dialogs;
    bool shared{};                    // A second start of the program hands its files to this one.
    struct ClosedTab {
        std::filesystem::path path;
        Document document;
        bool modified{};
    };
    std::vector<ClosedTab> closed;    // The last few, for Reopen closed tab.

private:
    friend class Editor;
    void window_destroyed(Editor&);
    void save_settings();
    [[nodiscard]] bool keeps_session() const noexcept { return store_ && settings.restoreSession; }
    [[nodiscard]] unsigned next_id() noexcept { return ++lastId_; }
    composia::Application& app_;
    std::vector<std::unique_ptr<Editor>> windows_;
    std::vector<std::filesystem::path> recent_;
    std::unique_ptr<Store> store_;
    std::unique_ptr<Spelling> spelling_;
    Session session_;                 // As last written.
    std::vector<unsigned> stored_;    // The tabs whose unsaved text has a file.
    unsigned lastId_{};
    bool finished_{};                 // The session is final. Closing windows no longer change it.
    composia::Timer sessionPause_;
    composia::Lifetime lifetime_;
    std::vector<std::jthread> printing_;   // Joined first, so the printer gets what it was promised.
};

[[nodiscard]] bool same_file(const std::filesystem::path&, const std::filesystem::path&) noexcept;
}
