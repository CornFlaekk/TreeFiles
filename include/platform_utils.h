#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

class ConsoleEncoding {
public:
    ConsoleEncoding();
    ~ConsoleEncoding();
    ConsoleEncoding(const ConsoleEncoding&) = delete;
    ConsoleEncoding& operator=(const ConsoleEncoding&) = delete;
private:
    unsigned int input_code_page = 0;
    unsigned int output_code_page = 0;
};

std::vector<std::string> command_line_arguments(int argc, char* argv[]);
std::filesystem::path home_directory();
std::filesystem::path configuration_file();
bool replace_file(const std::filesystem::path& source, const std::filesystem::path& target, std::string& error);
bool open_path(const std::filesystem::path& path, std::string& error);
// Shows an item selected in the file manager; elsewhere opens its folder.
bool reveal_path(const std::filesystem::path& path, std::string& error);
bool copy_to_clipboard(const std::string& value);
// Local date and time, such as 2026-01-31 18:05.
std::string format_modified(std::filesystem::file_time_type modified);
bool is_directory_link(const std::filesystem::path& path);

enum class DirectoryRecordKind { file, directory, link, other };
struct DirectoryRecord {
    std::filesystem::path name;
    DirectoryRecordKind kind = DirectoryRecordKind::file;
    std::uintmax_t size = 0;
    std::optional<std::filesystem::file_time_type> modified;
    std::error_code error; // set when the entry itself could not be read
};

// Drive roots on Windows, such as C:\; empty elsewhere.
std::vector<std::filesystem::path> drive_roots();
struct DriveInfo {
    std::filesystem::path root;
    std::string label;
    std::uintmax_t total = 0;
    std::uintmax_t available = 0;
};
// Drives that can be read now, with their space.
std::vector<DriveInfo> ready_drives();
// Position of `needle` in `value`, or npos. Ignores case, and accents on Windows.
size_t find_name_text(const std::string& value, const std::string& needle);

// Lists one directory. On error, `records` keeps what was read and `opened` tells
// whether the directory could be opened at all. Safe to call from several threads.
std::error_code list_directory(const std::filesystem::path& path,
                               std::vector<DirectoryRecord>& records, bool& opened);

enum class TrashResult { moved, unavailable, failed };
// False where only permanent deletion is implemented.
bool has_trash();
// Moves one item to the Recycle Bin. Never deletes permanently: `unavailable` means
// the system would have done so and the item was left in place.
TrashResult move_to_trash(const std::filesystem::path& path, std::string& error);

// Permanently deletes a file, link or directory tree without following any link:
// std::filesystem::remove_all() can empty the target of a Windows junction.
std::error_code remove_permanently(const std::filesystem::path& path);

// Error text in UTF-8; the standard library returns the ANSI code page on Windows.
std::string system_message(const std::error_code& error);
