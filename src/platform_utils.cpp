#include "platform_utils.h"
#include "localization.h"
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <winioctl.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
extern char** environ;
#endif

ConsoleEncoding::ConsoleEncoding() {
#ifdef _WIN32
    input_code_page = GetConsoleCP();
    output_code_page = GetConsoleOutputCP();
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
#endif
}

ConsoleEncoding::~ConsoleEncoding() {
#ifdef _WIN32
    if (input_code_page) SetConsoleCP(input_code_page);
    if (output_code_page) SetConsoleOutputCP(output_code_page);
#endif
}

std::vector<std::string> command_line_arguments(int argc, char* argv[]) {
    std::vector<std::string> arguments;
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    auto wide_arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wide_arguments) throw std::runtime_error("Cannot read command-line arguments.");
    for (int i = 1; i < count; ++i)
        arguments.push_back(std::filesystem::path(wide_arguments[i]).u8string());
    LocalFree(wide_arguments);
#else
    for (int i = 1; i < argc; ++i) arguments.emplace_back(argv[i]);
#endif
    return arguments;
}

std::filesystem::path home_directory() {
#ifdef _WIN32
    const wchar_t* home = _wgetenv(L"USERPROFILE");
    return home ? std::filesystem::path(home) : std::filesystem::path();
#else
    const char* home = std::getenv("HOME");
    return home ? std::filesystem::path(home) : std::filesystem::path();
#endif
}

std::filesystem::path configuration_file() {
#ifdef _WIN32
    const wchar_t* override_path = _wgetenv(L"TREEFILES_CONFIG");
    if (override_path && *override_path) return std::filesystem::path(override_path);
    const wchar_t* local_app_data = _wgetenv(L"LOCALAPPDATA");
    if (local_app_data && *local_app_data) return std::filesystem::path(local_app_data) / "TreeFiles" / "config.ini";
    const auto home = home_directory();
    return home.empty() ? std::filesystem::path{} : home / "AppData" / "Local" / "TreeFiles" / "config.ini";
#else
    const char* override_path = std::getenv("TREEFILES_CONFIG");
    if (override_path && *override_path) return std::filesystem::u8path(override_path);
    const char* xdg_config = std::getenv("XDG_CONFIG_HOME");
    if (xdg_config && *xdg_config && std::filesystem::path(xdg_config).is_absolute())
        return std::filesystem::u8path(xdg_config) / "treefiles" / "config.ini";
    const auto home = home_directory();
    return home.empty() ? std::filesystem::path{} : home / ".config" / "treefiles" / "config.ini";
#endif
}

bool replace_file(const std::filesystem::path& source, const std::filesystem::path& target, std::string& error) {
#ifdef _WIN32
    if (!MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "Windows error " + std::to_string(GetLastError());
        return false;
    }
#else
    std::error_code ec;
    std::filesystem::rename(source, target, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
#endif
    return true;
}

bool open_path(const std::filesystem::path& path, std::string& error) {
    auto absolute_path = std::filesystem::absolute(path);
#ifdef _WIN32
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"open";
    info.lpFile = absolute_path.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info)) {
        error = std::string(text(Text::OpenPathError)) + " (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }
#else
    auto filename = absolute_path.string();
    char opener[] = "xdg-open";
    char* arguments[] = {opener, filename.data(), nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t child = 0;
    int result = posix_spawnp(&child, opener, &actions, nullptr, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    if (result != 0) {
        error = std::string(text(Text::OpenCommandError)) + std::strerror(result);
        return false;
    }
    std::thread([child]() {
        while (waitpid(child, nullptr, 0) == -1 && errno == EINTR) {}
    }).detach();
#endif
    return true;
}

bool is_directory_link(const std::filesystem::path& path) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) return false;

    HANDLE handle = CreateFileW(path.c_str(), 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;

    unsigned char reparse_data[16 * 1024]{};
    DWORD bytes_returned = 0;
    const BOOL success = DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, nullptr, 0,
        reparse_data, sizeof(reparse_data), &bytes_returned, nullptr);
    CloseHandle(handle);
    if (!success || bytes_returned < sizeof(DWORD)) return false;

    DWORD tag = 0;
    std::memcpy(&tag, reparse_data, sizeof(tag));
    return tag == IO_REPARSE_TAG_SYMLINK || tag == IO_REPARSE_TAG_MOUNT_POINT;
#else
    (void)path;
    return false;
#endif
}

bool has_fast_directory_listing() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

#ifdef _WIN32
// The extended prefix lifts the MAX_PATH limit; it needs an absolute, native path.
static std::wstring extended_path(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute_path = std::filesystem::absolute(path, error);
    if (error) return path.native();
    std::wstring value = absolute_path.lexically_normal().make_preferred().native();
    if (value.rfind(L"\\\\?\\", 0) == 0 || value.rfind(L"\\\\.\\", 0) == 0) return value;
    if (value.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + value.substr(2);
    return L"\\\\?\\" + value;
}
#endif

std::error_code list_directory(const std::filesystem::path& path,
                               std::vector<DirectoryRecord>& records, bool& opened) {
    records.clear();
    opened = false;
#ifdef _WIN32
    std::wstring pattern = extended_path(path);
    if (!pattern.empty() && pattern.back() != L'\\') pattern += L'\\';
    pattern += L'*';

    WIN32_FIND_DATAW data;
    HANDLE handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                     FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        // An empty volume root has no "." entry to return.
        if (code == ERROR_FILE_NOT_FOUND) { opened = true; return {}; }
        return std::error_code(static_cast<int>(code), std::system_category());
    }
    opened = true;
    do {
        const wchar_t* name = data.cFileName;
        if (name[0] == L'.' && (name[1] == 0 || (name[1] == L'.' && name[2] == 0))) continue;
        DirectoryRecord record;
        record.name = name;
        // For reparse points dwReserved0 holds the tag. Other tags, such as cloud
        // files, behave like ordinary files and directories.
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            (data.dwReserved0 == IO_REPARSE_TAG_SYMLINK ||
             data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT)) {
            record.kind = DirectoryRecordKind::link;
        } else if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            record.kind = DirectoryRecordKind::directory;
        } else {
            record.size = (static_cast<std::uintmax_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        }
        records.push_back(std::move(record));
    } while (FindNextFileW(handle, &data));
    const DWORD code = GetLastError();
    FindClose(handle);
    if (code != ERROR_NO_MORE_FILES)
        return std::error_code(static_cast<int>(code), std::system_category());
    return {};
#else
    (void)path;
    return std::make_error_code(std::errc::function_not_supported);
#endif
}
