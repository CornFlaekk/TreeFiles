#pragma once
#include <cstdint>
#include <filesystem>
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
bool is_directory_link(const std::filesystem::path& path);

enum class DirectoryRecordKind { file, directory, link };
struct DirectoryRecord {
    std::filesystem::path name;
    DirectoryRecordKind kind = DirectoryRecordKind::file;
    std::uintmax_t size = 0;
};

// True when list_directory() can return types and sizes without opening each entry.
bool has_fast_directory_listing();
// Lists one directory. On error, `records` keeps what was read and `opened` tells
// whether the directory could be opened at all. Safe to call from several threads.
std::error_code list_directory(const std::filesystem::path& path,
                               std::vector<DirectoryRecord>& records, bool& opened);
