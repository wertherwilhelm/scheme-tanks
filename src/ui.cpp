#include "ui.h"

#include "editor.h"

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace tanks {

namespace {

using Clock = std::chrono::steady_clock;

// ---- Palette -----------------------------------------------------------------------------

namespace color {
const char* const background = "#0e141e";
const char* const panel = "#192430";
const char* const panel_selected = "#253543";
const char* const button = "#253241";
const char* const button_active = "#23594e";
const char* const button_active_text = "#8af2ce";
const char* const arena_floor = "#121f29";
const char* const arena_border = "#344353";
const char* const arena_grid = "#1c2c36";
const char* const obstacle = "#2b3d4b";
const char* const obstacle_edge = "#4a6072";
const char* const editor_background = "#111b26";
const char* const editor_current_line = "#1b2c3a";
const char* const status_bar = "#202d3a";
const char* const text = "#dce6ee";
const char* const text_bright = "#edf5fa";
const char* const text_dim = "#7f95a9";
const char* const text_faint = "#536d80";
const char* const text_error = "#d99283";
const char* const code = "#c3dfeb";
const char* const code_comment = "#7f9d8e";
const char* const hint = "#8fb7b3";
const char* const shell = "#fff4c4";
const char* const explosion = "#ffcc88";
const char* const wreck = "#46505a";
const char* const track = "#64717a";
const char* const hatch = "#243641";
const char* const arena_border_driving = "#8af2ce";
const char* const dialog = "#1d2a37";
const char* const dialog_edge = "#4a6072";
const char* const field = "#111b26";
const char* const row_selected = "#23594e";
const char* const result_box = "#263747";
const char* const result_text = "#f5dc9d";
const std::array<const char*, kTankCount> tank = {"#5ee7bc", "#ffb65c", "#a99aff", "#65bcff"};
}  // namespace color

// ---- A window with a back buffer and a few drawing verbs ---------------------------------

enum class Font { Regular, Bold, Mono };

class Canvas {
public:
    Canvas(const std::string& title, int width, int height, int min_width, int min_height)
        : m_width(width), m_height(height) {
        m_display = XOpenDisplay(nullptr);
        if (!m_display)
            throw std::runtime_error("Cannot open an X11 display. Run in WSLg or a Linux desktop "
                                     "(DISPLAY must be set), or use --headless.");
        m_window = XCreateSimpleWindow(m_display, DefaultRootWindow(m_display), 0, 0, width, height, 0, 0, 0);
        XStoreName(m_display, m_window, title.c_str());
        XSelectInput(m_display, m_window, ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask
                                              | StructureNotifyMask | FocusChangeMask);
        // A held key then gives one press and one release, not a release/press pair for
        // every repeat: "is this key down" can be tracked from the events.
        XkbSetDetectableAutoRepeat(m_display, True, nullptr);
        m_close_request = XInternAtom(m_display, "WM_DELETE_WINDOW", False);
        XSetWMProtocols(m_display, m_window, &m_close_request, 1);

        XSizeHints hints{};
        hints.flags = PMinSize;
        hints.min_width = min_width;
        hints.min_height = min_height;
        XSetWMNormalHints(m_display, m_window, &hints);

        m_gc = XCreateGC(m_display, m_window, 0, nullptr);
        m_regular = load_font({"-misc-fixed-medium-r-normal--14-*-*-*-*-*-iso8859-1", "fixed"});
        m_bold = load_font({"9x15bold"});
        m_mono = load_font({"6x13"});
        if (!m_regular) throw std::runtime_error("No usable X11 font");
        if (!m_bold) m_bold = m_regular;
        if (!m_mono) m_mono = m_regular;
        XMapWindow(m_display, m_window);
    }

    ~Canvas() {
        if (m_buffer) XFreePixmap(m_display, m_buffer);
        if (m_mono != m_regular) XFreeFont(m_display, m_mono);
        if (m_bold != m_regular) XFreeFont(m_display, m_bold);
        XFreeFont(m_display, m_regular);
        XFreeGC(m_display, m_gc);
        XDestroyWindow(m_display, m_window);
        XCloseDisplay(m_display);
    }

    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    int width() const { return m_width; }
    int height() const { return m_height; }
    Display* display() const { return m_display; }
    void resize(int width, int height) { m_width = width; m_height = height; }
    bool is_close_request(const XEvent& event) const {
        return event.type == ClientMessage && static_cast<Atom>(event.xclient.data.l[0]) == m_close_request;
    }

    /// Start a frame: everything is drawn to an off-screen buffer the size of the window.
    void begin_frame() {
        if (m_buffer) XFreePixmap(m_display, m_buffer);
        m_buffer = XCreatePixmap(m_display, m_window, m_width, m_height,
                                 DefaultDepth(m_display, DefaultScreen(m_display)));
    }

    /// Finish a frame: show the buffer.
    void end_frame() {
        XCopyArea(m_display, m_buffer, m_window, m_gc, 0, 0, m_width, m_height, 0, 0);
        XFlush(m_display);
    }

    void fill_rect(int x, int y, int w, int h, const char* colour) {
        set_colour(colour);
        XFillRectangle(m_display, m_buffer, m_gc, x, y, std::max(0, w), std::max(0, h));
    }

    void outline_rect(int x, int y, int w, int h, const char* colour) {
        set_colour(colour);
        XDrawRectangle(m_display, m_buffer, m_gc, x, y, std::max(0, w), std::max(0, h));
    }

    void line(int x0, int y0, int x1, int y1, const char* colour, int thickness = 1) {
        set_colour(colour);
        if (thickness > 1) XSetLineAttributes(m_display, m_gc, thickness, LineSolid, CapRound, JoinRound);
        XDrawLine(m_display, m_buffer, m_gc, x0, y0, x1, y1);
        if (thickness > 1) XSetLineAttributes(m_display, m_gc, 1, LineSolid, CapButt, JoinMiter);
    }

    void circle(int x, int y, int radius, const char* colour, bool filled = true) {
        set_colour(colour);
        const int size = radius * 2, full_circle = 360 * 64;
        if (filled) XFillArc(m_display, m_buffer, m_gc, x - radius, y - radius, size, size, 0, full_circle);
        else XDrawArc(m_display, m_buffer, m_gc, x - radius, y - radius, size, size, 0, full_circle);
    }

    void polygon(const std::array<XPoint, 4>& corners, const char* colour) {
        set_colour(colour);
        XPoint points[4] = {corners[0], corners[1], corners[2], corners[3]};
        XFillPolygon(m_display, m_buffer, m_gc, points, 4, Convex, CoordModeOrigin);
    }

    void text(int x, int y, const std::string& string, const char* colour = color::text, Font font = Font::Regular) {
        XSetFont(m_display, m_gc, font_of(font)->fid);
        set_colour(colour);
        XDrawString(m_display, m_buffer, m_gc, x, y, string.data(), static_cast<int>(string.size()));
    }

    /// Write the current frame to a binary PPM file.
    void save_ppm(const std::string& path) {
        XSync(m_display, False);
        XImage* image = XGetImage(m_display, m_buffer, 0, 0, m_width, m_height, AllPlanes, ZPixmap);
        if (!image) throw std::runtime_error("Screenshot failed");
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << m_width << ' ' << m_height << "\n255\n";
        const Visual* visual = DefaultVisual(m_display, DefaultScreen(m_display));
        const auto channel = [](unsigned long pixel, unsigned long mask) {
            while (mask && !(mask & 1)) {
                mask >>= 1;
                pixel >>= 1;
            }
            return static_cast<char>(mask ? (pixel & mask) * 255 / mask : 0);
        };
        for (int y = 0; y < m_height; ++y) {
            for (int x = 0; x < m_width; ++x) {
                const unsigned long pixel = XGetPixel(image, x, y);
                out.put(channel(pixel, visual->red_mask));
                out.put(channel(pixel, visual->green_mask));
                out.put(channel(pixel, visual->blue_mask));
            }
        }
        XDestroyImage(image);
        if (!out) throw std::runtime_error("Cannot save screenshot to " + path);
    }

private:
    XFontStruct* load_font(std::initializer_list<const char*> names) {
        for (const char* name : names)
            if (XFontStruct* font = XLoadQueryFont(m_display, name)) return font;
        return nullptr;
    }

    XFontStruct* font_of(Font font) const {
        return font == Font::Bold ? m_bold : font == Font::Mono ? m_mono : m_regular;
    }

    void set_colour(const char* name) {
        // Colour names are string literals, so the pointer itself is a fine cache key.
        for (const auto& [known, pixel] : m_colours) {
            if (known == name) {
                XSetForeground(m_display, m_gc, pixel);
                return;
            }
        }
        XColor screen{}, exact{};
        XAllocNamedColor(m_display, DefaultColormap(m_display, DefaultScreen(m_display)), name, &screen, &exact);
        m_colours.push_back({name, screen.pixel});
        XSetForeground(m_display, m_gc, screen.pixel);
    }

    Display* m_display = nullptr;
    Window m_window = 0;
    GC m_gc = nullptr;
    Pixmap m_buffer = 0;
    Atom m_close_request{};
    XFontStruct* m_regular = nullptr;
    XFontStruct* m_bold = nullptr;
    XFontStruct* m_mono = nullptr;
    int m_width, m_height;
    std::vector<std::pair<const char*, unsigned long>> m_colours;
};

// ---- The application ---------------------------------------------------------------------

enum class Action { ToggleRun, Step, Restart, CycleSpeed, SaveBrain, NewTank, NextMap };

// Where typing goes.
enum class Focus {
    Editor,     // into the selected tank's program
    Arena,      // to the tanks: arrow keys and space are "held keys" a program can read
};

constexpr std::size_t kMaxNameLength = 14;

/// Letters, digits, '-' and '_' only: a tank's name is also its file name when saved.
bool allowed_in_name(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

class App {
public:
    App(Arena& arena, MatchOptions options)
        : m_arena(arena), m_options(options),
          m_canvas("Scheme Tanks | Zombie Scheme embedding arena", 1420, 930, 1200, 800),
          m_library(Arena::library()) {
        select_tank(0);
    }

    /// Run until the window is closed.
    void run() {
        restart();
        while (!m_quit) {
            bool redraw = handle_pending_events();
            if (m_running && Clock::now() >= m_next_tick) {
                m_arena.keys = held_keys();
                for (int i = 0; i < m_speed && !m_arena.ended; ++i) m_arena.step();
                if (m_arena.ended) {
                    m_running = false;
                    m_notice = m_arena.result + ". Restart to battle again.";
                }
                m_next_tick = Clock::now() + std::chrono::milliseconds(33);
                redraw = true;
            }
            if (redraw) draw();
            // Sleep until there is input, but never past the next tick.
            pollfd connection{ConnectionNumber(m_canvas.display()), POLLIN, 0};
            poll(&connection, 1, 8);
        }
    }

    // The rest is public so the UI test can drive it directly.

    void restart() {
        m_running = false;
        m_notice = "Starting four private Scheme engines...";
        draw();
        const bool all_loaded = m_arena.reset(m_options);
        ++m_options.seed;       // a different scatter next time (only used with --random)
        m_edited = false;
        m_running = true;
        m_next_tick = Clock::now();
        m_notice = all_loaded ? "All four brains loaded. Battle running."
                              : "A brain failed to load: its roster card shows the error. Edit it and Restart.";
    }

    void perform(Action action) {
        switch (action) {
            case Action::ToggleRun:
                if (m_arena.ended) {
                    m_notice = "The match is over. Restart to begin another.";
                } else {
                    m_running = !m_running;
                    m_next_tick = Clock::now();
                }
                break;
            case Action::Step:
                m_running = false;
                m_arena.step();
                break;
            case Action::Restart:
                restart();
                break;
            case Action::CycleSpeed:
                m_speed = m_speed == 1 ? 2 : m_speed == 2 ? 4 : 1;
                break;
            case Action::SaveBrain:
                save_selected_brain();
                break;
            case Action::NewTank:
                open_new_tank_dialog();
                break;
            case Action::NextMap:
                load_next_map();
                break;
        }
    }

    void select_tank(int slot) {
        m_selected = slot;
        m_editor.attach(&m_arena.tanks[slot].source);
        const Tank& tank = m_arena.tanks[slot];
        m_notice = tank.status + (tank.log.empty() ? "" : "   | printed: " + tank.log);
    }

    void on_key(XKeyEvent& event) {
        KeySym key = 0;
        char typed[64];
        const int typed_length = XLookupString(&event, typed, sizeof typed, &key, nullptr);
        const bool control = event.state & ControlMask;

        if (m_dialog.open) return on_dialog_key(key, std::string_view(typed, typed_length > 0 ? typed_length : 0));
        if (control && (key == XK_Return || key == XK_KP_Enter)) return restart();
        if (control && (key == XK_s || key == XK_S)) return perform(Action::SaveBrain);

        if (m_focus == Focus::Arena) {
            // Driving: the keys are held state for the tanks, not text.
            if (const unsigned bit = drive_key(key)) m_held_keys |= bit;
            else if (key == XK_Escape) set_focus(Focus::Editor);
            return;
        }

        bool changed = false;
        switch (key) {
            case XK_Left:      m_editor.move_left(); break;
            case XK_Right:     m_editor.move_right(); break;
            case XK_Up:        m_editor.move_lines(-1); break;
            case XK_Down:      m_editor.move_lines(1); break;
            case XK_Home:      control ? m_editor.move_to_start() : m_editor.move_to_line_start(); break;
            case XK_End:       control ? m_editor.move_to_end() : m_editor.move_to_line_end(); break;
            case XK_Page_Up:   m_editor.move_lines(-editor_rows()); break;
            case XK_Page_Down: m_editor.move_lines(editor_rows()); break;
            case XK_BackSpace: changed = m_editor.backspace(); break;
            case XK_Delete:    changed = m_editor.erase_forward(); break;
            case XK_Return:
            case XK_KP_Enter:  changed = m_editor.insert("\n"); break;
            case XK_Tab:       changed = m_editor.insert("  "); break;
            default:
                if (!control && typed_length > 0 && static_cast<unsigned char>(typed[0]) >= 32)
                    changed = m_editor.insert(std::string_view(typed, typed_length));
        }
        m_editor.reveal_cursor(editor_rows());
        if (changed) {
            m_edited = true;
            m_notice = "Edits take effect on Restart (Ctrl+Enter). Save brain writes this program to ./saved-bots/.";
        }
    }

    void on_click(const XButtonEvent& event) {
        const bool wheel_up = event.button == 4, wheel_down = event.button == 5;
        if (m_dialog.open) {
            if (!wheel_up && !wheel_down) on_dialog_click(event.x, event.y);
            return;
        }
        if (wheel_up || wheel_down) return m_editor.scroll_by(wheel_up ? -3 : 3);

        for (const Button& button : m_buttons) {
            if (event.x >= button.x && event.x < button.x + button.w && event.y >= button.y
                && event.y < button.y + kButtonHeight)
                return perform(button.action);
        }
        for (int slot = 0; slot < kTankCount; ++slot) {
            const int top = roster_card_top(slot);
            if (event.x >= panel_x() && event.y >= top && event.y < top + kRosterCardHeight)
                return select_tank(slot);
        }
        // Clicking the battlefield sends the keyboard to the tanks; clicking the editor
        // sends it back to the program text.
        if (event.x >= kMargin && event.x < kMargin + arena_size() && event.y >= kArenaTop
            && event.y < kArenaTop + arena_size())
            return set_focus(Focus::Arena);
        if (event.x > panel_x() && event.y >= kEditorTop && event.y < editor_bottom()) {
            set_focus(Focus::Editor);
            const int line = m_editor.first_visible_line() + (event.y - kEditorTop - 8) / kLineHeight;
            const int column = m_editor_first_column + (event.x - editor_text_x()) / kCharWidth;
            m_editor.move_to(line, column);
            m_editor.reveal_cursor(editor_rows());
        }
    }

    void draw() {
        m_canvas.begin_frame();
        m_buttons.clear();
        m_canvas.fill_rect(0, 0, m_canvas.width(), m_canvas.height(), color::background);
        draw_title();
        draw_buttons();
        draw_battlefield();
        draw_roster();
        draw_editor();
        draw_status_bar();
        if (m_dialog.open) draw_new_tank_dialog();
        m_canvas.end_frame();
    }

    void save_screenshot(const std::string& path) {
        draw();
        m_canvas.save_ppm(path);
    }

    void on_key_release(XKeyEvent& event) {
        m_held_keys &= ~drive_key(XLookupKeysym(&event, 0));
    }

    /// Switch to the next map in the maps directory and start a new match on it.
    void load_next_map() {
        const std::vector<MapFile> maps = map_library();
        if (maps.empty()) {
            m_notice = "No .scm files found in the maps directory.";
            return;
        }
        std::size_t next = 0;
        for (std::size_t i = 0; i < maps.size(); ++i)
            if (maps[i].name == m_arena.map().name) next = (i + 1) % maps.size();
        try {
            m_arena.set_map(load_map(maps[next].path.string()));
        } catch (const std::exception& failure) {
            m_notice = failure.what();          // a broken map: say why, keep playing this one
            return;
        }
        restart();
        m_notice = "Map: " + maps[next].summary;
    }

    void set_focus(Focus focus) {
        m_focus = focus;
        m_held_keys = 0;
        m_notice = focus == Focus::Arena
            ? "Driving: arrow keys and space go to the tanks. Click the editor (or press Esc) to type again."
            : "Typing goes to the editor. Click the battlefield to drive a player tank.";
    }

    /// The keys held down, as the tanks should see them: none unless the arena has focus.
    unsigned held_keys() const { return m_focus == Focus::Arena ? m_held_keys : 0; }

    // ---- The New tank dialog ---------------------------------------------------------------

    void open_new_tank_dialog() {
        m_library = Arena::library();
        if (m_library.empty()) {
            m_notice = "No .scm files found in the bots directory.";
            return;
        }
        m_dialog.open = true;
        m_dialog.name = "tank" + std::to_string(m_selected + 1);
        m_dialog.choice = 0;
        for (std::size_t i = 0; i < m_library.size(); ++i)
            if (m_library[i].name == "blank") m_dialog.choice = static_cast<int>(i);
        m_held_keys = 0;
    }

    void choose_template(int index) {
        m_dialog.choice = std::clamp(index, 0, static_cast<int>(m_library.size()) - 1);
    }

    void type_in_dialog(std::string_view text) {
        for (char c : text)
            if (allowed_in_name(c) && m_dialog.name.size() < kMaxNameLength) m_dialog.name += c;
    }

    void cancel_new_tank() { m_dialog.open = false; }

    /// Put a tank with the dialog's name and the chosen template's program in the selected slot.
    void create_new_tank() {
        if (m_dialog.name.empty()) {
            m_notice = "Give the tank a name first.";
            return;
        }
        const BotFile& chosen = m_library[m_dialog.choice];
        std::ifstream in(chosen.path);
        std::ostringstream text;
        text << in.rdbuf();
        m_arena.set_program(m_selected, m_dialog.name, text.str());
        m_editor.attach(&m_arena.tanks[m_selected].source);
        m_dialog.open = false;
        m_edited = true;

        // A player tank is no use while the keys go to the editor.
        const bool player = chosen.name == "player";
        m_focus = player ? Focus::Arena : Focus::Editor;
        m_held_keys = 0;
        m_notice = "New tank '" + m_dialog.name + "' from " + chosen.name + " in slot "
                   + std::to_string(m_selected + 1) + ". Restart (Ctrl+Enter) to bring it into the arena."
                   + (player ? " Then drive with the arrow keys and space." : "");
    }

    bool dialog_open() const { return m_dialog.open; }
    bool running() const { return m_running; }
    Display* display() const { return m_canvas.display(); }

private:
    // ---- Layout: a square battlefield on the left, a control panel on the right ----------

    static constexpr int kMargin = 26;
    static constexpr int kArenaTop = 89;
    static constexpr int kButtonHeight = 32;
    static constexpr int kRosterTop = 103;
    static constexpr int kRosterCardHeight = 59;
    static constexpr int kRosterCardPitch = 65;
    static constexpr int kEditorTop = 426;
    static constexpr int kLineHeight = 17;
    static constexpr int kCharWidth = 6;          // the 6x13 font
    static constexpr int kEditorGutter = 43;      // room for line numbers

    int arena_size() const { return std::min(m_canvas.height() - 165, m_canvas.width() - 600); }
    int panel_x() const { return arena_size() + 2 * kMargin; }
    int panel_width() const { return m_canvas.width() - panel_x() - 24; }
    int roster_card_top(int slot) const { return kRosterTop + slot * kRosterCardPitch; }
    int editor_bottom() const { return m_canvas.height() - 82; }
    int editor_text_x() const { return panel_x() + kEditorGutter; }
    int editor_rows() const { return std::max(1, (editor_bottom() - kEditorTop - 10) / kLineHeight); }
    int editor_columns() const { return std::max(10, (panel_width() - kEditorGutter - 8) / kCharWidth); }

    // The New tank dialog: a box in the middle of the window.
    static constexpr int kDialogWidth = 640;
    static constexpr int kDialogRowHeight = 22;
    int dialog_height() const { return 150 + static_cast<int>(m_library.size()) * kDialogRowHeight; }
    int dialog_x() const { return (m_canvas.width() - kDialogWidth) / 2; }
    int dialog_y() const { return std::max(40, (m_canvas.height() - dialog_height()) / 2); }
    int dialog_rows_top() const { return dialog_y() + 92; }
    int dialog_buttons_top() const { return dialog_y() + dialog_height() - 46; }

    // World units -> pixels.
    double scale() const { return arena_size() / kWorldSize; }
    int screen_x(double world_x) const { return kMargin + static_cast<int>(world_x * scale()); }
    int screen_y(double world_y) const { return kArenaTop + static_cast<int>(world_y * scale()); }

    // ---- Drawing -------------------------------------------------------------------------

    void draw_title() {
        m_canvas.text(kMargin, 34, "SCHEME / TANKS", color::text_bright, Font::Bold);
        m_canvas.text(kMargin, 57, "FOUR BRAINS. ONE ARENA.   Powered by Zombie Scheme", color::text_dim);
    }

    void draw_buttons() {
        int x = panel_x();
        const auto add = [&](int width, const std::string& label, Action action, bool active = false) {
            m_buttons.push_back({x, 20, width, action});
            m_canvas.fill_rect(x, 20, width, kButtonHeight, active ? color::button_active : color::button);
            m_canvas.text(x + 11, 41, label, active ? color::button_active_text : color::text);
            x += width + 8;
        };
        add(76, m_running ? "Pause" : "Run", Action::ToggleRun, m_running);
        add(62, "Step", Action::Step);
        add(84, "Restart", Action::Restart);
        add(50, std::to_string(m_speed) + "x", Action::CycleSpeed);
        add(60, "Save", Action::SaveBrain);
        add(88, "New tank", Action::NewTank);
        add(54, "Map", Action::NextMap);
    }

    void draw_battlefield() {
        const int size = arena_size();
        const bool driving = m_focus == Focus::Arena;
        if (driving) m_canvas.fill_rect(kMargin - 3, kArenaTop - 3, size + 6, size + 6, color::arena_border_driving);
        else m_canvas.fill_rect(kMargin - 1, kArenaTop - 1, size + 2, size + 2, color::arena_border);
        m_canvas.fill_rect(kMargin, kArenaTop, size, size, color::arena_floor);
        for (int k = 0; k <= 16; ++k) {
            const int offset = k * size / 16;
            m_canvas.line(kMargin + offset, kArenaTop, kMargin + offset, kArenaTop + size, color::arena_grid);
            m_canvas.line(kMargin, kArenaTop + offset, kMargin + size, kArenaTop + offset, color::arena_grid);
        }
        m_canvas.text(kMargin + 14, kArenaTop + 23,
                      driving ? "DRIVING / arrow keys + space" : map_caption() + "  (click here to drive)",
                      driving ? color::arena_border_driving : color::text_faint);

        for (const Rect& block : obstacles()) {
            const int x = screen_x(block.left), y = screen_y(block.top);
            const int w = screen_x(block.right) - x, h = screen_y(block.bottom) - y;
            m_canvas.fill_rect(x, y, w, h, color::obstacle);
            m_canvas.outline_rect(x, y, w, h, color::obstacle_edge);
        }

        for (const Shell& shell : m_arena.shells) {
            // A short tail shows which way it is going, in the colour of whoever fired it.
            m_canvas.line(screen_x(shell.x - shell.vx * 0.025), screen_y(shell.y - shell.vy * 0.025),
                          screen_x(shell.x), screen_y(shell.y), color::tank[shell.owner]);
            m_canvas.circle(screen_x(shell.x), screen_y(shell.y), 3, color::shell);
        }

        for (int slot = 0; slot < kTankCount; ++slot) draw_tank(slot);

        for (const Effect& effect : m_arena.effects) {
            // A ring that grows as the effect ages; bigger events last longer and grow larger.
            const double age = 1.0 - effect.life / effect.lifetime;
            const int radius = std::max(3, static_cast<int>(age * effect.lifetime * 60 * scale() + 4));
            m_canvas.circle(screen_x(effect.x), screen_y(effect.y), radius, color::explosion, false);
        }

        if (m_arena.ended) {
            const int centre_x = kMargin + size / 2, centre_y = kArenaTop + size / 2;
            m_canvas.fill_rect(centre_x - 160, centre_y - 34, 320, 68, color::result_box);
            m_canvas.text(centre_x - 130, centre_y + 5, m_arena.result, color::result_text, Font::Bold);
        }

        std::ostringstream summary;
        summary << "T+ " << static_cast<int>(m_arena.time) << "s / " << static_cast<int>(kMatchSeconds)
                << "s     " << m_arena.alive_count() << " alive     " << m_arena.shells.size()
                << " shells     map: " << m_arena.map().name;
        m_canvas.text(kMargin, kArenaTop + size + 27, summary.str(), "#b2c5d3");
        m_canvas.text(kMargin, kArenaTop + size + 49,
                      "30 Hz fixed simulation | blocks stop shells and tanks | 20 damage / hit",
                      "#70899b", Font::Mono);
    }

    void draw_tank(int slot) {
        const Tank& tank = m_arena.tanks[slot];
        const char* colour = color::tank[slot];
        const int cx = screen_x(tank.x), cy = screen_y(tank.y);
        const double zoom = scale();

        if (!tank.alive()) {
            m_canvas.line(cx - 9, cy - 9, cx + 9, cy + 9, color::wreck);
            m_canvas.line(cx + 9, cy - 9, cx - 9, cy + 9, color::wreck);
            return;
        }
        if (slot == m_selected) m_canvas.circle(cx, cy, static_cast<int>(27 * zoom), colour, false);

        // A box given in the tank's own frame (x forward, y to its right), rotated to the hull.
        const double cosine = std::cos(to_radians(tank.heading)), sine = std::sin(to_radians(tank.heading));
        const auto hull_box = [&](double front, double left, double back, double right, const char* fill) {
            const double xs[4] = {front, back, back, front}, ys[4] = {left, left, right, right};
            std::array<XPoint, 4> corners;
            for (int k = 0; k < 4; ++k) {
                corners[k] = {static_cast<short>(cx + (xs[k] * cosine - ys[k] * sine) * zoom),
                              static_cast<short>(cy + (xs[k] * sine + ys[k] * cosine) * zoom)};
            }
            m_canvas.polygon(corners, fill);
        };
        hull_box(-19, -17, 19, -10, color::track);
        hull_box(-19, 10, 19, 17, color::track);
        hull_box(-16, -10, 16, 10, colour);
        m_canvas.circle(cx, cy, static_cast<int>(8 * zoom), color::hatch);
        m_canvas.line(cx, cy, cx + static_cast<int>(std::cos(to_radians(tank.turret)) * 27 * zoom),
                      cy + static_cast<int>(std::sin(to_radians(tank.turret)) * 27 * zoom), colour, 5);

        // Health bar below, name (and anything it is saying) above.
        m_canvas.fill_rect(cx - 20, cy + 25, 40, 4, "#32404a");
        m_canvas.fill_rect(cx - 20, cy + 25, static_cast<int>(40 * tank.health / kStartHealth), 4, colour);
        m_canvas.text(cx - 20, cy - 30, tank.name, colour, Font::Mono);
        if (tank.say_seconds > 0 && !tank.say.empty())
            m_canvas.text(cx - 20, cy - 44, "\"" + tank.say + "\"", color::text_bright, Font::Mono);
    }

    void draw_roster() {
        const int x = panel_x();
        m_canvas.text(x, 89, "BRAIN ROSTER", "#849aab");
        for (int slot = 0; slot < kTankCount; ++slot) {
            const Tank& tank = m_arena.tanks[slot];
            const int y = roster_card_top(slot);
            m_canvas.fill_rect(x, y, panel_width(), kRosterCardHeight,
                               slot == m_selected ? color::panel_selected : color::panel);
            m_canvas.fill_rect(x, y, 4, kRosterCardHeight, color::tank[slot]);

            // "(run)" marks a brain written as a long-running program rather than a callback.
            const std::string style = tank.brain.style() == "run" ? "  (run)" : "";
            m_canvas.text(x + 15, y + 21, std::to_string(slot + 1) + "  " + tank.name + style,
                          color::tank[slot], Font::Bold);

            std::ostringstream stats;
            stats << static_cast<int>(tank.health) << " HP   " << tank.hits << "/" << tank.shots
                  << " hits   " << tank.kills << (tank.kills == 1 ? " kill" : " kills");
            m_canvas.text(x + 200, y + 21, stats.str(), "#c0cfda", Font::Mono);

            const std::size_t room = static_cast<std::size_t>(std::max(10, (panel_width() - 30) / kCharWidth));
            m_canvas.text(x + 15, y + 44, tank.status.substr(0, room),
                          tank.alive() ? "#8299ab" : color::text_error, Font::Mono);
        }
    }

    void draw_editor() {
        const int x = panel_x();
        const Tank& tank = m_arena.tanks[m_selected];
        m_canvas.text(x, 389, "SCHEME EDITOR  /  " + tank.name + (m_edited ? "  [edited]" : ""),
                      color::tank[m_selected], Font::Bold);
        m_canvas.text(x, 411, "Ctrl+Enter restart | Ctrl+S save | click a card to switch tank | click the arena to drive",
                      "#849aab", Font::Mono);
        m_canvas.fill_rect(x, kEditorTop, panel_width(), editor_bottom() - kEditorTop, color::editor_background);

        const std::string& source = m_editor.text();
        const std::vector<std::size_t> starts = m_editor.line_starts();
        const int cursor_line = m_editor.cursor_line(), cursor_column = m_editor.cursor_column();
        const int columns = editor_columns();
        // Scroll sideways only as far as needed to keep the cursor in view.
        m_editor_first_column = std::max(0, cursor_column - columns + 3);

        int y = kEditorTop + 20;
        for (int line = m_editor.first_visible_line();
             line < static_cast<int>(starts.size()) && y < editor_bottom() - 6; ++line, y += kLineHeight) {
            const std::size_t end = line + 1 < static_cast<int>(starts.size()) ? starts[line + 1] - 1 : source.size();
            const std::string full = source.substr(starts[line], end - starts[line]);

            if (line == cursor_line)
                m_canvas.fill_rect(x + 36, y - 12, panel_width() - 36, kLineHeight, color::editor_current_line);
            m_canvas.text(x + 5, y, std::to_string(line + 1), color::text_faint, Font::Mono);

            // Code up to the first ';', then the comment in its own colour.
            const std::size_t comment_at = std::min(full.find(';'), full.size());
            const auto draw_span = [&](std::size_t from, std::size_t to, const char* colour) {
                const std::size_t first = static_cast<std::size_t>(m_editor_first_column);
                from = std::max(from, first);
                to = std::min(to, first + static_cast<std::size_t>(columns));
                if (from >= to) return;
                m_canvas.text(editor_text_x() + static_cast<int>(from - first) * kCharWidth, y,
                              full.substr(from, to - from), colour, Font::Mono);
            };
            draw_span(0, comment_at, color::code);
            draw_span(comment_at, full.size(), color::code_comment);

            if (line == cursor_line) {
                const int caret_x = editor_text_x() + (cursor_column - m_editor_first_column) * kCharWidth;
                m_canvas.line(caret_x, y - 11, caret_x, y + 3, color::tank[m_selected]);
            }
        }

        m_canvas.text(x, m_canvas.height() - 58,
                      "(throttle! -1..1) (turn! deg) (aim! deg) (fire!) (say! \"text\") (next-tick!)",
                      color::hint, Font::Mono);
        m_canvas.text(x, m_canvas.height() - 39,
                      "(enemy-bearing) (enemy-visible?) (scan deg) (enemies) (shells) (key-down? 'up)",
                      color::hint, Font::Mono);
    }

    std::string map_caption() const {
        std::string name = m_arena.map().name;
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return name + " / 800 x 800";
    }

    void draw_new_tank_dialog() {
        const int x = dialog_x(), y = dialog_y(), height = dialog_height();
        m_canvas.fill_rect(x - 1, y - 1, kDialogWidth + 2, height + 2, color::dialog_edge);
        m_canvas.fill_rect(x, y, kDialogWidth, height, color::dialog);
        m_canvas.text(x + 20, y + 30, "NEW TANK  /  slot " + std::to_string(m_selected + 1),
                      color::tank[m_selected], Font::Bold);

        // Name field, with a caret.
        m_canvas.text(x + 20, y + 62, "Name", color::text_dim);
        m_canvas.fill_rect(x + 70, y + 46, 190, 24, color::field);
        m_canvas.text(x + 78, y + 62, m_dialog.name, color::text_bright, Font::Mono);
        const int caret_x = x + 78 + static_cast<int>(m_dialog.name.size()) * kCharWidth + 1;
        m_canvas.line(caret_x, y + 50, caret_x, y + 66, color::tank[m_selected]);
        m_canvas.text(x + 275, y + 62, "letters, digits, - and _", color::text_faint, Font::Mono);

        m_canvas.text(x + 20, y + 86, "Start from", color::text_dim);
        for (std::size_t i = 0; i < m_library.size(); ++i) {
            const int row_y = dialog_rows_top() + static_cast<int>(i) * kDialogRowHeight;
            const bool chosen = static_cast<int>(i) == m_dialog.choice;
            if (chosen) m_canvas.fill_rect(x + 14, row_y, kDialogWidth - 28, kDialogRowHeight - 2, color::row_selected);
            m_canvas.text(x + 22, row_y + 15, m_library[i].name, chosen ? color::text_bright : color::code, Font::Mono);
            const std::size_t room = static_cast<std::size_t>((kDialogWidth - 170) / kCharWidth);
            m_canvas.text(x + 140, row_y + 15, m_library[i].summary.substr(0, room),
                          chosen ? color::button_active_text : color::text_dim, Font::Mono);
        }

        const int buttons = dialog_buttons_top();
        m_canvas.fill_rect(x + 20, buttons, 90, kButtonHeight, color::button_active);
        m_canvas.text(x + 36, buttons + 21, "Create", color::button_active_text);
        m_canvas.fill_rect(x + 120, buttons, 90, kButtonHeight, color::button);
        m_canvas.text(x + 138, buttons + 21, "Cancel", color::text);
        m_canvas.text(x + 230, buttons + 21, "Up/Down choose | Enter creates | Esc cancels", color::text_faint, Font::Mono);
    }

    void on_dialog_key(KeySym key, std::string_view typed) {
        switch (key) {
            case XK_Escape:    return cancel_new_tank();
            case XK_Return:
            case XK_KP_Enter:  return create_new_tank();
            case XK_Up:        return choose_template(m_dialog.choice - 1);
            case XK_Down:      return choose_template(m_dialog.choice + 1);
            case XK_BackSpace:
                if (!m_dialog.name.empty()) m_dialog.name.pop_back();
                return;
            default:
                type_in_dialog(typed);
        }
    }

    void on_dialog_click(int click_x, int click_y) {
        const int x = dialog_x(), buttons = dialog_buttons_top();
        if (click_y >= buttons && click_y < buttons + kButtonHeight) {
            if (click_x >= x + 20 && click_x < x + 110) return create_new_tank();
            if (click_x >= x + 120 && click_x < x + 210) return cancel_new_tank();
        }
        const int row = (click_y - dialog_rows_top()) / kDialogRowHeight;
        if (click_y >= dialog_rows_top() && row < static_cast<int>(m_library.size()) && click_x >= x
            && click_x < x + kDialogWidth)
            choose_template(row);
    }

    static unsigned drive_key(KeySym key) {
        switch (key) {
            case XK_Up:    return kKeyUp;
            case XK_Down:  return kKeyDown;
            case XK_Left:  return kKeyLeft;
            case XK_Right: return kKeyRight;
            case XK_space: return kKeySpace;
            default:       return 0;
        }
    }

    void draw_status_bar() {
        const int height = m_canvas.height(), width = m_canvas.width();
        m_canvas.fill_rect(0, height - 25, width, 25, color::status_bar);
        m_canvas.text(20, height - 8, m_notice.substr(0, static_cast<std::size_t>((width - 40) / kCharWidth)),
                      "#b8cbd7", Font::Mono);
    }

    // ---- Input and actions ---------------------------------------------------------------

    bool handle_pending_events() {
        bool any = false;
        while (XPending(m_canvas.display())) {
            XEvent event;
            XNextEvent(m_canvas.display(), &event);
            any = true;
            if (m_canvas.is_close_request(event)) m_quit = true;
            else if (event.type == ConfigureNotify) m_canvas.resize(event.xconfigure.width, event.xconfigure.height);
            else if (event.type == KeyPress) on_key(event.xkey);
            else if (event.type == KeyRelease) on_key_release(event.xkey);
            else if (event.type == FocusOut) m_held_keys = 0;     // we will not see the releases
            else if (event.type == ButtonPress) on_click(event.xbutton);
        }
        return any;
    }

    void save_selected_brain() {
        const Tank& tank = m_arena.tanks[m_selected];
        const std::filesystem::path directory = std::filesystem::current_path() / "saved-bots";
        std::error_code ignored;
        std::filesystem::create_directories(directory, ignored);
        const std::filesystem::path path = directory / (tank.name + ".scm");
        std::ofstream out(path);
        out << tank.source;
        out.close();
        m_notice = out ? "Saved " + path.string() : "Save failed: " + path.string();
    }

    struct Button {
        int x, y, w;
        Action action;
    };

    Arena& m_arena;
    MatchOptions m_options;
    Canvas m_canvas;
    Editor m_editor;
    std::vector<BotFile> m_library;
    std::vector<Button> m_buttons;

    struct NewTankDialog {
        bool open = false;
        std::string name;
        int choice = 0;                 // index into m_library
    } m_dialog;

    Focus m_focus = Focus::Editor;
    unsigned m_held_keys = 0;           // Key bits currently down (meaningful with Focus::Arena)
    int m_selected = 0;
    int m_speed = 1;                    // simulation ticks per frame
    bool m_running = false;
    bool m_quit = false;
    bool m_edited = false;              // the selected program differs from what is running
    int m_editor_first_column = 0;      // horizontal scroll, set while drawing
    std::string m_notice = "Select a tank to edit its Scheme brain. Restart compiles all four programs.";
    Clock::time_point m_next_tick = Clock::now();
};

void require(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("UI TEST FAILED: " + what);
}

}  // namespace

int run_window(Arena& arena, const MatchOptions& options) {
    App app(arena, options);
    app.run();
    return 0;
}

int run_ui_test(Arena& arena, const std::string& screenshot_path) {
    App app(arena, MatchOptions{});

    app.restart();
    require(app.running(), "Restart starts the match");
    app.perform(Action::ToggleRun);
    require(!app.running(), "Run/Pause pauses");
    const double before = arena.time;
    app.perform(Action::Step);
    require(arena.time > before, "Step advances the simulation");

    // Type a character into the second tank's program, then delete it again.
    app.select_tank(1);
    const std::string original = arena.tanks[1].source;
    XKeyEvent key{};
    key.display = app.display();
    key.keycode = XKeysymToKeycode(app.display(), XK_semicolon);
    app.on_key(key);
    require(arena.tanks[1].source == ";" + original, "typing inserts into the selected brain");
    key.keycode = XKeysymToKeycode(app.display(), XK_BackSpace);
    app.on_key(key);
    require(arena.tanks[1].source == original, "Backspace deletes");

    // New tank: name it, pick the player template, create.
    app.perform(Action::NewTank);
    require(app.dialog_open(), "New tank opens the dialog");
    key.keycode = XKeysymToKeycode(app.display(), XK_BackSpace);
    for (int i = 0; i < 8; ++i) app.on_key(key);                    // clear the suggested name
    app.type_in_dialog("ace pilot!_1");                             // the space and '!' are refused
    const std::vector<BotFile> library = Arena::library();
    int player_row = -1;
    for (std::size_t i = 0; i < library.size(); ++i)
        if (library[i].name == "player") player_row = static_cast<int>(i);
    require(player_row >= 0, "the player template ships");
    app.choose_template(player_row);
    app.save_screenshot(screenshot_path + ".dialog.ppm");
    key.keycode = XKeysymToKeycode(app.display(), XK_Return);
    app.on_key(key);
    require(!app.dialog_open(), "Enter creates the tank and closes the dialog");
    require(arena.tanks[1].name == "acepilot_1", "the tank has the typed name: " + arena.tanks[1].name);
    require(arena.tanks[1].source.find("key-down?") != std::string::npos, "and the player template's program");
    require(arena.tanks[1].source != original, "which replaced the old program");

    // Cancelling changes nothing.
    app.perform(Action::NewTank);
    key.keycode = XKeysymToKeycode(app.display(), XK_Escape);
    app.on_key(key);
    require(!app.dialog_open() && arena.tanks[1].name == "acepilot_1", "Esc cancels the dialog");

    // Drive it: creating a player tank gave the keyboard to the arena.
    app.restart();
    app.perform(Action::ToggleRun);                                 // pause: step by hand
    const double start_x = arena.tanks[1].x, start_y = arena.tanks[1].y;
    key.keycode = XKeysymToKeycode(app.display(), XK_Up);
    app.on_key(key);
    require(app.held_keys() == kKeyUp, "an arrow key is held while the arena has focus");
    for (int tick = 0; tick < 6; ++tick) {
        arena.keys = app.held_keys();
        arena.step();
    }
    require(std::hypot(arena.tanks[1].x - start_x, arena.tanks[1].y - start_y) > 10, "the held key drives the tank");
    app.on_key_release(key);
    require(app.held_keys() == 0, "releasing the key lets go");
    app.set_focus(Focus::Editor);
    app.on_key(key);
    require(app.held_keys() == 0, "with the editor focused the keys are not driving");
    app.set_focus(Focus::Arena);
    arena.keys = 0;

    // The Map button moves to the next layout and restarts on it.
    const std::string first_map = arena.map().name;
    const std::size_t first_blocks = obstacles().size();
    app.perform(Action::NextMap);
    require(arena.map().name != first_map, "Map switches to another map");
    require(app.running() && arena.time == 0, "and starts a new match on it");
    for (int tick = 0; tick < 45 && !arena.ended; ++tick) arena.step();
    app.save_screenshot(screenshot_path + ".map.ppm");
    const std::size_t map_count = map_library().size();
    for (std::size_t i = 1; i < map_count; ++i) app.perform(Action::NextMap);
    require(arena.map().name == first_map && obstacles().size() == first_blocks, "cycling comes back round");

    app.restart();
    for (int tick = 0; tick < 75 && !arena.ended; ++tick) arena.step();
    app.save_screenshot(screenshot_path);
    std::cout << "PASS window: controls, editor, new-tank dialog, driving, maps, rendering; screenshot " << screenshot_path << "\n";
    return 0;
}

}  // namespace tanks
