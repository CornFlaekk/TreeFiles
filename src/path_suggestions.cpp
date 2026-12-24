#include "path_suggestions.h"
#include "platform_utils.h"
#include <algorithm>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

#ifdef _WIN32
static constexpr const char* separators = "/\\";
#else
static constexpr const char* separators = "/";
#endif

PathSuggestions::PathSuggestions(fs::path root, fs::path home)
    : root_(std::move(root)), home_(std::move(home)) {
    std::error_code error;
    if (!home_.empty() && fs::equivalent(root_, home_, error)) home_.clear();
}

const std::vector<std::string>& PathSuggestions::folders(const fs::path& directory) {
    const auto known = cache_.find(directory);
    if (known != cache_.end()) return known->second;
    std::vector<DirectoryRecord> records;
    bool opened = false;
    (void)list_directory(directory, records, opened);
    auto& names = cache_[directory];
    for (const auto& record : records) {
        if (record.kind == DirectoryRecordKind::file) continue;
        if (record.kind == DirectoryRecordKind::link) {
            // Only links to readable folders; Windows keeps several that deny access.
            std::error_code error;
            const fs::directory_iterator target(directory / record.name, error);
            if (error) continue;
        }
        names.push_back(record.name.u8string());
    }
    std::sort(names.begin(), names.end(), [](const std::string& left, const std::string& right) {
        return std::lexicographical_compare(left.begin(), left.end(), right.begin(), right.end(),
            [](char a, char b) {
                const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : int(static_cast<unsigned char>(c)); };
                return lower(a) < lower(b);
            });
    });
    return names;
}

std::vector<std::string> PathSuggestions::suggest(const std::string& typed) {
    const size_t separator = typed.find_last_of(separators);
    const std::string base = separator == std::string::npos ? std::string() : typed.substr(0, separator + 1);
    const std::string partial = typed.substr(base.size());
    std::vector<std::string> starting, containing;
    const auto add = [&](const std::string& name, const std::string& completed) {
        const size_t position = find_name_text(name, partial);
        if (position != std::string::npos) (position == 0 ? starting : containing).push_back(completed);
    };

#ifdef _WIN32
    // Listing a network path needs the server and the share: \\server\share\...
    if (base.size() > 1 && (base[0] == '/' || base[0] == '\\') && (base[1] == '/' || base[1] == '\\') &&
        std::count_if(base.begin(), base.end(), [](char c) { return c == '/' || c == '\\'; }) < 4) return {};
#endif
    const fs::path base_path = fs::u8path(base);
    for (const auto& name : folders(base.empty() ? root_ : base_path.is_absolute() ? base_path : root_ / base_path))
        add(name, base + name);
    if (base.empty()) {
        for (const auto& drive : drive_roots()) add(drive.u8string(), drive.u8string());
        if (!home_.empty() && !partial.empty())
            for (const auto& name : folders(home_)) add(name, (home_ / fs::u8path(name)).u8string());
    }
    starting.insert(starting.end(), containing.begin(), containing.end());
    return starting;
}

bool PathSuggestions::names_directory(const std::string& typed) const {
    const fs::path path = fs::u8path(typed);
    std::error_code error;
    return !typed.empty() && fs::is_directory(path.is_absolute() ? path : root_ / path, error);
}
