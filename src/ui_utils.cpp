#include <string>
#include <cstring>
#include <vector>
#include "ui_utils.h"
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
    } else if (event.bstate & BUTTON1_RELEASED) input.kind = MouseKind::release;
    // PDCurses reports movement without any button flag.
    else if (event.bstate == 0 || (event.bstate & REPORT_MOUSE_POSITION)) input.kind = MouseKind::move;
    return input;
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

struct FooterSection {
    Text name;
    std::vector<Text> bindings;
};

static const FooterSection sections[] = {
    {Text::Navigation, {Text::MoveBinding, Text::PageBinding, Text::EnterDirectoryBinding, Text::ParentDirectoryBinding}},
    {Text::Actions, {Text::ExpandBinding, Text::OpenBinding, Text::DeleteBinding, Text::ChangeRootBinding}},
    {Text::System, {Text::ColorBinding, Text::SortBinding, Text::FilterBinding, Text::CancelScanBinding, Text::WarningsBinding, Text::RefreshBinding, Text::QuitBinding, Text::LessBinding}},
};

static bool footer_all_shortcuts = false;
static bool footer_warnings = false;

void set_footer_mode(bool all_shortcuts, bool show_warnings) {
    footer_all_shortcuts = all_shortcuts;
    footer_warnings = show_warnings;
}

struct FooterItem {
    int line;
    int column;
    std::string label;
    bool heading;
};

// Places headings and "[key] action" labels without splitting any of them.
static std::vector<FooterItem> layout_footer(int cols, int& lines) {
    std::vector<FooterItem> items;
    lines = 0;
    if (!footer_all_shortcuts) {
        int column = 2;
        const auto add = [&](const std::string& label) {
            const int width = display_width(label);
            if (column + width > cols - 2 && column > 2) {
                ++lines;
                column = 2;
            }
            items.push_back({lines, column, label, false});
            column += width + 1;
        };
        const std::string sort = text(Text::SortBinding);
        const std::string filter = text(Text::FilterBinding);
        add(text(Text::EnterDirectoryBinding));
        add(text(Text::ParentDirectoryBinding));
        add(text(Text::OpenBinding));
        add(text(Text::DeleteBinding));
        add(sort.substr(0, sort.find(" [")));
        add(filter.substr(0, filter.find(" [")));
        if (footer_warnings) add(text(Text::WarningsBinding));
        add(text(Text::QuitBinding));
        add(text(Text::MoreBinding));
        ++lines;
        return items;
    }
    for (const auto& section : sections) {
        const std::string heading = std::string(text(section.name)) + ": ";
        items.push_back({lines, 2, heading, true});
        int column = 2 + display_width(heading);
        for (const Text binding : section.bindings) {
            // One binding text may hold several labels, such as "[S] sort [T] order".
            std::string rest = text(binding);
            while (!rest.empty()) {
                const size_t next = rest.find(" [");
                const std::string label = rest.substr(0, next);
                rest = next == std::string::npos ? std::string() : rest.substr(next + 1);
                const int width = display_width(label);
                if (column + width > cols - 2 && column > 4) {
                    ++lines;
                    column = 4;
                }
                items.push_back({lines, column, label, false});
                column += width + 1;
            }
        }
        ++lines;
    }
    return items;
}

static int binding_key(const std::string& name) {
    if (name == "Enter") return '\n';
    if (name == "Bksp") return KEY_BACKSPACE;
    if (name == "Spc") return ' ';
    if (name == "Del") return KEY_DC;
    if (name == "Esc") return 27;
    if (name.size() == 1) return name[0] >= 'A' && name[0] <= 'Z' ? name[0] - 'A' + 'a' : name[0];
    return ERR;
}

// "[N/P] page" gets one target per key; the rest of the label triggers the first
// key, or the expand toggle where it is offered.
static void add_binding_hotspots(int row, int column, const std::string& label) {
    const size_t close = label.find(']', 2);
    if (label.empty() || label[0] != '[' || close == std::string::npos) return;
    const std::string keys = label.substr(1, close - 1);
    int label_key = ERR;
    size_t start = 0;
    while (start < keys.size()) {
        size_t end = keys.find('/', start + 1);
        if (end == std::string::npos) end = keys.size();
        const int key = binding_key(keys.substr(start, end - start));
        if (label_key == ERR || key == 'e') label_key = key;
        if (key != ERR)
            hotspots.push_back({row, column + 1 + static_cast<int>(start),
                                column + 1 + static_cast<int>(end), key});
        start = end + 1;
    }
    if (label_key != ERR) hotspots.push_back({row, column, column + display_width(label), label_key});
}

int footer_height(int cols) {
    int lines = 0;
    (void)layout_footer(cols, lines);
    return lines + 2; // content + separator + bottom
}

void draw_scan_status(int row, int cols, const std::string& status) {
    if (row < 0 || cols < 4) return;
    move(row, 0);
    clrtoeol();
    const std::string clipped = utf8_prefix(status, static_cast<size_t>(cols - 2));
    if (!clipped.empty()) mvaddnstr(row, 1, clipped.c_str(), static_cast<int>(clipped.size()));
    const std::string cancel = text(Text::CancelScanBinding);
    const size_t position = clipped.find(cancel);
    if (position != std::string::npos)
        add_binding_hotspots(row, 1 + display_width(clipped.substr(0, position)), cancel);
}

void draw_footer(int rows, int cols, int selected, int total_entries, double last_scan_ms,
                 bool scan_has_warnings, const FilterOptions& filter, size_t matching_files) {
    int content_lines = 0;
    const auto items = layout_footer(cols, content_lines);
    int footer_start = rows - 2 - content_lines;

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

    for (int line = 0; line < content_lines; ++line) {
        mvaddch(footer_start + 1 + line, 0, ACS_VLINE);
        mvaddch(footer_start + 1 + line, cols - 1, ACS_VLINE);
    }
    for (const auto& item : items) {
        const int row = footer_start + 1 + item.line;
        if (item.heading) attron(A_BOLD);
        mvaddstr(row, item.column, item.label.c_str());
        if (item.heading) attroff(A_BOLD);
        else add_binding_hotspots(row, item.column, item.label);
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

void print_directory_entries(const std::vector<EntryInfo>& entries, int selected, int scroll_offset, int visible_rows, int total_entries, int start_row, int start_col) {
    if (entries.empty()) return;

    int cols = getmaxx(stdscr);
    int content_cols = cols - 2;

    std::vector<std::uintmax_t> parent_sizes(entries.size(), 0);
    for (size_t i = 0; i < entries.size(); ++i) {
        int my_depth = entries[i].depth;
        if (my_depth == 0) {
            for (const auto& e : entries) {
                if (e.depth == 0) parent_sizes[i] += e.size;
            }
        } else {
            for (int j = i - 1; j >= 0; --j) {
                if (entries[j].depth == my_depth - 1) {
                    for (size_t k = j + 1; k < entries.size() && entries[k].depth >= my_depth; ++k) {
                        if (entries[k].depth == my_depth)
                            parent_sizes[i] += entries[k].size;
                        if (entries[k].depth < my_depth) break;
                    }
                    break;
                }
            }
        }
        if (parent_sizes[i] == 0) parent_sizes[i] = 1;
    }

    // Scrollbar thumb position
    int thumb_pos = start_row;
    int thumb_size = 1;
    if (total_entries > visible_rows) {
        thumb_size = std::max(1, visible_rows * visible_rows / total_entries);
        thumb_pos = start_row + (scroll_offset * (visible_rows - thumb_size)) / std::max(1, total_entries - visible_rows);
    }

    for (int i = 0; i < visible_rows; ++i) {
        int idx = scroll_offset + i;
        int bar_row = start_row + i;

        // Left border
        mvaddch(bar_row, 0, ACS_VLINE);

        // Right border / scrollbar
        if (total_entries > visible_rows) {
            if (bar_row >= thumb_pos && bar_row < thumb_pos + thumb_size) {
                mvaddch(bar_row, cols - 1, ACS_CKBOARD);
            } else {
                mvaddch(bar_row, cols - 1, ACS_VLINE);
            }
        } else {
            mvaddch(bar_row, cols - 1, ACS_VLINE);
        }

        if (idx >= (int)entries.size()) continue;
        const auto& e = entries[idx];

        bool is_nav = (e.type == "[RESTO_NEXT]" || e.type == "[RESTO_PREV]");
        bool is_dir = (e.type == "[DIR] ");

        std::string tree_prefix = build_tree_prefix(entries, idx);
        // The last dash of a directory shows its state and is where a click toggles it.
        if (is_dir) tree_prefix.replace(tree_prefix.size() - 4, 3, e.expanded ? "\u25be" : "\u25b8");
        // Display width: tree chars are 1 column each, spaces are 1 column
        // Prefix: [1-char-bar + 4 spaces]*depth + [1-char-branch + 3 dashes + 1 space]
        int indent_width = 5 * (e.depth + 1);
        int bar_col = start_col + indent_width;

        // Draw tree prefix
        attron(COLOR_PAIR(1));
        mvaddstr(bar_row, start_col, tree_prefix.c_str());
        attroff(COLOR_PAIR(1));

        if (is_nav) {
            if (idx == selected) attron(A_REVERSE);
            attron(A_BOLD);
            mvaddstr(bar_row, bar_col, e.name.c_str());
            attroff(A_BOLD);
            if (idx == selected) attroff(A_REVERSE);
        } else {
            double percent = e.size_status == SizeStatus::unavailable
                ? 0.0 : std::min(1.0, (double)e.size / parent_sizes[idx]);
            int bar_width = std::max(1, (int)((content_cols - start_col - indent_width) * percent));

            attron(COLOR_PAIR(2));
            for (int b = 0; b < bar_width; ++b) {
                mvaddch(bar_row, bar_col + b, ACS_CKBOARD);
            }
            attroff(COLOR_PAIR(2));

            std::string size_str = e.size_status == SizeStatus::unavailable
                ? text(Text::SizeUnavailable) : human_readable_size(e.size);
            if (e.size_status == SizeStatus::partial) size_str += " (" + std::string(text(Text::SizePartial)) + ")";
            std::string name_str = e.name;
            if (is_dir) name_str += "/";
            if (e.type == "[LINK]") name_str += " @";
            std::string entry_text = name_str + "  " + size_str;

            if (idx == selected) attron(A_REVERSE);
            int col = bar_col;
            for (size_t c = 0; c < entry_text.size() && col < cols - 2;) {
                // Send a complete UTF-8 character to either curses backend.
                size_t next = c + 1;
                while (next < entry_text.size() &&
                       (static_cast<unsigned char>(entry_text[next]) & 0xc0) == 0x80)
                    ++next;
                int pair = (col - bar_col < bar_width) ? 2 : 1;
                attron(COLOR_PAIR(pair));
                mvaddnstr(bar_row, col, entry_text.c_str() + c, static_cast<int>(next - c));
                attroff(COLOR_PAIR(pair));
                int next_col = getcurx(stdscr);
                if (next_col < col) break;
                col = next_col;
                c = next;
            }
            if (idx == selected) attroff(A_REVERSE);
        }
    }
}

// Returns the chosen option, or the last one when the popup is dismissed.
static int option_popup(const std::string& message, const std::vector<const char*>& options) {
    const int option_count = static_cast<int>(options.size());
    // Start on the last option so that a stray Enter never confirms.
    int selected = option_count - 1;
    int rows, cols;
    getmaxyx(stdscr, rows, cols);
    if (rows < 7 || cols < 28) return selected;
    // Long names wrap: a window larger than the screen cannot be created.
    const int win_width = std::min(std::max((int)message.size() + 10, 28), cols);
    auto lines = wrap_utf8(message, static_cast<size_t>(win_width - 4));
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

bool prompt_for_path(std::string& utf8_path) {
    int rows = 0, cols = 0;
    getmaxyx(stdscr, rows, cols);
    if (rows < 9 || cols < 30) return false;
    const int width = std::min(cols - 2, 82);
    const int height = 7;
    WINDOW* win = newwin(height, width, (rows - height) / 2, (cols - width) / 2);
    if (!win) return false;
    keypad(win, TRUE);
    std::wstring value;
    bool accepted = false;
    while (true) {
        werase(win);
        box(win, 0, 0);
        mvwaddnstr(win, 1, 2, text(Text::PathPrompt), width - 4);
        mvwaddnstr(win, 5, 2, text(Text::PathPromptHint), width - 4);
        const int field_width = width - 4;
        const size_t start = value.size() > static_cast<size_t>(field_width)
            ? value.size() - static_cast<size_t>(field_width) : 0;
        if (start < value.size())
            mvwaddnwstr(win, 3, 2, value.data() + start, field_width);
        wmove(win, 3, 2 + static_cast<int>(std::min(value.size() - start,
                                                    static_cast<size_t>(field_width - 1))));
        wrefresh(win);

        wint_t input = 0;
        const int kind = wget_wch(win, &input);
        if (kind == ERR) continue;
        if (kind == KEY_CODE_YES && input == KEY_MOUSE) {
            int x = 0, y = 0;
            bool inside = false;
            if (!popup_click(win, x, y, inside)) continue;
            const int segment = y == 5 ? hint_segment(text(Text::PathPromptHint), x - 2) : -1;
            if (!inside || segment == 1) break;
            if (segment != 0) continue;
            input = L'\n';
        }
        if ((kind == KEY_CODE_YES && input == KEY_BACKSPACE) || input == 8 || input == 127) {
            if (!value.empty()) {
                const wchar_t last = value.back();
                value.pop_back();
                if (last >= 0xdc00 && last <= 0xdfff && !value.empty() &&
                    value.back() >= 0xd800 && value.back() <= 0xdbff) value.pop_back();
            }
        } else if ((kind == KEY_CODE_YES && input == KEY_ENTER) || input == L'\n' || input == L'\r') {
            accepted = !value.empty();
            break;
        } else if (kind == OK && input == 27) {
            break;
        } else if (kind == OK && input >= 32 && value.size() < 512 &&
                   (std::iswprint(static_cast<wint_t>(input)) ||
                    (input >= 0xd800 && input <= 0xdfff))) {
            value.push_back(static_cast<wchar_t>(input));
        }
    }

    if (accepted) {
        utf8_path = wide_to_utf8(value);
    }
    delwin(win);
    touchwin(stdscr);
    refresh();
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

// Returns the chosen color index, or -1 when cancelled.
static int choose_color(WINDOW* win, const char* title, int selected) {
    const std::array<const char*, 8> color_names = {
        text(Text::Black), text(Text::Red), text(Text::Green), text(Text::Yellow),
        text(Text::Blue), text(Text::Magenta), text(Text::Cyan), text(Text::White)
    };
    const int count = static_cast<int>(color_names.size());
    werase(win);
    box(win, 0, 0);
    mvwaddstr(win, 1, 2, title);
    while (true) {
        for (int i = 0; i < count; ++i) {
            if (i == selected) wattron(win, A_REVERSE);
            mvwaddstr(win, 3 + i, 4, color_names[i]);
            if (i == selected) wattroff(win, A_REVERSE);
        }
        wrefresh(win);
        const int ch = wgetch(win);
        if (ch == KEY_MOUSE) {
            int x = 0, y = 0;
            bool inside = false;
            if (!popup_click(win, x, y, inside)) continue;
            if (!inside) return -1;
            if (y >= 3 && y < 3 + count) return y - 3;
        }
        else if ((ch == KEY_UP || ch == 'k') && selected > 0) selected--;
        else if ((ch == KEY_DOWN || ch == 'j') && selected < count - 1) selected++;
        else if (ch == '\n' || ch == KEY_ENTER) return selected;
        else if (ch == 27) return -1;
    }
}

std::pair<int, int> bar_color_selection_popup(int foreground, int background) {
    int rows, cols;
    getmaxyx(stdscr, rows, cols);
    const int win_height = 12, win_width = 28;
    if (rows < win_height || cols < win_width) return {-1, -1};
    WINDOW* win = newwin(win_height, win_width, (rows - win_height) / 2, (cols - win_width) / 2);
    if (!win) return {-1, -1};
    keypad(win, TRUE);
    const int selected_bg = choose_color(win, text(Text::BackgroundColor), background);
    const int selected_fg = selected_bg < 0 ? -1
        : choose_color(win, text(Text::ForegroundColor), foreground);
    close_popup(win);
    if (selected_fg < 0) return {-1, -1};
    return {selected_fg, selected_bg};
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
