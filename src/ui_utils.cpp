#include <string>
#include <cstring>
#include <vector>
#include "ui_utils.h"
#include "path_suggestions.h"
#include "platform_utils.h"
#include "localization.h"
#include <array>
#include <tuple>
#include <cwctype>
#include <cstdint>
#include <climits>
#include <algorithm>
#include <chrono>
#include <cstdlib>

void draw_terminal_border() {
    // Empty: header and footer now draw their own borders.
}
static void draw_horizontal_line(int row, int col_start, int col_end, chtype left, chtype mid, chtype right) {
    mvaddch(row, col_start, left);
    for (int c = col_start + 1; c < col_end; ++c)
        mvaddch(row, c, mid);
    mvaddch(row, col_end, right);
}

static std::string utf8_prefix(const std::string& value, size_t max_bytes) {
    if (value.size() <= max_bytes) return value;
    size_t prefix = max_bytes > 3 ? max_bytes - 3 : max_bytes;
    while (prefix > 0 && prefix < value.size() &&
           (static_cast<unsigned char>(value[prefix]) & 0xc0) == 0x80) --prefix;
    std::string clipped = value.substr(0, prefix);
    if (max_bytes > 3 && prefix + 3 <= max_bytes) clipped += "...";
    return clipped;
}

static int display_width(const std::string& value) {
    return static_cast<int>(std::count_if(value.begin(), value.end(), [](char character) {
        return (static_cast<unsigned char>(character) & 0xc0) != 0x80;
    }));
}

struct Hotspot {
    int row;
    int first_column;
    int end_column;
    int key;
};
// Rebuilt with every frame; the first match wins.
static std::vector<Hotspot> hotspots;

int key_at(int x, int y) {
    for (const auto& spot : hotspots)
        if (y == spot.row && x >= spot.first_column && x < spot.end_column) return spot.key;
    return ERR;
}

void enable_mouse() {
    mousemask(ALL_MOUSE_EVENTS | REPORT_MOUSE_POSITION, nullptr);
    // Report presses at once; double clicks are recognized in read_mouse().
    mouseinterval(0);
}

MouseInput read_mouse() {
    static std::chrono::steady_clock::time_point last_press;
    static int last_x = -1, last_y = -1;
    MouseInput input;
    MEVENT event;
    if (getmouse(&event) != OK) return input;
    input.x = event.x;
    input.y = event.y;
    if (event.bstate & BUTTON4_PRESSED) input.kind = MouseKind::wheel_up;
    else if (event.bstate & BUTTON5_PRESSED) input.kind = MouseKind::wheel_down;
    else if (event.bstate & BUTTON1_PRESSED) {
        input.kind = MouseKind::press;
        const auto now = std::chrono::steady_clock::now();
        input.double_click = now - last_press < std::chrono::milliseconds(500) &&
            event.y == last_y && std::abs(event.x - last_x) <= 1;
        // A third quick press starts over instead of counting as another double click.
        last_press = input.double_click ? std::chrono::steady_clock::time_point{} : now;
        last_x = event.x;
        last_y = event.y;
        input.control = (event.bstate & BUTTON_CTRL) != 0;
    } else if (event.bstate & BUTTON3_PRESSED) input.kind = MouseKind::menu;
    else if (event.bstate & BUTTON1_RELEASED) input.kind = MouseKind::release;
    // PDCurses reports movement without any button flag.
    else if (event.bstate == 0 || (event.bstate & REPORT_MOUSE_POSITION)) input.kind = MouseKind::move;
    return input;
}

// PDCurses drops movement without a pressed button but still remembers where the
// pointer is, so popups that react to hovering ask for it between keys.
static bool pointer_position(int& x, int& y) {
#ifdef PDCURSES
    MEVENT event;
    if (getmouse(&event) != OK) return false;
    x = event.x;
    y = event.y;
    return true;
#else
    (void)x;
    (void)y;
    return false;
#endif
}

// Position of a click inside a popup, or false for any other mouse event.
static bool popup_click(WINDOW* win, int& x, int& y, bool& inside) {
    const auto mouse = read_mouse();
    if (mouse.kind != MouseKind::press) return false;
    inside = wenclose(win, mouse.y, mouse.x);
    x = mouse.x - getbegx(win);
    y = mouse.y - getbegy(win);
    return true;
}

// Index of the "Enter accepts, Esc cancels" segment at a column of the hint.
static int hint_segment(const std::string& hint, int column) {
    int segment = 0;
    for (const char character : hint) {
        if ((static_cast<unsigned char>(character) & 0xc0) == 0x80) continue;
        if (column-- <= 0) return segment;
        if (character == ',' || character == ';') ++segment;
    }
    return -1;
}

static void close_popup(WINDOW* win) {
    delwin(win);
    touchwin(stdscr);
    refresh();
}

void sync_terminal_size() {
#ifdef PDCURSES
    // ncurses resizes stdscr by itself; PDCurses leaves it to the application.
    if (is_termresized()) resize_term(0, 0);
#endif
}

static std::vector<std::string> wrap_utf8(const std::string& value, size_t max_bytes) {
    std::vector<std::string> lines;
    for (size_t start = 0; start < value.size();) {
        size_t end = std::min(value.size(), start + max_bytes);
        while (end < value.size() && end > start + 1 &&
               (static_cast<unsigned char>(value[end]) & 0xc0) == 0x80) --end;
        lines.push_back(value.substr(start, end - start));
        start = end;
    }
    return lines;
}

static std::string filter_summary(const FilterOptions& filter, size_t matching_files) {
    if (!filter_is_active(filter)) return {};
    const std::string query = filter.text.empty() ? "*" : utf8_prefix(filter.text, 13);
    const std::string extension = filter.extension.empty()
        ? "" : " ext:" + utf8_prefix(filter.extension, 9);
    return std::string(text(Text::FilterLabel)) + ": " + query + extension + " (" +
           std::to_string(matching_files) + ")";
}

static ViewContext view_context;

void set_view_context(const ViewContext& context) { view_context = context; }

void draw_header(int cols, const std::filesystem::path& current_path, int page, int total_pages,
                 SortOptions sort, const FilterOptions& filter, size_t matching_files) {
    hotspots.clear();
    // Top border
    draw_horizontal_line(0, 0, cols - 1, ACS_ULCORNER, ACS_HLINE, ACS_URCORNER);

    // Left: " TreeFiles " in bold
    attron(A_BOLD);
    mvaddstr(0, 2, " TreeFiles ");
    attroff(A_BOLD);

    // Separator after title
    mvaddch(0, 14, ACS_VLINE);

    // Center: path
    std::string path_str = current_path.u8string();
    auto home = home_directory().u8string();
    if (!home.empty() && path_str.compare(0, home.size(), home) == 0) {
        path_str = "~" + path_str.substr(home.size());
    }

    int path_x = 16;
    const Text sort_text = sort.key == SortKey::size ? Text::SortSize
        : sort.key == SortKey::name ? Text::SortName : Text::SortMtime;
    std::string right_status = filter_summary(filter, matching_files);
    if (view_context.flat && right_status.empty())
        right_status = std::string(text(Text::FilesLabel)) + ": " + std::to_string(matching_files);
    const int filter_width = display_width(right_status);
    if (!right_status.empty()) right_status += " | ";
    const int sort_start = display_width(right_status);
    right_status += std::string(text(Text::SortLabel)) + ": " + text(sort_text) + "/" + sort_order_name(sort.order);
    const int sort_end = display_width(right_status);
    if (total_pages > 1)
        right_status += " | " + std::string(text(Text::Page)) + " " + std::to_string(page + 1) + "/" + std::to_string(total_pages);
    int right_x = cols - 3 - static_cast<int>(right_status.size());
    int max_path_w = right_x - path_x - 4;
    if (max_path_w > 5 && (int)path_str.size() > max_path_w) {
        path_str = path_str.substr(0, max_path_w - 1) + "\u2026";
    }
    if (max_path_w > 0) {
        mvaddstr(0, path_x, path_str.c_str());
        hotspots.push_back({0, path_x, path_x + display_width(path_str), 'o'});
    }

    if (right_x > path_x + 2) {
        mvaddch(0, right_x - 2, ACS_VLINE);
        mvaddstr(0, right_x, right_status.c_str());
        hotspots.push_back({0, right_x, right_x + filter_width, '/'});
        hotspots.push_back({0, right_x + sort_start, right_x + sort_end, 's'});
    }
}

struct Shortcut {
    std::string key_name;
    std::string action;
    int key;
};

std::map<std::filesystem::path, std::uintmax_t> outermost_marked() {
    std::map<std::filesystem::path, std::uintmax_t> items;
    for (const auto& [path, size] : view_context.marked) {
        bool inside = false;
        for (auto parent = path.parent_path(); !inside && parent != parent.parent_path(); parent = parent.parent_path())
            inside = view_context.marked.count(parent) > 0;
        if (!inside) items[path] = size;
    }
    return items;
}

std::string delete_label() {
    std::string label = text(Text::DeleteAction);
    const auto items = outermost_marked();
    if (items.empty()) return label;
    std::uintmax_t bytes = 0;
    for (const auto& [path, size] : items) bytes += size;
    return label + " " + std::to_string(items.size()) + " (" + human_readable_size(bytes) + ")";
}

static int shortcut_width(const Shortcut& shortcut) {
    return display_width(shortcut.key_name) + 3 + display_width(shortcut.action);
}

// Buttons for the current selection, always on one line so that the list never
// moves. The help popup keeps whatever does not fit.
static std::vector<Shortcut> footer_shortcuts(int cols) {
    std::vector<Shortcut> shortcuts;
    if (view_context.target != FooterTarget::none) {
        const Text action = view_context.target == FooterTarget::directory ? Text::EnterAction
            : view_context.target == FooterTarget::file ? Text::OpenAction : Text::MoreEntriesAction;
        shortcuts.push_back({text(Text::KeyEnter), text(action), '\n'});
    }
    shortcuts.push_back({text(Text::KeyBackspace), text(view_context.flat ? Text::TreeAction : Text::ParentAction), KEY_BACKSPACE});
    if (view_context.target == FooterTarget::directory || view_context.target == FooterTarget::file)
        shortcuts.push_back({text(Text::KeyDelete), delete_label(), KEY_DC});
    if (!view_context.marked.empty()) shortcuts.push_back({"Esc", text(Text::UnmarkAction), 27});
    if (!view_context.flat) shortcuts.push_back({"A", text(Text::LargestAction), 'a'});
    shortcuts.push_back({"S", text(Text::SortAction), 's'});
    shortcuts.push_back({"/", text(Text::SearchAction), '/'});
    if (view_context.filtered) shortcuts.push_back({"F", text(Text::ClearSearchAction), 'f'});
    if (view_context.warnings) shortcuts.push_back({"W", text(Text::WarningsAction), 'w'});
    shortcuts.push_back({"?", text(Text::HelpAction), '?'});
    shortcuts.push_back({"Q", text(Text::QuitAction), 'q'});

    const auto total_width = [&] {
        int width = 2 * (static_cast<int>(shortcuts.size()) - 1);
        for (const auto& shortcut : shortcuts) width += shortcut_width(shortcut);
        return width;
    };
    // Least needed first.
    for (const int key : {int('s'), int('q'), int('w'), int('a'), int('/'), int('f'), 27, KEY_DC, KEY_BACKSPACE, int('\n')}) {
        if (total_width() <= cols - 4) break;
        shortcuts.erase(std::remove_if(shortcuts.begin(), shortcuts.end(),
            [key](const Shortcut& shortcut) { return shortcut.key == key; }), shortcuts.end());
    }
    return shortcuts;
}

static void draw_shortcut(WINDOW* win, int row, int column, const Shortcut& shortcut, int key_width = 0) {
    wattron(win, A_REVERSE);
    mvwaddstr(win, row, column, (" " + shortcut.key_name + " ").c_str());
    wattroff(win, A_REVERSE);
    mvwaddstr(win, row, column + std::max(key_width, display_width(shortcut.key_name)) + 3, shortcut.action.c_str());
}

int footer_height() {
    return 3; // separator + buttons + bottom
}

void draw_scan_status(int row, int cols, const std::string& status) {
    if (row < 0 || cols < 4) return;
    move(row, 0);
    clrtoeol();
    const std::string clipped = utf8_prefix(status, static_cast<size_t>(cols - 2));
    if (!clipped.empty()) mvaddnstr(row, 1, clipped.c_str(), static_cast<int>(clipped.size()));
    const std::string cancel = text(Text::CancelScanBinding);
    const size_t position = clipped.find(cancel);
    if (position != std::string::npos) {
        const int column = 1 + display_width(clipped.substr(0, position));
        hotspots.push_back({row, column, column + display_width(cancel), 27});
    }
}

void draw_footer(int rows, int cols, int selected, int total_entries, double last_scan_ms,
                 bool scan_has_warnings, const FilterOptions& filter, size_t matching_files) {
    const int footer_start = rows - footer_height();

    // Top separator
    draw_horizontal_line(footer_start, 0, cols - 1, ACS_LTEE, ACS_HLINE, ACS_RTEE);

    std::string scan_str = format_scan_time(last_scan_ms);
    const char* scan_label = text(Text::Scan);
    std::string decorated_scan = scan_has_warnings ? std::string(scan_label) + "*" : scan_label;
    std::string right_info = filter_summary(filter, matching_files);
    if (!right_info.empty()) right_info += " | ";
    if (total_entries > 0) {
        right_info += std::to_string(selected + 1) + "/" + std::to_string(total_entries) +
            "  " + decorated_scan + ": " + scan_str;
    } else {
        right_info += decorated_scan + ": " + scan_str;
    }
    right_info = " " + right_info + " ";
    if (right_info.size() > static_cast<size_t>(std::max(0, cols - 4)))
        right_info = utf8_prefix(right_info, static_cast<size_t>(std::max(0, cols - 4)));

    const int button_row = footer_start + 1;
    mvaddch(button_row, 0, ACS_VLINE);
    mvaddch(button_row, cols - 1, ACS_VLINE);
    int column = 2;
    for (const auto& shortcut : footer_shortcuts(cols)) {
        const int width = shortcut_width(shortcut);
        draw_shortcut(stdscr, button_row, column, shortcut);
        hotspots.push_back({button_row, column, column + width, shortcut.key});
        column += width + 2;
    }

    // Bottom border with embedded scan/position info
    int right_w = static_cast<int>(right_info.size());
    int right_x = cols - 2 - right_w;
    if (right_x < 2) right_x = 2;

    mvaddch(rows - 1, 0, ACS_LLCORNER);
    for (int c = 1; c < right_x; ++c) mvaddch(rows - 1, c, ACS_HLINE);
    mvaddstr(rows - 1, right_x, right_info.c_str());
    for (int c = right_x + right_w; c < cols - 1; ++c) mvaddch(rows - 1, c, ACS_HLINE);
    mvaddch(rows - 1, cols - 1, ACS_LRCORNER);
}

static bool is_last_sibling(const std::vector<EntryInfo>& entries, int idx) {
    int my_depth = entries[idx].depth;
    for (int j = idx + 1; j < (int)entries.size(); ++j) {
        if (entries[j].depth < my_depth) return true;
        if (entries[j].depth == my_depth) return false;
    }
    return true;
}

static int find_ancestor(const std::vector<EntryInfo>& entries, int idx, int level) {
    for (int j = idx - 1; j >= 0; --j) {
        if (entries[j].depth == level) return j;
    }
    return -1;
}

static std::string build_tree_prefix(const std::vector<EntryInfo>& entries, int idx) {
    int depth = entries[idx].depth;
    std::string prefix;

    for (int l = 0; l < depth; ++l) {
        int anc = find_ancestor(entries, idx, l);
        if (anc >= 0 && !is_last_sibling(entries, anc)) {
            prefix += "\u2502    ";
        } else {
            prefix += "     ";
        }
    }

    // First entry uses corner instead of T-branch (no parent above)
    if (idx == 0) {
        if (is_last_sibling(entries, idx))
            prefix += "\u2514\u2500\u2500\u2500 ";
        else
            prefix += "\u250c\u2500\u2500\u2500 ";
    } else if (is_last_sibling(entries, idx)) {
        prefix += "\u2514\u2500\u2500\u2500 ";
    } else {
        prefix += "\u251c\u2500\u2500\u2500 ";
    }

    return prefix;
}

// Draws complete UTF-8 characters until `end_col`, colored as the bar where it reaches.
static int draw_over_bar(int row, int col, int end_col, int bar_end, const std::string& value) {
    for (size_t c = 0; c < value.size() && col < end_col;) {
        size_t next = c + 1;
        while (next < value.size() && (static_cast<unsigned char>(value[next]) & 0xc0) == 0x80) ++next;
        const int pair = col < bar_end ? 2 : 1;
        attron(COLOR_PAIR(pair));
        mvaddnstr(row, col, value.c_str() + c, static_cast<int>(next - c));
        attroff(COLOR_PAIR(pair));
        const int next_col = getcurx(stdscr);
        if (next_col < col) break;
        col = next_col;
        c = next;
    }
    return col;
}

static void draw_right(int row, int end_col, const std::string& value) {
    mvaddstr(row, end_col - display_width(value), value.c_str());
}

void print_directory_entries(const std::vector<EntryInfo>& entries, int selected, int scroll_offset, int visible_rows, int total_entries, int start_row, int start_col) {
    const int cols = getmaxx(stdscr);
    const bool flat = view_context.flat;

    // Data columns appear as they fit: share of the folder, date and number of files.
    constexpr int percent_width = 5, date_width = 16, files_width = 17;
    const int right_edge = cols - 2;
    const bool show_percent = cols >= 70, show_date = cols >= 95;
    const bool show_files = cols >= 115 && !flat;
    const int date_end = right_edge;
    const int files_end = date_end - (show_date ? date_width + 2 : 0);
    const int percent_end = files_end - (show_files ? files_width + 2 : 0);
    const int text_end = percent_end - (show_percent ? percent_width + 2 : 0);

    // Scrollbar thumb position
    int thumb_pos = start_row;
    int thumb_size = 1;
    if (total_entries > visible_rows) {
        thumb_size = std::max(1, visible_rows * visible_rows / total_entries);
        thumb_pos = start_row + (scroll_offset * (visible_rows - thumb_size)) / std::max(1, total_entries - visible_rows);
    }
    std::uintmax_t largest = 1;
    if (flat) for (const auto& entry : entries) largest = std::max(largest, entry.size);

    for (int i = 0; i < visible_rows; ++i) {
        const int idx = scroll_offset + i;
        const int bar_row = start_row + i;
        mvaddch(bar_row, 0, ACS_VLINE);
        const bool thumb = total_entries > visible_rows && bar_row >= thumb_pos && bar_row < thumb_pos + thumb_size;
        mvaddch(bar_row, cols - 1, thumb ? ACS_CKBOARD : ACS_VLINE);

        if (idx >= static_cast<int>(entries.size())) continue;
        const auto& e = entries[idx];
        const bool is_nav = e.type == "[RESTO_NEXT]" || e.type == "[RESTO_PREV]";
        const bool is_dir = e.type == "[DIR] ";
        const bool marked = !is_nav && view_context.marked.count(e.full_path) > 0;
        if (marked) {
            attron(A_BOLD);
            mvaddch(bar_row, 1, '*');
            attroff(A_BOLD);
        }

        int bar_col = start_col;
        if (!flat) {
            std::string tree_prefix = build_tree_prefix(entries, idx);
            // The last dash of a directory shows its state and is where a click toggles it.
            if (is_dir) tree_prefix.replace(tree_prefix.size() - 4, 3, e.expanded ? "\u25be" : "\u25b8");
            attron(COLOR_PAIR(1));
            mvaddstr(bar_row, start_col, tree_prefix.c_str());
            attroff(COLOR_PAIR(1));
            bar_col += 5 * (e.depth + 1);
        }

        if (is_nav) {
            if (idx == selected) attron(A_REVERSE);
            attron(A_BOLD);
            mvaddstr(bar_row, bar_col, e.name.c_str());
            attroff(A_BOLD);
            if (idx == selected) attroff(A_REVERSE);
            continue;
        }

        const int parent = flat || e.depth == 0 ? -1 : find_ancestor(entries, idx, e.depth - 1);
        const std::uintmax_t whole = std::max<std::uintmax_t>(1, parent >= 0 ? entries[parent].size : view_context.total_bytes);
        const bool known = e.size_status != SizeStatus::unavailable;
        const double share = known ? std::min(1.0, static_cast<double>(e.size) / static_cast<double>(whole)) : 0.0;
        // Single files are tiny next to a whole tree, so there they compare with the largest.
        const double length = flat && known ? static_cast<double>(e.size) / static_cast<double>(largest) : share;
        const int bar_width = std::max(1, static_cast<int>((text_end - bar_col) * std::min(1.0, length)));
        attron(COLOR_PAIR(2));
        for (int b = 0; b < bar_width && bar_col + b < text_end; ++b) mvaddch(bar_row, bar_col + b, ACS_CKBOARD);
        attroff(COLOR_PAIR(2));

        std::string size_str = known ? human_readable_size(e.size) : text(Text::SizeUnavailable);
        if (e.size_status == SizeStatus::partial) size_str += " (" + std::string(text(Text::SizePartial)) + ")";
        std::string name = e.name, folder;
        if (flat) {
            const size_t separator = name.find_last_of("/\\");
            if (separator != std::string::npos) {
                folder = name.substr(0, separator);
                name.erase(0, separator + 1);
            }
        }
        if (is_dir) name += "/";
        if (e.type == "[LINK]") name += " @";

        const attr_t emphasis = idx == selected ? A_REVERSE : A_NORMAL;
        attron(emphasis);
        const int end = draw_over_bar(bar_row, bar_col, text_end, bar_col + bar_width, name + "  " + size_str);
        attroff(emphasis);
        if (!folder.empty()) draw_over_bar(bar_row, end + 3, text_end, bar_col + bar_width, folder);

        attron(COLOR_PAIR(1));
        if (show_percent && known) {
            const int percent = static_cast<int>(share * 100 + 0.5);
            draw_right(bar_row, percent_end, (percent == 0 && e.size > 0 ? "<1" : std::to_string(percent)) + " %");
        }
        const std::string unit = text(Text::FilesColumn); // the plural only adds an s
        if (show_files && is_dir && known)
            draw_right(bar_row, files_end, std::to_string(e.files) + " " + unit.substr(0, unit.size() - (e.files == 1)));
        if (show_date && e.modified) draw_right(bar_row, date_end, format_modified(*e.modified));
        attroff(COLOR_PAIR(1));
    }
    if (entries.empty()) mvaddstr(start_row, start_col, text(Text::NothingToShow));
}

int context_menu(int x, int y, const std::vector<MenuItem>& items) {
    int rows = 0, cols = 0;
    getmaxyx(stdscr, rows, cols);
    int width = 0;
    for (const auto& item : items) width = std::max(width, display_width(item.label));
    width += 4;
    const int height = static_cast<int>(items.size()) + 2;
    if (items.empty() || height > rows || width > cols) return ERR;
    WINDOW* win = newwin(height, width, std::clamp(y, 0, rows - height), std::clamp(x, 0, cols - width));
    if (!win) return ERR;
    keypad(win, TRUE);
    const int count = static_cast<int>(items.size());
    int selected = 0;
    int chosen = ERR;
    while (true) {
        werase(win);
        box(win, 0, 0);
        for (int index = 0; index < count; ++index) {
            const std::string label = " " + items[index].label + std::string(width - 3 - display_width(items[index].label), ' ');
            if (index == selected) wattron(win, A_REVERSE);
            mvwaddstr(win, index + 1, 1, label.c_str());
            if (index == selected) wattroff(win, A_REVERSE);
        }
        wrefresh(win);
        const int ch = wgetch(win);
        if (ch == KEY_MOUSE) {
            int click_x = 0, click_y = 0;
            bool inside = false;
            if (!popup_click(win, click_x, click_y, inside)) continue;
            if (!inside) break;
            if (click_y < 1 || click_y > count) continue;
            chosen = items[click_y - 1].key;
            break;
        }
        if (ch == KEY_UP || ch == 'k') selected = (selected + count - 1) % count;
        else if (ch == KEY_DOWN || ch == 'j') selected = (selected + 1) % count;
        else if (ch == '\n' || ch == KEY_ENTER) {
            chosen = items[selected].key;
            break;
        } else if (ch == 27 || ch == '\t' || ch == 'q') break;
    }
    close_popup(win);
    return chosen;
}

std::optional<std::filesystem::path> choose_location() {
    struct Place {
        std::filesystem::path path;
        std::string name;
        DriveInfo drive;
    };
    std::vector<Place> places;
    const auto home = home_directory();
    std::error_code error;
    const auto current = std::filesystem::current_path(error);
    if (!home.empty()) places.push_back({home, std::string(text(Text::UserFolder)) + "  " + home.u8string(), {}});
    if (!error && current != home)
        places.push_back({current, std::string(text(Text::CurrentFolder)) + "  " + current.u8string(), {}});
    const int folders = static_cast<int>(places.size());
    int name_width = 0;
    for (auto& drive : ready_drives()) {
        std::string name = drive.root.u8string();
        if (!drive.label.empty()) name += "  " + drive.label;
        name_width = std::max(name_width, display_width(name));
        places.push_back({drive.root, std::move(name), std::move(drive)});
    }
    const int count = static_cast<int>(places.size());
    if (count == 0) return std::nullopt;

    int selected = 0, first = 0;
    keypad(stdscr, TRUE);
    wtimeout(stdscr, -1);
    while (true) {
        sync_terminal_size();
        int rows = 0, cols = 0;
        getmaxyx(stdscr, rows, cols);
        erase();
        box(stdscr, 0, 0);
        attron(A_BOLD);
        mvaddstr(0, 2, " TreeFiles ");
        mvaddnstr(2, 3, text(Text::StartTitle), std::max(0, cols - 5));
        attroff(A_BOLD);
        const int top = 4;
        // A blank row separates the folders from the drives.
        const auto line_of = [&](int index) { return index + (index >= folders && folders > 0 ? 1 : 0); };
        const int visible = std::max(1, rows - top - 3);
        first = std::clamp(first, std::max(0, line_of(selected) - visible + 1), line_of(selected));
        for (int index = 0; index < count; ++index) {
            const int row = top + line_of(index) - first;
            if (row < top || row >= top + visible) continue;
            const auto& place = places[index];
            if (index == selected) attron(A_REVERSE);
            mvaddstr(row, 3, utf8_prefix(" " + place.name + " ", static_cast<size_t>(std::max(1, cols - 5))).c_str());
            if (index == selected) attroff(A_REVERSE);
            if (place.drive.total == 0) continue;
            const std::string space = human_readable_size(place.drive.available) + " " + text(Text::FreeOf) + " " +
                                      human_readable_size(place.drive.total);
            const int bar_col = 3 + name_width + 4;
            const int bar_width = std::min(40, cols - bar_col - display_width(space) - 5);
            if (bar_width >= 5) {
                const double used = 1.0 - static_cast<double>(place.drive.available) / static_cast<double>(place.drive.total);
                const int filled = static_cast<int>(used * bar_width + 0.5);
                attron(COLOR_PAIR(2));
                for (int b = 0; b < filled; ++b) mvaddch(row, bar_col + b, ACS_CKBOARD);
                attroff(COLOR_PAIR(2));
                for (int b = filled; b < bar_width; ++b) mvaddch(row, bar_col + b, ACS_HLINE);
                mvaddstr(row, bar_col + bar_width + 2, space.c_str());
            } else if (bar_col + display_width(space) < cols - 1) {
                mvaddstr(row, bar_col, space.c_str());
            }
        }
        mvaddnstr(rows - 2, 3, text(Text::StartHint), std::max(0, cols - 5));
        refresh();

        const int ch = getch();
        if (ch == KEY_MOUSE) {
            const auto mouse = read_mouse();
            if (mouse.kind == MouseKind::wheel_up) selected = std::max(0, selected - 1);
            else if (mouse.kind == MouseKind::wheel_down) selected = std::min(count - 1, selected + 1);
            else if (mouse.kind == MouseKind::press)
                for (int index = 0; index < count; ++index)
                    if (mouse.y >= top && mouse.y < top + visible && mouse.y == top + line_of(index) - first)
                        return places[index].path;
        } else if (ch == KEY_UP || ch == 'k') selected = (selected + count - 1) % count;
        else if (ch == KEY_DOWN || ch == 'j') selected = (selected + 1) % count;
        else if (ch == '\n' || ch == KEY_ENTER) return places[selected].path;
        else if (ch == 27 || ch == 'q' || ch == 'Q') return std::nullopt;
    }
}

static std::vector<std::string> split_lines(const std::string& value) {
    std::vector<std::string> lines;
    for (size_t start = 0; start <= value.size();) {
        const size_t end = std::min(value.find('\n', start), value.size());
        lines.push_back(value.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

// Returns the chosen option, or the last one when the popup is dismissed.
static int option_popup(const std::string& message, const std::vector<const char*>& options) {
    const int option_count = static_cast<int>(options.size());
    // Start on the last option so that a stray Enter never confirms.
    int selected = option_count - 1;
    int rows, cols;
    getmaxyx(stdscr, rows, cols);
    if (rows < 7 || cols < 28) return selected;
    int longest = 0;
    for (const auto& line : split_lines(message)) longest = std::max(longest, static_cast<int>(line.size()));
    // Long names wrap: a window larger than the screen cannot be created.
    const int win_width = std::min(std::max(longest + 10, 28), cols);
    std::vector<std::string> lines;
    for (const auto& line : split_lines(message))
        for (auto& part : wrap_utf8(line, static_cast<size_t>(win_width - 4))) lines.push_back(std::move(part));
    if ((int)lines.size() > rows - 6) lines.resize(rows - 6);
    const int options_row = std::max(1, (int)lines.size()) + 3;
    const int win_height = options_row + 3;
    WINDOW* win = newwin(win_height, win_width, (rows - win_height) / 2, (cols - win_width) / 2);
    if (!win) return selected;
    keypad(win, TRUE);
    box(win, 0, 0);
    for (size_t line = 0; line < lines.size(); ++line)
        mvwaddstr(win, 2 + static_cast<int>(line), 2, lines[line].c_str());

    const int first_column = win_width / 2 - 5 * option_count + 2;
    bool open = true;
    while (open) {
        for (int i = 0; i < option_count; ++i) {
            if (i == selected) wattron(win, A_REVERSE);
            mvwaddstr(win, options_row, first_column + i * 10, options[i]);
            if (i == selected) wattroff(win, A_REVERSE);
        }
        wrefresh(win);

        const int ch = wgetch(win);
        if (ch == KEY_MOUSE) {
            int x = 0, y = 0;
            bool inside = false;
            if (!popup_click(win, x, y, inside) || !inside || y != options_row) continue;
            for (int i = 0; i < option_count; ++i) {
                const int column = first_column + i * 10;
                if (x >= column && x < column + display_width(options[i])) {
                    selected = i;
                    open = false;
                }
            }
        } else if (ch == KEY_LEFT || ch == 'h') {
            selected = (selected + option_count - 1) % option_count;
        } else if (ch == KEY_RIGHT || ch == 'l' || ch == '\t') {
            selected = (selected + 1) % option_count;
        } else if (ch == '\n' || ch == KEY_ENTER) {
            open = false;
        } else if (ch == 'y' || ch == 'Y') {
            selected = 0;
            open = false;
        } else if (ch == 'n' || ch == 'N' || ch == 27) {
            selected = option_count - 1;
            open = false;
        }
    }
    close_popup(win);
    return selected;
}

bool confirm_popup(const std::string& message) {
    return option_popup(message, {text(Text::Yes), text(Text::No)}) == 0;
}

void message_popup(const std::string& message) {
    (void)option_popup(message, {" OK "});
}

int show_help() {
    // Entries without a key name are headings; those without a key cannot be run.
    const std::vector<Shortcut> lines = {
        {"", text(Text::HelpMoving), ERR},
        {"↑ ↓", text(Text::MoveAction), ERR},
        {text(Text::KeyPages), text(Text::ScreenAction), ERR},
        {text(Text::KeyEnds), text(Text::EndsAction), ERR},
        {text(Text::KeyBackspace), text(Text::ParentAction), KEY_BACKSPACE},
        {"O", text(Text::ChangeRootAction), 'o'},
        {"D", text(Text::DrivesAction), 'd'},
        {"N", text(Text::NextPageAction), 'n'},
        {"P", text(Text::PreviousPageAction), 'p'},
        {"Q", text(Text::QuitAction), 'q'},
        {"", "", ERR},
        {"", text(Text::HelpItems), ERR},
        {text(Text::KeyEnter), text(view_context.target == FooterTarget::file ? Text::OpenAction
            : view_context.target == FooterTarget::page ? Text::MoreEntriesAction : Text::EnterAction), '\n'},
        {"→", text(Text::UnfoldAction), KEY_RIGHT},
        {"←", text(Text::FoldAction), KEY_LEFT},
        {text(Text::KeySpace), text(Text::OpenWithSystemAction), ' '},
        {"M", text(Text::MarkAction), 'm'},
        {text(Text::KeyDelete), text(Text::DeleteAction), KEY_DC},
        {"Tab", text(Text::MenuAction), '\t'},
        {"", "", ERR},
        {"", text(Text::HelpList), ERR},
        {"S", text(Text::SortAction), 's'},
        {"T", text(Text::ReverseAction), 't'},
        {"A", text(view_context.flat ? Text::TreeAction : Text::LargestAction), 'a'},
        {"/", text(Text::SearchAction), '/'},
        {"F", text(Text::ClearSearchAction), 'f'},
        {"R", text(Text::RefreshAction), 'r'},
        {"W", text(Text::WarningsAction), 'w'},
        {"B", text(Text::ColorAction), 'b'},
    };
    const std::string hint = text(Text::HelpHint);
    int key_width = 0, action_width = 0;
    for (const auto& line : lines) {
        key_width = std::max(key_width, display_width(line.key_name));
        action_width = std::max(action_width, display_width(line.action));
    }
    const int widest = key_width + 3 + action_width;

    int rows = 0, cols = 0;
    getmaxyx(stdscr, rows, cols);
    const int count = static_cast<int>(lines.size());
    // One column when it fits; otherwise two, split at the second heading.
    const bool two_columns = rows < count + 5 && cols >= 2 * widest + 7;
    const int split = two_columns ? 11 : count;
    const int content = two_columns ? count - split : count;
    const int visible = std::min(content, rows - 5);
    const int width = std::min(cols, std::max((two_columns ? 2 * widest + 3 : widest) + 4, display_width(hint) + 4));
    if (visible < 1 || width < widest + 4) return ERR;
    WINDOW* win = newwin(visible + 4, width, (rows - visible - 4) / 2, (cols - width) / 2);
    if (!win) return ERR;
    keypad(win, TRUE);

    int first = 0;
    int chosen = ERR;
    while (true) {
        werase(win);
        box(win, 0, 0);
        mvwaddstr(win, 0, 2, (" " + std::string(text(Text::HelpAction)) + " ").c_str());
        for (int index = 0; index < count; ++index) {
            const int row = (index < split ? index : index - split) - first;
            const int column = index < split ? 2 : widest + 5;
            if (row < 0 || row >= visible) continue;
            if (!lines[index].key_name.empty()) {
                draw_shortcut(win, row + 1, column, lines[index], key_width);
            } else {
                wattron(win, A_BOLD);
                mvwaddstr(win, row + 1, column, lines[index].action.c_str());
                wattroff(win, A_BOLD);
            }
        }
        mvwaddstr(win, visible + 2, 2, utf8_prefix(hint, static_cast<size_t>(width - 4)).c_str());
        wrefresh(win);

        wint_t character = 0;
        const int kind = wget_wch(win, &character);
        if (kind == ERR) continue;
        int input = static_cast<int>(character);
        if (kind == KEY_CODE_YES && input == KEY_MOUSE) {
            const auto mouse = read_mouse();
            if (mouse.kind == MouseKind::wheel_up) input = KEY_UP;
            else if (mouse.kind == MouseKind::wheel_down) input = KEY_DOWN;
            else if (mouse.kind == MouseKind::press) {
                if (!wenclose(win, mouse.y, mouse.x)) break;
                const int row = mouse.y - getbegy(win) - 1 + first;
                const int x = mouse.x - getbegx(win);
                const bool second = two_columns && x >= widest + 5;
                const int index = row + (second ? split : 0);
                const int column = second ? widest + 5 : 2;
                if (row < first || row >= first + visible || index >= (second ? count : split) ||
                    x < column || x >= column + widest || lines[index].key == ERR) continue;
                chosen = lines[index].key;
                break;
            } else continue;
        }
        if (input == KEY_UP) first = std::max(0, first - 1);
        else if (input == KEY_DOWN) first = std::min(content - visible, first + 1);
        else if (input == 27 || input == '?') break;
        else {
            if (input == KEY_ENTER) input = '\n';
            if (input == 8 || input == 127) input = KEY_BACKSPACE;
            if (input >= 'A' && input <= 'Z') input += 'a' - 'A';
            for (const auto& line : lines)
                if (line.key != ERR && line.key == input) chosen = input;
            if (chosen != ERR) break;
        }
    }
    close_popup(win);
    return chosen;
}

void show_scan_diagnostics(const ScanResult& result) {
    int rows = 0, cols = 0;
    getmaxyx(stdscr, rows, cols);
    if (rows < 7 || cols < 16 || result.diagnostics.empty()) return;

    std::vector<std::string> lines;
    lines.reserve(result.diagnostics.size());
    for (const auto& issue : result.diagnostics) {
        lines.push_back(issue.path.u8string() + " [" + issue.operation + "]: " + system_message(issue.error));
    }
    const int height = std::min(rows - 2, std::max(6, std::min(12, static_cast<int>(lines.size()) + 4)));
    const int width = std::min(cols - 2, 100);
    WINDOW* win = newwin(height, width, (rows - height) / 2, (cols - width) / 2);
    if (!win) return;
    keypad(win, TRUE);
    int first = 0;
    while (true) {
        werase(win);
        box(win, 0, 0);
        const std::string title = std::string(text(Text::ScanDiagnostics)) + " (" +
                                  std::to_string(lines.size()) + ")";
        mvwaddnstr(win, 0, 2, title.c_str(), width - 4);
        const int visible = height - 4;
        for (int line = 0; line < visible && first + line < static_cast<int>(lines.size()); ++line)
            mvwaddnstr(win, line + 1, 2, lines[first + line].c_str(), width - 4);
        const std::string hint = std::string(text(Text::PressAnyKey)) + " (Esc)";
        mvwaddnstr(win, height - 2, 2, hint.c_str(), width - 4);
        wrefresh(win);
        int input = wgetch(win);
        if (input == KEY_MOUSE) {
            const auto mouse = read_mouse();
            if (mouse.kind == MouseKind::wheel_up) input = KEY_UP;
            else if (mouse.kind == MouseKind::wheel_down) input = KEY_DOWN;
            else if (mouse.kind != MouseKind::press) continue;
        }
        if (input == KEY_UP || input == 'k') first = std::max(0, first - 1);
        else if (input == KEY_DOWN || input == 'j')
            first = std::min(std::max(0, static_cast<int>(lines.size()) - visible), first + 1);
        else break;
    }
    delwin(win);
    touchwin(stdscr);
    refresh();
}

static std::string wide_to_utf8(const std::wstring& value) {
    std::string encoded;
    for (size_t index = 0; index < value.size(); ++index) {
        std::uint32_t codepoint = static_cast<std::uint32_t>(value[index]);
#if WCHAR_MAX <= 0xffff
        if (codepoint >= 0xd800 && codepoint <= 0xdbff && index + 1 < value.size()) {
            const std::uint32_t low = static_cast<std::uint32_t>(value[index + 1]);
            if (low >= 0xdc00 && low <= 0xdfff) {
                codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
                ++index;
            } else {
                codepoint = 0xfffd;
            }
        } else if (codepoint >= 0xd800 && codepoint <= 0xdfff) {
            codepoint = 0xfffd;
        }
#else
        if (codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
            codepoint = 0xfffd;
#endif
        if (codepoint <= 0x7f) {
            encoded.push_back(static_cast<char>(codepoint));
        } else if (codepoint <= 0x7ff) {
            encoded.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
            encoded.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        } else if (codepoint <= 0xffff) {
            encoded.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
            encoded.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
            encoded.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        } else {
            encoded.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
            encoded.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
            encoded.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
            encoded.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        }
    }
    return encoded;
}

static std::wstring utf8_to_wide(const std::string& value) {
    std::wstring decoded;
    const auto append_codepoint = [&](std::uint32_t codepoint) {
#if WCHAR_MAX <= 0xffff
        if (codepoint > 0xffff) {
            codepoint -= 0x10000;
            decoded.push_back(static_cast<wchar_t>(0xd800 + (codepoint >> 10)));
            decoded.push_back(static_cast<wchar_t>(0xdc00 + (codepoint & 0x3ff)));
        } else {
            decoded.push_back(static_cast<wchar_t>(codepoint));
        }
#else
        decoded.push_back(static_cast<wchar_t>(codepoint));
#endif
    };
    for (size_t index = 0; index < value.size();) {
        const auto first = static_cast<unsigned char>(value[index]);
        std::uint32_t codepoint = 0xfffd;
        size_t length = 1;
        if (first < 0x80) codepoint = first;
        else if ((first & 0xe0) == 0xc0 && index + 1 < value.size()) {
            const auto second = static_cast<unsigned char>(value[index + 1]);
            if ((second & 0xc0) == 0x80) {
                codepoint = ((first & 0x1f) << 6) | (second & 0x3f);
                length = 2;
                if (codepoint < 0x80) codepoint = 0xfffd;
            }
        } else if ((first & 0xf0) == 0xe0 && index + 2 < value.size()) {
            const auto second = static_cast<unsigned char>(value[index + 1]);
            const auto third = static_cast<unsigned char>(value[index + 2]);
            if ((second & 0xc0) == 0x80 && (third & 0xc0) == 0x80) {
                codepoint = ((first & 0x0f) << 12) | ((second & 0x3f) << 6) | (third & 0x3f);
                length = 3;
                if (codepoint < 0x800 || (codepoint >= 0xd800 && codepoint <= 0xdfff))
                    codepoint = 0xfffd;
            }
        } else if ((first & 0xf8) == 0xf0 && index + 3 < value.size()) {
            const auto second = static_cast<unsigned char>(value[index + 1]);
            const auto third = static_cast<unsigned char>(value[index + 2]);
            const auto fourth = static_cast<unsigned char>(value[index + 3]);
            if ((second & 0xc0) == 0x80 && (third & 0xc0) == 0x80 && (fourth & 0xc0) == 0x80) {
                codepoint = ((first & 0x07) << 18) | ((second & 0x3f) << 12) |
                    ((third & 0x3f) << 6) | (fourth & 0x3f);
                length = 4;
                if (codepoint < 0x10000 || codepoint > 0x10ffff) codepoint = 0xfffd;
            }
        }
        append_codepoint(codepoint);
        index += length;
    }
    return decoded;
}

bool prompt_for_path(std::string& utf8_path, const std::filesystem::path& current_path) {
    int rows = 0, cols = 0;
    getmaxyx(stdscr, rows, cols);
    if (rows < 9 || cols < 30) return false;
    const int width = std::min(cols - 2, 82);
    const int visible = std::clamp(rows - 8, 1, 8);
    const int height = visible + 8;
    const int first_row = 5;
    const int hint_row = height - 2;
    const int field_width = width - 4;
    WINDOW* win = newwin(height, width, (rows - height) / 2, (cols - width) / 2);
    if (!win) return false;
    keypad(win, TRUE);
    PathSuggestions suggestions(current_path, home_directory());
    std::vector<std::string> options = suggestions.suggest({});
    std::wstring value;
    int selected = -1; // no suggestion chosen: Enter uses the typed text
    int first = 0;
    bool accepted = false;
    const std::string hint = text(Text::PathPromptHint);

    const auto complete = [&] {
        if (options.empty()) return;
        std::string completed = options[std::max(0, selected)];
        const char last = completed.back();
        const bool slash = wide_to_utf8(value).find('/') != std::string::npos;
        if (last != '/' && last != '\\')
            completed += slash ? '/' : static_cast<char>(std::filesystem::path::preferred_separator);
        value = utf8_to_wide(completed);
    };
    while (true) {
        werase(win);
        box(win, 0, 0);
        mvwaddnstr(win, 1, 2, text(Text::PathPrompt), field_width);
        mvwaddstr(win, hint_row, 2, utf8_prefix(hint, static_cast<size_t>(field_width)).c_str());
        const int count = static_cast<int>(options.size());
        if (selected >= 0) first = std::clamp(first, selected - visible + 1, selected);
        for (int line = 0; line < visible && first + line < count; ++line) {
            std::wstring option = utf8_to_wide(options[first + line]);
            // The end of a long path is what tells the options apart.
            if (option.size() > static_cast<size_t>(field_width - 2))
                option = L"\u2026" + option.substr(option.size() - static_cast<size_t>(field_width - 3));
            if (first + line == selected) wattron(win, A_REVERSE);
            mvwaddnwstr(win, first_row + line, 3, option.c_str(), field_width - 2);
            if (first + line == selected) wattroff(win, A_REVERSE);
        }
        if (first + visible < count)
            mvwaddstr(win, first_row + visible, 3, ("+" + std::to_string(count - first - visible)).c_str());
        const size_t start = value.size() >= static_cast<size_t>(field_width)
            ? value.size() - static_cast<size_t>(field_width - 1) : 0;
        if (start < value.size())
            mvwaddnwstr(win, 3, 2, value.data() + start, field_width);
        wmove(win, 3, 2 + static_cast<int>(value.size() - start));
        wrefresh(win);

        wint_t input = 0;
        const int kind = wget_wch(win, &input);
        if (kind == ERR) continue;
        const std::wstring previous = value;
        bool special = kind == KEY_CODE_YES;
        if (special && input == KEY_MOUSE) {
            const auto mouse = read_mouse();
            if (mouse.kind == MouseKind::wheel_up) input = KEY_UP;
            else if (mouse.kind == MouseKind::wheel_down) input = KEY_DOWN;
            else if (mouse.kind != MouseKind::press) continue;
            else {
                if (!wenclose(win, mouse.y, mouse.x)) break;
                const int x = mouse.x - getbegx(win), y = mouse.y - getbegy(win);
                const int index = first + y - first_row;
                const int segment = y == hint_row ? hint_segment(hint, x - 2) : -1;
                if (segment == 3) break;
                special = false;
                if (y >= first_row && y < first_row + visible && index < count) {
                    selected = index;
                    input = L'\n';
                } else if (segment == 0) input = L'\t';
                else if (segment == 2) input = L'\n';
                else continue;
            }
        }
        if ((special && input == KEY_BACKSPACE) || (!special && (input == 8 || input == 127))) {
            if (!value.empty()) {
                const wchar_t last = value.back();
                value.pop_back();
                if (last >= 0xdc00 && last <= 0xdfff && !value.empty() &&
                    value.back() >= 0xd800 && value.back() <= 0xdbff) value.pop_back();
            }
        } else if (special && input == KEY_UP) {
            selected = std::max(-1, selected - 1);
        } else if (special && input == KEY_DOWN) {
            selected = std::min(count - 1, selected + 1);
        } else if (!special && input == L'\t') {
            complete();
        } else if ((special && input == KEY_ENTER) || (!special && (input == L'\n' || input == L'\r'))) {
            utf8_path = wide_to_utf8(value);
            // An unfinished name goes to the best suggestion instead of failing.
            if (selected >= 0) utf8_path = options[selected];
            else if (!value.empty() && !options.empty() && !suggestions.names_directory(utf8_path))
                utf8_path = options.front();
            accepted = !utf8_path.empty();
            break;
        } else if (!special && input == 27) {
            break;
        } else if (!special && input >= 32 && value.size() < 512 &&
                   (std::iswprint(static_cast<wint_t>(input)) ||
                    (input >= 0xd800 && input <= 0xdfff))) {
            value.push_back(static_cast<wchar_t>(input));
        }
        if (value != previous) {
            options = suggestions.suggest(wide_to_utf8(value));
            selected = -1;
            first = 0;
        }
    }
    close_popup(win);
    return accepted;
}

bool prompt_for_filter(FilterOptions& filter) {
    int rows = 0, cols = 0;
    getmaxyx(stdscr, rows, cols);
    if (rows < 11 || cols < 30) return false;
    const int width = std::min(cols - 2, 82);
    const int height = 9;
    WINDOW* win = newwin(height, width, (rows - height) / 2, (cols - width) / 2);
    if (!win) return false;
    keypad(win, TRUE);
    std::wstring name = utf8_to_wide(filter.text);
    std::wstring extension = utf8_to_wide(filter.extension);
    std::wstring* fields[] = {&name, &extension};
    int active = 0;
    bool accepted = false;
    while (true) {
        werase(win);
        box(win, 0, 0);
        mvwaddnstr(win, 1, 2, text(Text::FilterNamePrompt), width - 4);
        mvwaddnstr(win, 4, 2, text(Text::FilterExtensionPrompt), width - 4);
        mvwaddnstr(win, 7, 2, text(Text::FilterHint), width - 4);
        const int field_width = width - 4;
        for (int field = 0; field < 2; ++field) {
            const auto& value = *fields[field];
            const int row = field == 0 ? 2 : 5;
            const size_t start = value.size() > static_cast<size_t>(field_width)
                ? value.size() - static_cast<size_t>(field_width) : 0;
            if (start < value.size())
                mvwaddnwstr(win, row, 2, value.data() + start, field_width);
            if (field == active)
                wattron(win, A_REVERSE);
            mvwaddch(win, row, 2 + std::min(field_width - 1,
                static_cast<int>(value.size() - start)), ' ');
            if (field == active)
                wattroff(win, A_REVERSE);
        }
        const auto& active_value = *fields[active];
        const int active_row = active == 0 ? 2 : 5;
        const size_t active_start = active_value.size() > static_cast<size_t>(field_width)
            ? active_value.size() - static_cast<size_t>(field_width) : 0;
        wmove(win, active_row, 2 + static_cast<int>(std::min(active_value.size() - active_start,
                                                              static_cast<size_t>(field_width - 1))));
        wrefresh(win);

        wint_t input = 0;
        const int kind = wget_wch(win, &input);
        if (kind == ERR) continue;
        if (kind == KEY_CODE_YES && input == KEY_MOUSE) {
            int x = 0, y = 0;
            bool inside = false;
            if (!popup_click(win, x, y, inside)) continue;
            const int segment = y == 7 ? hint_segment(text(Text::FilterHint), x - 2) : -1;
            if (!inside || segment == 2) break;
            if (segment == 0) active = 1 - active;
            else if (y == 1 || y == 2) active = 0;
            else if (y == 4 || y == 5) active = 1;
            if (segment != 1) continue;
            input = L'\n';
        }
        if (kind == OK && input == 27) break;
        if (kind == OK && input == L'\t') {
            active = 1 - active;
            continue;
        }
        auto& value = *fields[active];
        if ((kind == KEY_CODE_YES && input == KEY_BACKSPACE) || input == 8 || input == 127) {
            if (!value.empty()) {
                const wchar_t last = value.back();
                value.pop_back();
                if (last >= 0xdc00 && last <= 0xdfff && !value.empty() &&
                    value.back() >= 0xd800 && value.back() <= 0xdbff) value.pop_back();
            }
        } else if ((kind == KEY_CODE_YES && input == KEY_ENTER) || input == L'\n' || input == L'\r') {
            accepted = true;
            break;
        } else if (kind == OK && input >= 32 && value.size() < 512 &&
                   (std::iswprint(static_cast<wint_t>(input)) ||
                    (input >= 0xd800 && input <= 0xdfff))) {
            value.push_back(static_cast<wchar_t>(input));
        }
    }
    if (accepted) {
        filter.text = wide_to_utf8(name);
        filter.extension = wide_to_utf8(extension);
    }
    delwin(win);
    touchwin(stdscr);
    refresh();
    return accepted;
}

static short curses_color(int index) {
    // PDCurses and ncurses assign different numeric values to the same colors.
    static constexpr std::array<short, 8> colors{
        COLOR_BLACK, COLOR_RED, COLOR_GREEN, COLOR_YELLOW,
        COLOR_BLUE, COLOR_MAGENTA, COLOR_CYAN, COLOR_WHITE
    };
    return colors.at(static_cast<size_t>(index));
}

void set_bar_colors(int foreground, int background) {
    init_pair(2, curses_color(foreground), curses_color(background));
}

// Lets the user try colors for one part of the bars. `color` follows the keyboard
// and the pointer; `other` is the part that stays the same. False when cancelled.
static bool choose_color(WINDOW* win, const char* title, int& color, int other, bool choosing_background) {
    constexpr short first_swatch_pair = 3;
    const std::array<const char*, 8> color_names = {
        text(Text::Black), text(Text::Red), text(Text::Green), text(Text::Yellow),
        text(Text::Blue), text(Text::Magenta), text(Text::Cyan), text(Text::White)
    };
    const int count = static_cast<int>(color_names.size());
    const int first_row = 3;
    const int sample_row = first_row + count + 1;
    const int height = getmaxy(win), width = getmaxx(win);
    int previewed = -1;
    int pointer_x = -1, pointer_y = -1;
    (void)pointer_position(pointer_x, pointer_y);
    while (true) {
        if (color != previewed) {
            // Changing the pair also recolors the bars already on screen.
            if (choosing_background) set_bar_colors(other, color);
            else set_bar_colors(color, other);
            previewed = color;
            werase(win);
            box(win, 0, 0);
            mvwaddstr(win, 1, 2, title);
            for (int i = 0; i < count; ++i) {
                const auto pair = static_cast<short>(first_swatch_pair + i);
                init_pair(pair, COLOR_WHITE, curses_color(i));
                wattron(win, COLOR_PAIR(pair));
                mvwaddstr(win, first_row + i, 3, "   ");
                wattroff(win, COLOR_PAIR(pair));
                if (i == color) wattron(win, A_REVERSE);
                mvwaddstr(win, first_row + i, 7, (" " + std::string(color_names[i]) + " ").c_str());
                if (i == color) wattroff(win, A_REVERSE);
            }
            if (height > sample_row + 3) {
                wattron(win, COLOR_PAIR(2));
                for (int x = 3; x < width - 3; ++x) mvwaddch(win, sample_row, x, ACS_CKBOARD);
                mvwaddstr(win, sample_row, 3, text(Text::ColorSample));
                wattroff(win, COLOR_PAIR(2));
                mvwaddstr(win, sample_row + 2, 2, text(Text::ColorHint));
            }
            wrefresh(win);
        }

        const int input = wgetch(win);
        if (input == KEY_MOUSE || input == ERR) {
            MouseInput mouse;
            if (input == KEY_MOUSE) {
                mouse = read_mouse();
            } else {
                if (!pointer_position(mouse.x, mouse.y) || (mouse.x == pointer_x && mouse.y == pointer_y)) continue;
                pointer_x = mouse.x;
                pointer_y = mouse.y;
                mouse.kind = MouseKind::move;
            }
            const bool press = mouse.kind == MouseKind::press;
            if (!press && mouse.kind != MouseKind::move) continue;
            const bool inside = wenclose(win, mouse.y, mouse.x);
            if (press && !inside) return false;
            const int row = mouse.y - getbegy(win) - first_row;
            if (!inside || row < 0 || row >= count) continue;
            color = row;
            if (press) return true;
        }
        else if ((input == KEY_UP || input == 'k') && color > 0) color--;
        else if ((input == KEY_DOWN || input == 'j') && color < count - 1) color++;
        else if (input == '\n' || input == KEY_ENTER) return true;
        else if (input == 27) return false;
    }
}

std::pair<int, int> bar_color_selection_popup(int foreground, int background) {
    int rows, cols;
    getmaxyx(stdscr, rows, cols);
    // Short terminals keep the colors and leave out the sample.
    const int win_height = rows >= 16 ? 16 : 12, win_width = 32;
    if (rows < win_height || cols < win_width) return {-1, -1};
    WINDOW* win = newwin(win_height, win_width, (rows - win_height) / 2, (cols - win_width) / 2);
    if (!win) return {-1, -1};
    keypad(win, TRUE);
    wtimeout(win, 50);
    int chosen_fg = foreground, chosen_bg = background;
    const bool chosen =
        choose_color(win, text(Text::BackgroundColor), chosen_bg, foreground, true) &&
        choose_color(win, text(Text::ForegroundColor), chosen_fg, chosen_bg, false);
    if (!chosen) set_bar_colors(foreground, background);
    close_popup(win);
    if (!chosen) return {-1, -1};
    return {chosen_fg, chosen_bg};
}

std::string format_scan_time(double ms) {
    if (ms < 1000.0) {
        return std::to_string((int)ms) + " ms";
    } else {
        double secs = ms / 1000.0;
        if (secs < 60.0) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.2f s", secs);
            return std::string(buf);
        } else {
            int min = (int)(secs / 60.0);
            double rem_secs = secs - min * 60.0;
            char buf[32];
            snprintf(buf, sizeof(buf), "%dm %ds", min, (int)rem_secs);
            return std::string(buf);
        }
    }
}
