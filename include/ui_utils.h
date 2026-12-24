#pragma once
#include <curses.h>
#include <vector>
#include <string>
#include "file_utils.h"

void draw_terminal_border();
// Adopts a new terminal size after the user resizes the window.
void sync_terminal_size();
void draw_header(int cols, const std::filesystem::path& current_path, int page, int total_pages,
                 SortOptions sort = {}, const FilterOptions& filter = {}, size_t matching_files = 0);
void draw_footer(int rows, int cols, int selected, int total_entries, double last_scan_ms,
                 bool scan_has_warnings = false, const FilterOptions& filter = {},
                 size_t matching_files = 0);
int footer_height(int cols);
void draw_scan_status(int row, int cols, const std::string& status);
void print_directory_entries(const std::vector<EntryInfo>& entries, int selected, int scroll_offset, int visible_rows, int total_entries, int start_row = 1, int start_col = 2);
bool confirm_popup(const std::string& message);
void show_scan_diagnostics(const ScanResult& result);
bool prompt_for_path(std::string& utf8_path);
bool prompt_for_filter(FilterOptions& filter);
std::pair<int, int> bar_color_selection_popup(int foreground, int background);
std::string format_scan_time(double ms);
