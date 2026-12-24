#pragma once
#include <curses.h>
#include <vector>
#include <string>
#include "file_utils.h"

// What the footer offers depends on the selected row and the state of the list.
enum class FooterTarget { none, directory, file, page };
void set_footer_context(FooterTarget target, bool filtered, bool warnings);
// Lists every shortcut and returns the key of the chosen one, or ERR.
int show_help();

enum class MouseKind { other, press, release, move, wheel_up, wheel_down };
struct MouseInput {
    MouseKind kind = MouseKind::other;
    int x = -1;
    int y = -1;
    bool double_click = false;
};
void enable_mouse();
// Reads the event announced by KEY_MOUSE.
MouseInput read_mouse();
// Key assigned to the header or footer text under the pointer, or ERR.
int key_at(int x, int y);

void draw_terminal_border();
// Adopts a new terminal size after the user resizes the window.
void sync_terminal_size();
void draw_header(int cols, const std::filesystem::path& current_path, int page, int total_pages,
                 SortOptions sort = {}, const FilterOptions& filter = {}, size_t matching_files = 0);
void draw_footer(int rows, int cols, int selected, int total_entries, double last_scan_ms,
                 bool scan_has_warnings = false, const FilterOptions& filter = {},
                 size_t matching_files = 0);
int footer_height();
void draw_scan_status(int row, int cols, const std::string& status);
void print_directory_entries(const std::vector<EntryInfo>& entries, int selected, int scroll_offset, int visible_rows, int total_entries, int start_row = 1, int start_col = 2);
bool confirm_popup(const std::string& message);
void message_popup(const std::string& message);
void show_scan_diagnostics(const ScanResult& result);
// Suggests folders below `current_path` while typing.
bool prompt_for_path(std::string& utf8_path, const std::filesystem::path& current_path);
bool prompt_for_filter(FilterOptions& filter);
void set_bar_colors(int foreground, int background);
// Previews every color on the list while choosing; cancelling restores the current ones.
std::pair<int, int> bar_color_selection_popup(int foreground, int background);
std::string format_scan_time(double ms);
