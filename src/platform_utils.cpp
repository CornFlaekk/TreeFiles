#include "platform_utils.h"
#include "localization.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <sherrors.h>
#include <shobjidl.h>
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

#ifdef _WIN32
// Windows resolves the path itself because the standard library normalization
// drops one of the two leading separators of a network path.
static std::wstring full_path(const std::filesystem::path& path) {
    std::wstring value(MAX_PATH, L'\0');
    DWORD length = GetFullPathNameW(path.c_str(), static_cast<DWORD>(value.size()), value.data(), nullptr);
    if (length > value.size()) {
        value.resize(length);
        length = GetFullPathNameW(path.c_str(), length, value.data(), nullptr);
    }
    if (length == 0 || length > value.size()) return path.native();
    value.resize(length);
    return value;
}

// The extended prefix lifts the MAX_PATH limit; it needs an absolute, native path.
static std::wstring extended_path(const std::filesystem::path& path) {
    const std::wstring value = full_path(path);
    if (value.rfind(L"\\\\?\\", 0) == 0 || value.rfind(L"\\\\.\\", 0) == 0) return value;
    if (value.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + value.substr(2);
    return L"\\\\?\\" + value;
}
#endif

#ifdef _WIN32
static std::filesystem::file_time_type file_time(const FILETIME& value) {
    using FileTime = std::filesystem::file_time_type;
    // C++17 offers no conversion between clocks; both tick alike, so the whole
    // seconds between their epochs are enough.
    static const auto epoch_difference = std::chrono::round<std::chrono::seconds>(
        FileTime::clock::now().time_since_epoch() - std::chrono::system_clock::now().time_since_epoch());
    using Ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;
    const Ticks since_1601((static_cast<std::int64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime);
    const Ticks since_1970 = since_1601 - std::chrono::seconds(11644473600LL);
    return FileTime(std::chrono::duration_cast<FileTime::duration>(since_1970) + epoch_difference);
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
        record.modified = file_time(data.ftLastWriteTime);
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
    std::error_code error;
    std::filesystem::directory_iterator entry(path, error);
    if (error) return error;
    opened = true;
    for (const std::filesystem::directory_iterator end; entry != end; entry.increment(error)) {
        std::error_code entry_error;
        DirectoryRecord record;
        record.name = entry->path().filename();
        const auto status = entry->symlink_status(entry_error);
        if (std::filesystem::is_symlink(status)) record.kind = DirectoryRecordKind::link;
        else if (std::filesystem::is_directory(status)) record.kind = DirectoryRecordKind::directory;
        else if (std::filesystem::is_regular_file(status)) {
            const auto size = entry->file_size(entry_error);
            if (!entry_error) record.size = size;
        } else record.kind = DirectoryRecordKind::other;
        record.error = entry_error;
        if (record.kind != DirectoryRecordKind::link) {
            std::error_code time_error;
            const auto modified = entry->last_write_time(time_error);
            if (!time_error) record.modified = modified;
        }
        records.push_back(std::move(record));
    }
    return error;
#endif
}

#ifdef _WIN32
namespace {
// Vetoes any deletion that Windows would not send to the Recycle Bin.
class RecycleOnlySink final : public IFileOperationProgressSink {
public:
    bool refused = false;
    HRESULT delete_result = S_OK;

    // Lives on the stack for the whole operation, so counting is not needed.
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) return E_POINTER;
        if (IsEqualIID(id, IID_IUnknown) || IsEqualIID(id, IID_IFileOperationProgressSink)) {
            *object = static_cast<IFileOperationProgressSink*>(this);
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem*) override {
        if (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) return S_OK;
        refused = true;
        return E_ABORT;
    }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT result, IShellItem*) override {
        if (FAILED(result)) delete_result = result;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
};
}

bool has_trash() { return true; }

TrashResult move_to_trash(const std::filesystem::path& path, std::string& error) {
    const std::wstring target = full_path(path);

    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    RecycleOnlySink sink;
    IFileOperation* operation = nullptr;
    IShellItem* item = nullptr;
    BOOL aborted = FALSE;
    HRESULT result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL,
                                      IID_IFileOperation, reinterpret_cast<void**>(&operation));
    // WANTNUKEWARNING makes Windows itself ask if an accepted item turns out not to fit.
    if (SUCCEEDED(result)) result = operation->SetOperationFlags(
        FOF_ALLOWUNDO | FOF_NO_UI | FOF_WANTNUKEWARNING);
    if (SUCCEEDED(result)) result = SHCreateItemFromParsingName(target.c_str(), nullptr,
        IID_IShellItem, reinterpret_cast<void**>(&item));
    if (SUCCEEDED(result)) result = operation->DeleteItem(item, &sink);
    if (SUCCEEDED(result)) result = operation->PerformOperations();
    if (SUCCEEDED(result)) operation->GetAnyOperationsAborted(&aborted);
    if (item) item->Release();
    if (operation) operation->Release();
    if (SUCCEEDED(initialized)) CoUninitialize();

    if (sink.refused) return TrashResult::unavailable;
    if (SUCCEEDED(result) && FAILED(sink.delete_result)) result = sink.delete_result;
    const bool still_there = GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (SUCCEEDED(result) && !aborted && !still_there) return TrashResult::moved;
    if (result == COPYENGINE_E_SHARING_VIOLATION_SRC) result = HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION);
    if (result == COPYENGINE_E_ACCESS_DENIED_SRC || result == COPYENGINE_E_REQUIRES_ELEVATION)
        result = HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
    char code[16];
    std::snprintf(code, sizeof(code), "0x%08lx", static_cast<unsigned long>(result));
    error = HRESULT_FACILITY(result) == FACILITY_WIN32 && FAILED(result)
        ? system_message(std::error_code(HRESULT_CODE(result), std::system_category())) : std::string("Windows error ") + code;
    return TrashResult::failed;
}
#else
bool has_trash() { return false; }

TrashResult move_to_trash(const std::filesystem::path&, std::string&) {
    return TrashResult::unavailable;
}
#endif

#ifdef _WIN32
static std::error_code remove_entry(const std::wstring& path, bool directory) {
    const auto attempt = [&]() { return directory ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str()); };
    if (attempt()) return {};
    DWORD code = GetLastError();
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (code == ERROR_ACCESS_DENIED && attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
        if (attempt()) return {};
        code = GetLastError();
        SetFileAttributesW(path.c_str(), attributes);
    }
    return std::error_code(static_cast<int>(code), std::system_category());
}

std::error_code remove_permanently(const std::filesystem::path& path) {
    const std::wstring native = extended_path(path);
    const DWORD attributes = GetFileAttributesW(native.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return std::error_code(static_cast<int>(GetLastError()), std::system_category());
    const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    std::error_code first_error;
    // Links are removed without touching their target. Other reparse points, such as
    // cloud folders, are emptied like ordinary directories.
    bool link = false;
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        WIN32_FIND_DATAW data;
        const HANDLE handle = FindFirstFileW(native.c_str(), &data);
        if (handle == INVALID_HANDLE_VALUE)
            return std::error_code(static_cast<int>(GetLastError()), std::system_category());
        FindClose(handle);
        link = data.dwReserved0 == IO_REPARSE_TAG_SYMLINK || data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
    }
    if (directory && !link) {
        std::vector<DirectoryRecord> records;
        bool opened = false;
        first_error = list_directory(path, records, opened);
        for (const auto& record : records) {
            const auto error = remove_permanently(path / record.name);
            if (error && !first_error) first_error = error;
        }
        if (first_error) return first_error;
    }
    return remove_entry(native, directory);
}
#else
std::error_code remove_permanently(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove_all(path, error);
    return error;
}
#endif

std::string system_message(const std::error_code& error) {
#ifdef _WIN32
    if (error.category() == std::system_category()) {
        wchar_t buffer[512];
        DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, static_cast<DWORD>(error.value()), 0, buffer, 512, nullptr);
        while (length && (buffer[length - 1] == L'\r' || buffer[length - 1] == L'\n' ||
                          buffer[length - 1] == L'.' || buffer[length - 1] == L' ')) --length;
        if (length) return std::filesystem::path(std::wstring(buffer, length)).u8string();
    }
#endif
    return error.message();
}

std::vector<std::filesystem::path> drive_roots() {
    std::vector<std::filesystem::path> roots;
#ifdef _WIN32
    const DWORD drives = GetLogicalDrives();
    for (int index = 0; index < 26; ++index)
        if (drives & (1u << index)) roots.emplace_back(std::wstring{static_cast<wchar_t>(L'A' + index), L':', L'\\'});
#endif
    return roots;
}

std::vector<DriveInfo> ready_drives() {
    std::vector<DriveInfo> drives;
    auto roots = drive_roots();
    if (roots.empty()) roots.emplace_back("/");
#ifdef _WIN32
    // Empty card readers must not open a system dialog.
    DWORD previous_mode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous_mode);
#endif
    for (const auto& root : roots) {
        std::error_code error;
        const auto space = std::filesystem::space(root, error);
        if (error || space.capacity == 0) continue;
        DriveInfo drive{root, {}, space.capacity, space.available};
#ifdef _WIN32
        wchar_t label[MAX_PATH + 1]{};
        if (GetVolumeInformationW(root.c_str(), label, MAX_PATH + 1, nullptr, nullptr, nullptr, nullptr, 0))
            drive.label = std::filesystem::path(label).u8string();
#endif
        drives.push_back(std::move(drive));
    }
#ifdef _WIN32
    SetThreadErrorMode(previous_mode, nullptr);
#endif
    return drives;
}

bool reveal_path(const std::filesystem::path& path, std::string& error) {
#ifdef _WIN32
    // Names cannot contain quotes on Windows.
    const std::wstring arguments = L"/select,\"" + std::filesystem::absolute(path).make_preferred().wstring() + L"\"";
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_FLAG_NO_UI;
    info.lpFile = L"explorer.exe";
    info.lpParameters = arguments.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) return true;
    error = std::string(text(Text::OpenPathError)) + " (Windows error " + std::to_string(GetLastError()) + ").";
    return false;
#else
    return open_path(std::filesystem::absolute(path).parent_path(), error);
#endif
}

bool copy_to_clipboard(const std::string& value) {
#ifdef _WIN32
    const std::wstring wide = std::filesystem::u8path(value).wstring();
    const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    if (void* target = GlobalLock(memory)) {
        std::memcpy(target, wide.c_str(), bytes);
        GlobalUnlock(memory);
        if (OpenClipboard(nullptr)) {
            // The clipboard owns the memory once it accepts it.
            const bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
            if (copied) return true;
        }
    }
    GlobalFree(memory);
    return false;
#else
    // OSC 52 asks the terminal itself, which also works over SSH.
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    for (size_t index = 0; index < value.size(); index += 3) {
        unsigned int group = 0;
        for (size_t offset = 0; offset < 3; ++offset)
            group = group << 8 | (index + offset < value.size() ? static_cast<unsigned char>(value[index + offset]) : 0u);
        for (size_t offset = 0; offset < 4; ++offset)
            encoded += offset <= value.size() - index ? digits[group >> (18 - 6 * offset) & 63] : '=';
    }
    return std::fprintf(stdout, "\033]52;c;%s\a", encoded.c_str()) > 0 && std::fflush(stdout) == 0;
#endif
}

std::string format_modified(std::filesystem::file_time_type modified) {
    using std::chrono::seconds;
    static const auto epoch_difference = std::chrono::round<seconds>(
        std::filesystem::file_time_type::clock::now().time_since_epoch() -
        std::chrono::system_clock::now().time_since_epoch());
    const std::time_t time = static_cast<std::time_t>(
        (std::chrono::floor<seconds>(modified.time_since_epoch()) - epoch_difference).count());
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &time) != 0) return {};
#else
    if (!localtime_r(&time, &local)) return {};
#endif
    char buffer[32];
    return std::string(buffer, std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M", &local));
}

size_t find_name_text(const std::string& value, const std::string& needle) {
    if (needle.empty()) return 0;
#ifdef _WIN32
    const std::wstring wide_value = std::filesystem::u8path(value).wstring();
    const std::wstring wide_needle = std::filesystem::u8path(needle).wstring();
    const int position = FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,
        FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC,
        wide_value.data(), static_cast<int>(wide_value.size()),
        wide_needle.data(), static_cast<int>(wide_needle.size()), nullptr, nullptr, nullptr, 0);
    return position < 0 ? std::string::npos : static_cast<size_t>(position);
#else
    const auto lower = [](char character) {
        return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
    };
    const auto found = std::search(value.begin(), value.end(), needle.begin(), needle.end(),
        [&](char left, char right) { return lower(left) == lower(right); });
    return found == value.end() ? std::string::npos : static_cast<size_t>(found - value.begin());
#endif
}
