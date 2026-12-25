#include "directory_index.h"
#include <mutex>

namespace fs = std::filesystem;

static DirectoryIndex shared_index;
static std::mutex index_mutex;

NativeString index_key(const fs::path& path) {
    std::error_code error;
    fs::path absolute = fs::absolute(path, error);
    if (error) absolute = path;
    // Network paths lose a leading separator when normalized, consistently for
    // every spelling, so the result is still a valid key.
    NativeString key = absolute.lexically_normal().make_preferred().native();
    while (key.size() > 1 && key.back() == fs::path::preferred_separator) key.pop_back();
    return key;
}

NativeString child_index_key(const NativeString& parent, const NativeString& name) {
    NativeString key;
    key.reserve(parent.size() + 1 + name.size());
    key = parent;
    if (key.empty() || key.back() != fs::path::preferred_separator) key += fs::path::preferred_separator;
    key += name;
    return key;
}

IndexedDirectoryPtr find_indexed(const NativeString& key) {
    std::lock_guard<std::mutex> lock(index_mutex);
    const auto found = shared_index.find(key);
    return found == shared_index.end() ? nullptr : found->second;
}

void add_to_index(const DirectoryIndex& measured) {
    std::lock_guard<std::mutex> lock(index_mutex);
    for (const auto& [key, directory] : measured) shared_index[key] = directory;
}

void clear_index() {
    std::lock_guard<std::mutex> lock(index_mutex);
    shared_index.clear();
}

void forget_indexed(const fs::path& path) {
    NativeString key = index_key(path);
    const NativeString below = child_index_key(key, {});
    std::lock_guard<std::mutex> lock(index_mutex);
    for (auto it = shared_index.begin(); it != shared_index.end();) {
        if (it->first.compare(0, below.size(), below) == 0) it = shared_index.erase(it);
        else ++it;
    }
    while (true) {
        shared_index.erase(key);
        const size_t separator = key.rfind(fs::path::preferred_separator);
        if (separator == NativeString::npos) break;
        if (separator == 0) {
            shared_index.erase(NativeString(1, fs::path::preferred_separator));
            break;
        }
        key.erase(separator);
    }
}
