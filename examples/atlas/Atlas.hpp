#pragma once

#include "Trip.hpp"
#include "Drawn.hpp"
#include "Gazetteer.hpp"
#include "Navigator.hpp"
#include "Offline.hpp"
#include "Tiles.hpp"
#include <composia/Controls.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/Lifetime.hpp>
#include <composia/Text.hpp>
#include <composia/TextBox.hpp>
#include <composia/Timer.hpp>
#include <composia/VirtualSurface.hpp>
#include <thread>

namespace atlas {
class Map final : public composia::Element {
public:
    explicit Map(composia::Application&);
    static constexpr double simpleZoom = 128;   // The built-in map has nothing more to show closer in.
    World world;
    View view;
    std::function<void()> changed;
    std::function<bool()> dismiss;
    std::function<void()> tripChanged;   // Its stops, not just the view.
    std::function<void(const composia::ContextMenuEvent&, Point)> menu;
    composia::composition::ContainerVisual layer;
    bool has_stops() const { return !trip_.empty(); }
    const Trip& trip() const { return trip_; }
    void set_trip(Trip);
    void show_trip(float covered);   // Zooms to all of it, right of a panel this wide.
    void show(Point low, Point high, float covered, float edge);
    // Changes the trip through the callback, then redraws it.
    void edit(const std::function<void(Trip&)>&);
    // The place shown at a point of the map, near enough to mean it.
    const Place* near_place(Point) const;
    void center(Point);
    void mark(std::optional<Point>);
    void render();
    void locate(const Place&);
    // By powers of two, around a point of the map or its center.
    void zoom(int levels, std::optional<Point> anchor = {});
    void fit();
    void refresh();
    void pop();
    void clear();
    void add_stop(Point);   // Takes the name of a place under it.
    bool wantsStart{};      // The next stop goes before the only one.
    // The way along the streets. A stop that moves loses the part next to it.
    void set_route(Route);
    const Route& route() const { return route_; }
    bool has_route() const { return route_.whole(trip_.stops().size()); }
    void look(Point);       // Close enough to see a turn.
    std::optional<std::size_t> stop_at(composia::layout::Point) const;
    // The last stop, once there is a start.
    bool is_end(std::size_t stop) const { return stop + 1 == trip_.stops().size() && (stop || wantsStart); }
    static constexpr float pinHeight = 20;       // From the end to the middle of the pin's head.
    std::wstring summary() const;
    bool streets{true};      // Tiles over the built-in map.
    bool pale{true};         // Their colors, for what is drawn on them.
    std::wstring closer;     // What to say where the built-in map ends.
    std::unique_ptr<Tiles> source;
    void arrived();
    void directions() const;

private:
    void tile(composia::ScopedSurfaceDraw&, const RECT&);
    void place_names(float scale);
    void update();
    bool on_pointer(const composia::PointerEvent&) override;
    bool on_key(const composia::KeyEvent&) override;
    bool on_context_menu(const composia::ContextMenuEvent&) override;
    void on_capture_lost() noexcept override { pressed_ = false; held_.reset(); }
    std::optional<composia::Cursor> cursor_at(composia::layout::Point) const override;
    void drag_stop(std::size_t, Point);
    void damage(std::size_t stop);
    void on_layout_updated() override;
    composia::Application& app_;
    std::optional<composia::VirtualSurface> tiles_;
    composia::composition::CompositionSurfaceBrush brush_;
    composia::composition::SpriteVisual cursor_;
    void drop_route(std::size_t leg);
    Trip trip_;
    Route route_;
    std::optional<Point> marker_;
    double length_{};
    std::optional<std::size_t> held_;    // The stop being dragged, and where it is from the pointer.
    Point grip_{};
    std::optional<float> covered_;       // For show_trip, until there is a layout.
    Point anchor_{};
    composia::layout::Point press_{};
    // Composition limits a surface to 2^24 pixels and places it with floats. Past this many tiles
    // across, the surface is a window on the world that moves when the view nears its edge.
    static constexpr int windowTiles = 4096;
    int level_{};
    Tile base_{};                        // The tile at the surface's corner.
    float rolled_{};                     // Wheel movement short of a whole level.
    bool pressed_{}, dragging_{}, dirty_{true}, repaint_{true};
    std::uint64_t generation_{};
    int labelLevel_{-1};
};

class Atlas final : public composia::ElementWindow {
public:
    // Bookmarks, the trip and the view are kept in the file, and downloaded areas beside it.
    // Without one the former last the session and there are no downloads.
    explicit Atlas(composia::Application&, bool online = true, std::filesystem::path file = {});
    // Tests bring their own.
    struct Servers {
        Offline::Get shapes;
        std::vector<Gazetteer::Pack> packs;
        Gazetteer::Get names;
        Navigator::Tools roads;
    };
    Atlas(composia::Application&, bool online, std::filesystem::path file, Servers);
    ~Atlas() override;
    // Asks for a file with the system dialog when the path is empty.
    void export_trip(std::filesystem::path = {});
    void import_trip(std::filesystem::path = {});
    // Remembers the choice. Without a connection the closest thing to it shows.
    void show_layer(Layer);
    [[nodiscard]] Layer layer() const noexcept { return layer_; }
    // The part of the drawn map in view, or stops a download that runs.
    void download();
    [[nodiscard]] const Offline::Progress& progress() const noexcept { return progress_; }
    // The street names of the country in view, or stops a download of them.
    void download_names();
private:
    enum class Panel { closed, places, saved, recent, cities, countries, trip, offline };
    void display(Panel panel);
    void filter(std::optional<std::size_t> keep = {});
    void look_up(const std::wstring& query);
    std::size_t adopt(std::size_t found);
    void go();
    static constexpr float railWidth = 68, sheetLeft = 80;
    float sheet_width() const;
    void arrange_results();
    std::shared_ptr<composia::Text> label(composia::Element& parent, float size, DWRITE_TEXT_ALIGNMENT = DWRITE_TEXT_ALIGNMENT_LEADING);
    void on_resize() override;
    void bookmark();
    void list_stops(std::optional<std::size_t> select);
    void move_stop(int by);
    void remove_stop();
    void map_menu(const composia::ContextMenuEvent&, Point);
    void choose_tools();
    [[nodiscard]] bool available(Layer) const;
    [[nodiscard]] Layer closest() const;
    void name_maps();
    void choose_layer();
    void list_areas(std::optional<std::size_t> select = {});
    void downloaded(const Offline::Progress&);
    void delete_area();
    void areas_changed();
    void note(std::wstring);
    void name_country();
    void download_names(const std::string& country);
    void named(Gazetteer::State, std::size_t bytes);
    void open_names();
    void offer_names();
    void answered();
    // Along the streets or straight. Asks for the way when the roads are here.
    void set_travel(Travel);
    void find_way();
    void get_roads();
    // Without a way, so the lines are straight.
    void go_straight(std::wstring text, std::wstring button = {});
    void say_way(std::wstring text, std::wstring button = {});
    void direct(Stop, bool start);
    [[nodiscard]] std::optional<std::size_t> chosen_stop() const;
    [[nodiscard]] std::size_t row_of(std::size_t stop) const;
    [[nodiscard]] Place& spot(std::size_t id) { return id < firstFound ? map_->world.places[id] : found_[id - firstFound]; }
    void keep();
    void restore();
    void message(const std::wstring&);
    void on_paint() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;
    std::shared_ptr<Map> map_;
    std::shared_ptr<composia::Element> rail_, bar_, sheet_, status_, scaleBar_, zoom_, homeCard_, offer_;
    std::shared_ptr<composia::controls::Button> cities_, countries_, add_, credit_, undo_, clear_;
    std::shared_ptr<composia::controls::Button> layers_, fetch_, names_, drop_, accept_, decline_;
    std::shared_ptr<composia::TextBox> search_;
    std::shared_ptr<composia::Text> title_, hint_, notice_, way_;   // Notices are for the offline panel, the way for the trip.
    std::shared_ptr<composia::Text> offerTitle_, offerText_;
    std::vector<std::shared_ptr<composia::Text>> labels_;           // All of them, for a change of colors.
    std::shared_ptr<composia::controls::List> results_;
    std::shared_ptr<composia::controls::Progress> sheetDone_, offerDone_;   // Of a download, in the sheet and on the first run's card.
    std::shared_ptr<composia::controls::RadioGroup> travel_;
    std::shared_ptr<composia::controls::Button> save_, to_, web_, guide_, up_, down_, remove_, export_, import_, shut_;
    std::unique_ptr<composia::controls::ContextMenu> menu_, layerMenu_;
    std::filesystem::path file_;
    composia::Timer pause_;
    Panel panel_{Panel::closed};
    Layer wanted_{Layer::streets}, layer_{Layer::simple};   // As chosen, and as shown.
    bool online_{};
    Offline::Get shapes_;
    std::shared_ptr<Offline> offline_;
    std::shared_ptr<Drawn> drawn_;
    std::vector<Offline::Area> areas_;
    Offline::Progress progress_{Offline::State::stopped, 0, 0, 0};
    Gazetteer gazetteer_;
    std::vector<std::string> kept_;        // Countries whose streets are here, listed after the areas.
    std::string inView_, coming_;          // The country at the center of the map, and the one that downloads.
    std::uint64_t arrived_{};              // Bytes of the latter.
    Navigator navigator_;
    struct Row { std::size_t stop{}; std::optional<std::size_t> turn; };   // The turns after a stop lead to the next.
    std::vector<Row> rows_;                // Of the trip.
    std::vector<Navigator::Here> regions_; // Whose roads are here, listed after the street names.
    std::optional<Navigator::Progress> making_;   // Roads, from the download until they are ready.
    std::uint64_t question_{};             // Counts them, so that only the last answer shows.
    bool guided_{};                        // The button below that has something to offer.
    bool offered_{};
    std::vector<std::string> plain_;     // The built-in places, folded for the search.
    static constexpr std::size_t firstFound = 1 << 30;
    std::vector<Place> found_;           // By the last search. Their ids start there.
    std::vector<std::size_t> recent_;
    std::optional<std::wstring> lastQuery_;
    std::vector<std::size_t> matches_;
    std::vector<composia::Connection> connections_;
    std::jthread writer_;
    composia::Lifetime lifetime_;
};
}
