#include "file_utils.h"
#include "directory_index.h"
#include "localization.h"
#include "platform_utils.h"
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <set>
#include <map>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <deque>
#include <type_traits>
#include <thread>
#include <system_error>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace fs = std::filesystem;

const char* sort_key_name(SortKey key) {
    switch (key) {
        case SortKey::size: return "size";
        case SortKey::name: return "name";
        case SortKey::mtime: return "mtime";
    }
    return "size";
}

const char* sort_order_name(SortOrder order) {
    return order == SortOrder::asc ? "asc" : "desc";
}

bool parse_sort_key(const std::string& value, SortKey& key) {
    if (value == "size") key = SortKey::size;
    else if (value == "name") key = SortKey::name;
    else if (value == "mtime") key = SortKey::mtime;
    else return false;
    return true;
}

bool parse_sort_order(const std::string& value, SortOrder& order) {
    if (value == "asc") order = SortOrder::asc;
    else if (value == "desc") order = SortOrder::desc;
    else return false;
    return true;
}

static bool bytewise_less(std::string_view left, std::string_view right) {
    return std::lexicographical_compare(left.begin(), left.end(), right.begin(), right.end(),
        [](char a, char b) {
            return static_cast<unsigned char>(a) < static_cast<unsigned char>(b);
        });
}

static bool entry_less(const EntryInfo& left, const EntryInfo& right, SortOptions sort) {
    if (sort.key == SortKey::mtime) {
        if (left.modified.has_value() != right.modified.has_value())
            return left.modified.has_value(); // Missing timestamps stay last in either direction.
        if (left.modified && right.modified && *left.modified != *right.modified)
            return sort.order == SortOrder::asc
                ? *left.modified < *right.modified : *left.modified > *right.modified;
    } else if (sort.key == SortKey::size && left.size != right.size) {
        return sort.order == SortOrder::asc ? left.size < right.size : left.size > right.size;
    } else if (sort.key == SortKey::name) {
        if (left.name != right.name)
            return sort.order == SortOrder::asc
                ? bytewise_less(left.name, right.name) : bytewise_less(right.name, left.name);
    }

    if (left.name != right.name) return bytewise_less(left.name, right.name);
    const auto left_path = left.full_path.u8string();
    const auto right_path = right.full_path.u8string();
    return bytewise_less(left_path, right_path);
}

static unsigned char fold_ascii(unsigned char value) {
    if (value >= 'A' && value <= 'Z') return static_cast<unsigned char>(value + ('a' - 'A'));
    return value;
}

static bool contains_ascii_insensitive(std::string_view value, std::string_view needle) {
    if (needle.empty()) return true;
    if (needle.size() > value.size()) return false;
    for (size_t start = 0; start <= value.size() - needle.size(); ++start) {
        size_t offset = 0;
        while (offset < needle.size() &&
               fold_ascii(static_cast<unsigned char>(value[start + offset])) ==
               fold_ascii(static_cast<unsigned char>(needle[offset]))) ++offset;
        if (offset == needle.size()) return true;
    }
    return false;
}

static std::string normalized_extension(std::string value) {
    if (!value.empty() && value.front() == '.') value.erase(value.begin());
    for (char& character : value)
        character = static_cast<char>(fold_ascii(static_cast<unsigned char>(character)));
    return value;
}

bool entry_matches_filter(const EntryInfo& entry, const FilterOptions& filter) {
    if (entry.type == "[DIR] ") return true;
    if (entry.type != "[FILE]" && entry.type != "[LINK]") return false;

    if (!contains_ascii_insensitive(entry.name, filter.text)) return false;
    const auto wanted_extension = normalized_extension(filter.extension);
    if (wanted_extension.empty()) return true;
    auto actual_extension = entry.full_path.extension().u8string();
    if (!actual_extension.empty() && actual_extension.front() == '.')
        actual_extension.erase(actual_extension.begin());
    return normalized_extension(std::move(actual_extension)) == wanted_extension;
}

bool filter_is_active(const FilterOptions& filter) {
    return !filter.text.empty() || !normalized_extension(filter.extension).empty();
}

std::string human_readable_size(std::uintmax_t bytes) {
    const char* sizes[] = {text(Text::Bytes), "KB", "MB", "GB", "TB"};
    int order = 0;
    double size = static_cast<double>(bytes);
    while (size >= 1024 && order < 4) {
        order++;
        size /= 1024;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(order == 0 ? 0 : 2) << size << " " << sizes[order];
    return oss.str();
}

struct DirectorySize {
    std::uintmax_t bytes = 0;
    SizeStatus status = SizeStatus::complete;
    std::uintmax_t files = 0;
};

std::unordered_map<fs::path, DirectorySize> dir_size_cache;
std::mutex cache_mutex;

struct RestoState {
    std::map<fs::path, int> resto_page;
};
static RestoState resto_state;

static std::error_code injected_error(const ScanOptions& options, const fs::path& path,
                                      const std::string& operation) {
    return options.error_injector ? options.error_injector(path, operation) : std::error_code{};
}

static bool check_cancelled(const ScanOptions& options, ScanResult& result) {
    if (result.status == ScanStatus::cancelled) return true;
    if (!options.is_cancelled || !options.is_cancelled()) return false;
    result.status = ScanStatus::cancelled;
    return true;
}

static void report_progress(const ScanOptions& options, ScanResult& result,
                            const fs::path& path) {
    result.progress.current_path = path;
    if (options.progress_callback) options.progress_callback(result.progress);
}

static void record_issue(ScanResult& result, const fs::path& path,
                         const std::string& operation, const std::error_code& error) {
    if (!error) return;
    const auto duplicate = std::find_if(result.diagnostics.begin(), result.diagnostics.end(),
        [&](const ScanIssue& issue) {
            return issue.path == path && issue.operation == operation && issue.error == error;
        });
    if (duplicate == result.diagnostics.end())
        result.diagnostics.push_back({path, operation, error});
    if (result.status == ScanStatus::complete) result.status = ScanStatus::partial;
}

static void store_directory_size(const fs::path& path, const DirectorySize& measured,
                                 const ScanOptions& options, ScanResult& result) {
    if (options.defer_cache_updates) {
        result.pending_cache_updates.push_back({path, measured.bytes, measured.status});
        return;
    }
    std::lock_guard<std::mutex> lock(cache_mutex);
    dir_size_cache[path] = measured;
}

static IndexedDirectoryPtr find_measured(const ScanResult& result, const NativeString& key) {
    const auto pending = result.pending_index.find(key);
    return pending != result.pending_index.end() ? pending->second : find_indexed(key);
}

// Reports again the problems found when an indexed tree was measured.
static void record_indexed_issues(const NativeString& root, ScanResult& result) {
    std::vector<NativeString> pending{root};
    while (!pending.empty()) {
        const NativeString key = std::move(pending.back());
        pending.pop_back();
        const auto directory = find_measured(result, key);
        if (!directory || directory->status == SizeStatus::complete) continue;
        for (const auto& issue : directory->issues) record_issue(result, issue.path, issue.operation, issue.error);
        for (const auto& child : directory->directories) pending.push_back(child_index_key(key, child.name));
    }
}

// Measures a tree with whole-directory listings and indexes every directory in it.
// Subtrees that are already indexed are not read again. The first directories are
// read on the calling thread; larger trees are shared among workers. Callbacks and
// `result` are only touched by the calling thread or under the queue lock.
static DirectorySize measure_with_listings(const fs::path& root, const NativeString& root_key,
                                           const ScanOptions& options, ScanResult& result) {
    constexpr size_t parallel_threshold = 32;
    struct Item {
        fs::path path;
        NativeString key;
        size_t parent;
        std::shared_ptr<IndexedDirectory> directory;
    };
    constexpr size_t no_parent = static_cast<size_t>(-1);
    std::mutex mutex;
    std::condition_variable changed;
    // Children always come after their parent, which makes adding up a single pass.
    std::deque<Item> items;
    items.push_back({root, root_key, no_parent, std::make_shared<IndexedDirectory>()});
    std::vector<size_t> pending{0};
    size_t active = 0;
    bool stopping = false;

    // Reads one directory unlocked and publishes it. Expects the lock held.
    const auto process_next = [&](std::unique_lock<std::mutex>& lock,
                                  std::vector<DirectoryRecord>& records) {
        const size_t index = pending.back();
        pending.pop_back();
        // Deque elements stay in place while others are appended.
        Item& item = items[index];
        ++active;
        lock.unlock();

        bool opened = false;
        const auto error = list_directory(item.path, records, opened);
        IndexedDirectory& directory = *item.directory;
        std::vector<Item> children;
        size_t new_directories = 0;
        for (const auto& record : records) {
            if (record.error) {
                directory.issues.push_back({item.path / record.name, "entry_status", record.error});
                directory.status = SizeStatus::partial;
            }
            const auto& name = record.name.native();
            if (record.kind == DirectoryRecordKind::file) {
                directory.files.push_back({static_cast<std::uint32_t>(directory.names.size()),
                                           static_cast<std::uint32_t>(name.size()), record.size, record.modified});
                directory.names += name;
                directory.total_bytes += record.size;
            } else if (record.kind == DirectoryRecordKind::directory) {
                directory.directories.push_back({name, record.modified});
                NativeString key = child_index_key(item.key, name);
                if (const auto known = find_indexed(key)) {
                    directory.total_bytes += known->total_bytes;
                    directory.total_files += known->total_files;
                    if (known->status != SizeStatus::complete) directory.status = SizeStatus::partial;
                } else {
                    children.push_back({item.path / record.name, std::move(key), index,
                                        std::make_shared<IndexedDirectory>()});
                }
                ++new_directories;
            }
        }
        directory.total_files += directory.files.size();
        directory.files.shrink_to_fit();
        directory.names.shrink_to_fit();
        if (error) {
            directory.issues.push_back({item.path, opened ? "iterator_increment" : "directory_open", error});
            directory.status = opened ? SizeStatus::partial : SizeStatus::unavailable;
        }

        lock.lock();
        --active;
        result.progress.bytes_processed += directory.total_bytes;
        result.progress.entries_processed += records.size();
        result.progress.directories_processed += new_directories;
        result.progress.current_path = item.path;
        for (auto& child : children) {
            pending.push_back(items.size());
            items.push_back(std::move(child));
        }
    };
    const auto finished = [&]() { return pending.empty() && active == 0; };
    const auto finish = [&]() -> DirectorySize {
        for (size_t index = items.size(); index-- > 0;) {
            const auto& directory = *items[index].directory;
            if (items[index].parent == no_parent) continue;
            auto& parent = *items[items[index].parent].directory;
            parent.total_bytes += directory.total_bytes;
            parent.total_files += directory.total_files;
            if (directory.status != SizeStatus::complete && parent.status == SizeStatus::complete)
                parent.status = SizeStatus::partial;
        }
        const DirectorySize measured{items.front().directory->total_bytes, items.front().directory->status,
                                     items.front().directory->total_files};
        for (auto& item : items) result.pending_index[std::move(item.key)] = std::move(item.directory);
        if (measured.status != SizeStatus::complete) record_indexed_issues(root_key, result);
        if (!options.defer_cache_updates) {
            add_to_index(result.pending_index);
            result.pending_index.clear();
        }
        return measured;
    };

    std::unique_lock<std::mutex> lock(mutex);
    std::vector<DirectoryRecord> records;
    while (!finished() && pending.size() < parallel_threshold) {
        process_next(lock, records);
        if (options.progress_callback) options.progress_callback(result.progress);
        if (check_cancelled(options, result)) return {0, SizeStatus::partial};
    }
    if (finished()) return finish();

    const auto work = [&]() {
        std::vector<DirectoryRecord> worker_records;
        std::unique_lock<std::mutex> worker_lock(mutex);
        while (true) {
            changed.wait(worker_lock, [&]() { return stopping || !pending.empty() || active == 0; });
            if (stopping || pending.empty()) break;
            process_next(worker_lock, worker_records);
            changed.notify_all();
        }
        changed.notify_all();
    };
    std::vector<std::thread> workers;
    const unsigned count = std::clamp(std::thread::hardware_concurrency(), 2u, 8u);
    try {
        for (unsigned index = 0; index < count; ++index) workers.emplace_back(work);
    } catch (const std::system_error&) {
        // Continue with the threads that did start, or on this one if none did.
    }
    bool cancelled = false;
    while (!finished()) {
        if (workers.empty()) process_next(lock, records);
        else changed.wait_for(lock, std::chrono::milliseconds(50), finished);
        // Callbacks may take other locks, so they run on a snapshot without ours.
        const ScanProgress snapshot = result.progress;
        lock.unlock();
        if (options.progress_callback) options.progress_callback(snapshot);
        cancelled = options.is_cancelled && options.is_cancelled();
        lock.lock();
        if (cancelled) break;
    }
    stopping = true;
    lock.unlock();
    changed.notify_all();
    for (auto& worker : workers) worker.join();
    if (cancelled) {
        result.status = ScanStatus::cancelled;
        return {0, SizeStatus::partial};
    }
    return finish();
}

// Tests replace single file operations, which whole-directory listings bypass.
static bool uses_listings(const ScanOptions& options) {
    return !options.error_injector && !options.file_size_reader && !options.last_write_time_reader;
}

static DirectorySize measure_directory(const fs::path& dir_path, const ScanOptions& options,
                                       ScanResult& result) {
    DirectorySize measured;
    if (check_cancelled(options, result)) return measured;
    const fs::path normalized = dir_path.lexically_normal();
    if (uses_listings(options)) {
        const NativeString key = index_key(dir_path);
        if (const auto known = find_measured(result, key)) {
            result.progress.bytes_processed += known->total_bytes;
            if (known->status != SizeStatus::complete) record_indexed_issues(key, result);
            report_progress(options, result, normalized);
            if (check_cancelled(options, result)) return {};
            return {known->total_bytes, known->status, known->total_files};
        }
        ++result.progress.directories_processed;
        report_progress(options, result, normalized);
        if (check_cancelled(options, result)) return measured;
        return measure_with_listings(dir_path, key, options, result);
    }
    const bool injectable = static_cast<bool>(options.error_injector);
    if (!injectable) {
        std::optional<DirectorySize> cached_size;
        {
            std::lock_guard<std::mutex> lock(cache_mutex);
            const auto cached = dir_size_cache.find(normalized);
            if (cached != dir_size_cache.end()) cached_size = cached->second;
        }
        if (cached_size) {
            result.progress.bytes_processed += cached_size->bytes;
            report_progress(options, result, normalized);
            if (check_cancelled(options, result)) return {};
            return *cached_size;
        }
    }

    ++result.progress.directories_processed;
    report_progress(options, result, normalized);
    if (check_cancelled(options, result)) return measured;
    std::error_code error = injected_error(options, dir_path, "directory_open");
    fs::directory_iterator iterator;
    if (!error) iterator = fs::directory_iterator(dir_path, fs::directory_options::none, error);
    if (error) {
        record_issue(result, normalized, "directory_open", error);
        measured.status = SizeStatus::unavailable;
        return measured;
    }
    if (check_cancelled(options, result)) {
        measured.status = SizeStatus::partial;
        return measured;
    }

    // Subdirectories are opened one by one: a recursive iterator ends the whole
    // traversal at the first unreadable directory and would lose its siblings.
    const fs::directory_iterator end;
    std::vector<fs::path> pending;
    while (true) {
        if (iterator == end) {
            if (pending.empty()) break;
            const fs::path next = std::move(pending.back());
            pending.pop_back();
            if (check_cancelled(options, result)) {
                measured.status = SizeStatus::partial;
                return measured;
            }
            error = injected_error(options, next, "directory_open");
            if (!error) iterator = fs::directory_iterator(next, fs::directory_options::none, error);
            if (error) {
                record_issue(result, next, "directory_open", error);
                measured.status = SizeStatus::partial;
                iterator = end;
            }
            continue;
        }
        if (check_cancelled(options, result)) {
            measured.status = SizeStatus::partial;
            return measured;
        }
        const fs::path child = iterator->path();
        ++result.progress.entries_processed;
        error = injected_error(options, child, "entry_status");
        fs::file_status status;
        if (!error) status = iterator->symlink_status(error);
        if (error) {
            record_issue(result, child, "entry_status", error);
            measured.status = SizeStatus::partial;
        } else if (fs::is_symlink(status) || is_directory_link(child)) {
            // Links are never followed.
        } else if (fs::is_regular_file(status)) {
            error = injected_error(options, child, "file_size");
            std::uintmax_t bytes = 0;
            if (!error) {
                if (options.file_size_reader) {
                    try { bytes = options.file_size_reader(child); }
                    catch (const fs::filesystem_error& ex) { error = ex.code(); }
                    catch (...) { error = std::make_error_code(std::errc::io_error); }
                } else {
                    bytes = fs::file_size(child, error);
                }
            }
            if (error) {
                record_issue(result, child, "file_size", error);
                measured.status = SizeStatus::partial;
            } else {
                measured.bytes += bytes;
                ++measured.files;
                result.progress.bytes_processed += bytes;
            }
        } else if (fs::is_directory(status)) {
            ++result.progress.directories_processed;
            pending.push_back(child);
        }
        report_progress(options, result, child);
        if (check_cancelled(options, result)) {
            measured.status = SizeStatus::partial;
            return measured;
        }

        error.clear();
        iterator.increment(error);
        if (error) {
            record_issue(result, child, "iterator_increment", error);
            measured.status = SizeStatus::partial;
            iterator = end;
        }
    }

    if (check_cancelled(options, result)) {
        measured.status = SizeStatus::partial;
        return measured;
    }

    if (measured.status == SizeStatus::complete && !injectable)
        store_directory_size(normalized, measured, options, result);
    return measured;
}

struct PageRange {
    size_t first = 0;
    size_t last = 0;
    size_t page = 0;
    size_t total_pages = 1;
};

// Finds the current page of a list and adds its "previous" row.
static PageRange open_page(const fs::path& path, size_t count, int depth, int max_files,
                           const ScanOptions& options, ScanResult& result) {
    PageRange range;
    range.last = count;
    if (!options.paginate) return range;
    const size_t page_capacity = static_cast<size_t>(max_files);
    range.total_pages = std::max<size_t>(1, count / page_capacity + (count % page_capacity != 0));

    int page = 0;
    if (!options.reset_pagination) {
        if (options.isolated_pagination) {
            const auto stored = result.pagination_pages.find(path);
            if (stored != result.pagination_pages.end()) page = stored->second;
        } else {
            page = resto_state.resto_page[path];
        }
    }
    if (page < 0 || static_cast<size_t>(page) >= range.total_pages) {
        page = 0;
        if (!options.reset_pagination && !options.isolated_pagination)
            resto_state.resto_page[path] = 0;
    }
    if (options.isolated_pagination) result.pagination_pages[path] = page;

    range.page = static_cast<size_t>(page);
    range.first = range.page * page_capacity;
    range.last = range.first + std::min(page_capacity, count - range.first);
    if (page > 0) {
        std::string label = std::string("\u25c2\u25c2 ") + text(Text::Previous) + " (" +
                            std::to_string(page + 1) + "/" + std::to_string(range.total_pages) + ")";
        result.entries.push_back({"[RESTO_PREV]", label, path, 0, depth, false});
    }
    return range;
}

// Adds the "next" row when more pages follow.
static void close_page(const fs::path& path, const PageRange& range, int depth, ScanResult& result) {
    if (range.page + 1 >= range.total_pages) return;
    std::string label = std::string("\u25b8\u25b8 ") + text(Text::Next) + " (" +
                        std::to_string(range.page + 1) + "/" + std::to_string(range.total_pages) + ")";
    result.entries.push_back({"[RESTO_NEXT]", label, path, 0, depth, false});
}

static void append_directory(const fs::path& path,
                             const std::set<fs::path>& expanded_dirs,
                             int depth, int max_files, const ScanOptions& options,
                             ScanResult& result) {
    if (max_files <= 0) throw std::invalid_argument("Page size must be positive.");
    if (check_cancelled(options, result)) return;
    ++result.progress.directories_processed;
    report_progress(options, result, path);
    if (check_cancelled(options, result)) return;

    std::vector<EntryInfo> all_entries;
    const auto read_modified_time = [&](const fs::path& entry_path)
        -> std::optional<fs::file_time_type> {
        std::error_code time_error = injected_error(options, entry_path, "last_write_time");
        fs::file_time_type modified{};
        if (!time_error) {
            try {
                modified = options.last_write_time_reader
                    ? options.last_write_time_reader(entry_path)
                    : fs::last_write_time(entry_path, time_error);
            } catch (const fs::filesystem_error& ex) {
                time_error = ex.code();
            } catch (...) {
                time_error = std::make_error_code(std::errc::io_error);
            }
        }
        if (time_error) {
            record_issue(result, entry_path, "last_write_time", time_error);
            return std::nullopt;
        }
        return modified;
    };
    if (uses_listings(options)) {
        std::vector<DirectoryRecord> records;
        bool opened = false;
        const auto error = list_directory(path, records, opened);
        if (error) {
            record_issue(result, path, opened ? "iterator_increment" : "directory_open", error);
            if (!opened) {
                if (depth == 0) result.status = ScanStatus::failed;
                return;
            }
        }
        all_entries.reserve(records.size());
        for (const auto& record : records) {
            if (check_cancelled(options, result)) return;
            const fs::path child = path / record.name;
            ++result.progress.entries_processed;
            if (record.error) record_issue(result, child, "entry_status", record.error);
            if (options.sort.key == SortKey::mtime && !record.modified && !record.error &&
                (record.kind == DirectoryRecordKind::file || record.kind == DirectoryRecordKind::directory))
                record_issue(result, child, "last_write_time", std::make_error_code(std::errc::io_error));
            const std::string name = record.name.u8string();
            if (record.kind == DirectoryRecordKind::link) {
                all_entries.push_back({"[LINK]", name, child, 0, depth, false,
                                       SizeStatus::unavailable, record.modified});
            } else if (record.kind == DirectoryRecordKind::directory) {
                const auto size = measure_directory(child, options, result);
                all_entries.push_back({"[DIR] ", name, child, size.bytes, depth, expanded_dirs.count(child) > 0,
                                       size.status, record.modified, size.files});
            } else if (record.kind == DirectoryRecordKind::file) {
                all_entries.push_back({"[FILE]", name, child, record.size, depth, false,
                                       record.error ? SizeStatus::unavailable : SizeStatus::complete,
                                       record.modified});
                result.progress.bytes_processed += record.size;
            }
            report_progress(options, result, child);
        }
    } else {
        std::error_code error = injected_error(options, path, "directory_open");
        fs::directory_iterator iterator;
        if (!error) iterator = fs::directory_iterator(path, fs::directory_options::none, error);
        if (error) {
            record_issue(result, path, "directory_open", error);
            if (depth == 0) result.status = ScanStatus::failed;
            return;
        }

        const fs::directory_iterator end;
        while (iterator != end) {
            if (check_cancelled(options, result)) return;
            const fs::path child = iterator->path();
            ++result.progress.entries_processed;
            error = injected_error(options, child, "entry_status");
            fs::file_status status;
            if (!error) status = iterator->symlink_status(error);
            if (error) {
                record_issue(result, child, "entry_status", error);
            } else if (fs::is_symlink(status) || is_directory_link(child)) {
                const auto modified = options.sort.key == SortKey::mtime
                    ? read_modified_time(child) : std::optional<fs::file_time_type>{};
                all_entries.push_back({"[LINK]", child.filename().u8string(), child, 0,
                                       depth, false, SizeStatus::unavailable, modified});
            } else if (fs::is_directory(status)) {
                const auto size = measure_directory(child, options, result);
                const bool expanded = expanded_dirs.count(child) > 0;
                const auto modified = options.sort.key == SortKey::mtime
                    ? read_modified_time(child) : std::optional<fs::file_time_type>{};
                all_entries.push_back({"[DIR] ", child.filename().u8string(), child,
                                       size.bytes, depth, expanded, size.status, modified, size.files});
            } else if (fs::is_regular_file(status)) {
                error = injected_error(options, child, "file_size");
                std::uintmax_t bytes = 0;
                if (!error) {
                    if (options.file_size_reader) {
                        try { bytes = options.file_size_reader(child); }
                        catch (const fs::filesystem_error& ex) { error = ex.code(); }
                        catch (...) { error = std::make_error_code(std::errc::io_error); }
                    } else {
                        bytes = fs::file_size(child, error);
                    }
                }
                if (error) {
                    record_issue(result, child, "file_size", error);
                    const auto modified = options.sort.key == SortKey::mtime
                        ? read_modified_time(child) : std::optional<fs::file_time_type>{};
                    all_entries.push_back({"[FILE]", child.filename().u8string(), child, 0,
                                           depth, false, SizeStatus::unavailable, modified});
                } else {
                    const auto modified = options.sort.key == SortKey::mtime
                        ? read_modified_time(child) : std::optional<fs::file_time_type>{};
                    all_entries.push_back({"[FILE]", child.filename().u8string(), child, bytes,
                                           depth, false, SizeStatus::complete, modified});
                    result.progress.bytes_processed += bytes;
                }
            }
            report_progress(options, result, child);
            if (check_cancelled(options, result)) return;

            error.clear();
            iterator.increment(error);
            if (error) {
                record_issue(result, child, "iterator_increment", error);
                break;
            }
        }

    }

    if (check_cancelled(options, result)) return;
    if (depth == 0)
        for (const auto& entry : all_entries) result.total_bytes += entry.size;
    std::sort(all_entries.begin(), all_entries.end(), [&](const EntryInfo& a, const EntryInfo& b) {
        return entry_less(a, b, options.sort);
    });

    if (filter_is_active(options.filter)) {
        std::vector<EntryInfo> filtered;
        filtered.reserve(all_entries.size());
        for (auto& entry : all_entries) {
            if (entry.type == "[DIR] ") {
                filtered.push_back(std::move(entry));
            } else if (entry_matches_filter(entry, options.filter)) {
                ++result.matching_files;
                filtered.push_back(std::move(entry));
            }
        }
        all_entries = std::move(filtered);
    } else {
        result.matching_files += static_cast<size_t>(std::count_if(
            all_entries.begin(), all_entries.end(), [](const EntryInfo& entry) {
                return entry.type == "[FILE]" || entry.type == "[LINK]";
            }));
    }

    const PageRange range = open_page(path, all_entries.size(), depth, max_files, options, result);
    for (size_t index = range.first; index < range.last; ++index) {
        if (check_cancelled(options, result)) return;
        result.entries.push_back(all_entries[index]);
        if (all_entries[index].type == "[DIR] " && all_entries[index].expanded) {
            append_directory(all_entries[index].full_path, expanded_dirs, depth + 1,
                             max_files, options, result);
            if (result.status == ScanStatus::cancelled) return;
        }
    }

    close_page(path, range, depth, result);
}

static wchar_t fold_letter(wchar_t letter) {
    if (letter < 0x80) return letter >= L'A' && letter <= L'Z' ? static_cast<wchar_t>(letter + 32) : letter;
#ifdef _WIN32
    // Accented Latin letters match their plain ones, as in the path suggestions.
    static constexpr char plain[] =
        "aaaaaa\0ceeeeiiii\0nooooo\0ouuuuy\0\0aaaaaa\0ceeeeiiii\0nooooo\0ouuuuy\0y";
    if (letter >= 0xc0 && letter <= 0xff && plain[letter - 0xc0])
        return static_cast<wchar_t>(plain[letter - 0xc0]);
#endif
    return letter;
}

static bool contains_folded(const NativeString::value_type* value, size_t length, const NativeString& folded) {
    using Unsigned = std::make_unsigned_t<NativeString::value_type>;
    if (folded.empty()) return true;
    for (size_t start = 0; start + folded.size() <= length; ++start) {
        size_t offset = 0;
        while (offset < folded.size() &&
               fold_letter(static_cast<wchar_t>(static_cast<Unsigned>(value[start + offset]))) ==
               static_cast<wchar_t>(static_cast<Unsigned>(folded[offset]))) ++offset;
        if (offset == folded.size()) return true;
    }
    return false;
}

static NativeString folded_native(const std::string& value) {
    using Unsigned = std::make_unsigned_t<NativeString::value_type>;
    NativeString folded = fs::u8path(value).native();
    for (auto& letter : folded)
        letter = static_cast<NativeString::value_type>(fold_letter(static_cast<wchar_t>(static_cast<Unsigned>(letter))));
    return folded;
}

// Lists the files of the whole tree, or everything that matches the filter.
static void append_flat_view(const fs::path& root, int max_files, const ScanOptions& options, ScanResult& result) {
    const auto measured = measure_directory(root, options, result);
    if (result.status == ScanStatus::cancelled) return;
    if (measured.status == SizeStatus::unavailable) {
        result.status = ScanStatus::failed;
        return;
    }
    result.total_bytes = measured.bytes;

    struct Folder {
        NativeString key;
        NativeString relative; // ends in a separator, except for the root
        IndexedDirectoryPtr directory;
    };
    struct Match {
        std::uint32_t folder;
        std::uint32_t index;
        bool is_directory;
        std::uintmax_t size;
        std::optional<fs::file_time_type> modified;
    };
    const bool filtering = filter_is_active(options.filter);
    const NativeString wanted_text = folded_native(options.filter.text);
    const std::string wanted_extension = normalized_extension(options.filter.extension);
    const NativeString extension = wanted_extension.empty()
        ? NativeString() : folded_native("." + wanted_extension);
    const auto matches = [&](const NativeString::value_type* name, size_t length) {
        if (!extension.empty() && (length <= extension.size() ||
            !contains_folded(name + length - extension.size(), extension.size(), extension))) return false;
        return contains_folded(name, length, wanted_text);
    };

    std::vector<Folder> folders;
    std::vector<Match> found;
    const NativeString root_key = index_key(root);
    folders.push_back({root_key, {}, find_measured(result, root_key)});
    for (size_t position = 0; position < folders.size(); ++position) {
        if (position % 1024 == 0 && check_cancelled(options, result)) return;
        const auto directory = folders[position].directory;
        if (!directory) continue;
        const auto folder = static_cast<std::uint32_t>(position);
        for (std::uint32_t index = 0; index < directory->files.size(); ++index) {
            const auto& file = directory->files[index];
            if (!filtering || matches(directory->names.data() + file.name_offset, file.name_length))
                found.push_back({folder, index, false, file.size, file.modified});
        }
        for (std::uint32_t index = 0; index < directory->directories.size(); ++index) {
            const auto& child = directory->directories[index];
            Folder next;
            next.key = child_index_key(folders[position].key, child.name);
            next.relative = folders[position].relative + child.name + fs::path::preferred_separator;
            next.directory = find_measured(result, next.key);
            if (filtering && extension.empty() && matches(child.name.data(), child.name.size()))
                found.push_back({folder, index, true, next.directory ? next.directory->total_bytes : 0, child.modified});
            folders.push_back(std::move(next));
        }
    }

    const auto name_of = [&](const Match& match) {
        const auto& directory = *folders[match.folder].directory;
        if (match.is_directory) return directory.directories[match.index].name;
        const auto& file = directory.files[match.index];
        return directory.names.substr(file.name_offset, file.name_length);
    };
    const bool ascending = options.sort.order == SortOrder::asc;
    const auto before = [&](const Match& left, const Match& right) {
        if (options.sort.key == SortKey::size && left.size != right.size)
            return ascending ? left.size < right.size : left.size > right.size;
        if (options.sort.key == SortKey::mtime) {
            if (left.modified.has_value() != right.modified.has_value()) return left.modified.has_value();
            if (left.modified && *left.modified != *right.modified)
                return ascending ? *left.modified < *right.modified : *left.modified > *right.modified;
        }
        const auto left_name = name_of(left), right_name = name_of(right);
        if (left_name != right_name)
            return options.sort.key == SortKey::name && !ascending ? right_name < left_name : left_name < right_name;
        return folders[left.folder].relative < folders[right.folder].relative;
    };

    result.matching_files = found.size();
    const PageRange range = open_page(root, found.size(), 0, max_files, options, result);
    if (check_cancelled(options, result)) return;
    // Only the shown page needs an order.
    std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(range.last), found.end(), before);
    for (size_t position = range.first; position < range.last; ++position) {
        const auto& match = found[position];
        const fs::path relative = folders[match.folder].relative + name_of(match);
        EntryInfo entry{match.is_directory ? "[DIR] " : "[FILE]", relative.u8string(), root / relative,
                        match.size, 0, false, SizeStatus::complete, match.modified};
        if (match.is_directory) {
            const auto directory = find_measured(result, child_index_key(folders[match.folder].key, name_of(match)));
            entry.size_status = directory ? directory->status : SizeStatus::unavailable;
            entry.files = directory ? directory->total_files : 0;
        }
        result.entries.push_back(std::move(entry));
    }
    close_page(root, range, 0, result);
}

ScanResult scan_tree_entries(const fs::path& requested_path,
                             const std::set<fs::path>& expanded_dirs,
                             int max_files, const ScanOptions& options) {
    if (max_files <= 0) throw std::invalid_argument("Page size must be positive.");
    ScanResult result;
    if (options.isolated_pagination) result.pagination_pages = options.pagination_pages;
    if (check_cancelled(options, result)) return result;
    fs::path root = requested_path;
    std::error_code error = injected_error(options, root, "root_status");
    fs::file_status root_status;
    if (!error) root_status = fs::symlink_status(root, error);
    if (check_cancelled(options, result)) return result;
    if (error) {
        record_issue(result, root, "root_status", error);
        result.status = ScanStatus::failed;
        return result;
    }
    if (fs::is_symlink(root_status) || is_directory_link(root)) {
        root = fs::canonical(root, error);
        if (check_cancelled(options, result)) return result;
        if (error) {
            record_issue(result, requested_path, "resolve_root_link", error);
            result.status = ScanStatus::failed;
            return result;
        }
    }
    const bool root_is_directory = fs::is_directory(root, error);
    if (check_cancelled(options, result)) return result;
    if (error || !root_is_directory) {
        record_issue(result, root, "directory_open", error ? error :
                     std::make_error_code(std::errc::not_a_directory));
        result.status = ScanStatus::failed;
        return result;
    }

    try {
        if (options.view == ScanView::files) append_flat_view(root, max_files, options, result);
        else append_directory(root, expanded_dirs, 0, max_files, options, result);
    } catch (const fs::filesystem_error& ex) {
        if (result.status != ScanStatus::cancelled) {
            record_issue(result, ex.path1().empty() ? root : ex.path1(), "scan", ex.code());
            if (result.entries.empty()) result.status = ScanStatus::failed;
        }
    } catch (...) {
        if (result.status != ScanStatus::cancelled) {
            record_issue(result, root, "scan", std::make_error_code(std::errc::io_error));
            if (result.entries.empty()) result.status = ScanStatus::failed;
        }
    }
    return result;
}

void build_tree_entries(const fs::path& path,
                        const std::set<fs::path>& expanded_dirs,
                        std::vector<EntryInfo>& out,
                        int depth,
                        int max_files,
                        const FileSizeReader& file_size_reader,
                        SortOptions sort) {
    ScanOptions options;
    options.file_size_reader = file_size_reader;
    options.sort = sort;
    auto result = scan_tree_entries(path, expanded_dirs, max_files, options);
    for (auto& entry : result.entries) {
        entry.depth += depth;
        out.push_back(std::move(entry));
    }
}

void expand_resto(const fs::path& path) { resto_state.resto_page[path]++; }

void prev_resto(const fs::path& path) {
    if (resto_state.resto_page[path] > 0) resto_state.resto_page[path]--;
}

void reset_resto(const fs::path& path) { resto_state.resto_page[path] = 0; }
void reset_resto_state() { resto_state.resto_page.clear(); }
void clear_tree_entries_cache() { reset_resto_state(); }

static bool keep_directory_state(const fs::path& path) {
    std::error_code error;
    const auto status = fs::symlink_status(path, error);
    if (error) {
        return error != std::errc::no_such_file_or_directory &&
               error != std::errc::not_a_directory;
    }
    return fs::is_directory(status) && !fs::is_symlink(status) && !is_directory_link(path);
}

void prune_tree_state(std::set<fs::path>& expanded_dirs) {
    for (auto it = expanded_dirs.begin(); it != expanded_dirs.end();) {
        if (!keep_directory_state(*it)) it = expanded_dirs.erase(it);
        else ++it;
    }
    for (auto it = resto_state.resto_page.begin(); it != resto_state.resto_page.end();) {
        if (!keep_directory_state(it->first)) it = resto_state.resto_page.erase(it);
        else ++it;
    }
}

int get_current_page(const fs::path& path) {
    auto it = resto_state.resto_page.find(path);
    return it != resto_state.resto_page.end() ? it->second : 0;
}

std::vector<EntryInfo> get_directory_entries(const fs::path& path, int depth) {
    static std::set<fs::path> expanded_dirs;
    std::vector<EntryInfo> result;
    build_tree_entries(path, expanded_dirs, result, depth, 30);
    return result;
}

std::set<fs::path>& get_expanded_dirs() {
    static std::set<fs::path> expanded_dirs;
    return expanded_dirs;
}

void forget_directory_sizes(const fs::path& path) {
    forget_indexed(path);
}

void clear_dir_size_cache() {
    clear_index();
    std::lock_guard<std::mutex> lock(cache_mutex);
    dir_size_cache.clear();
}

void commit_scan_cache(const ScanResult& result) {
    if (result.status == ScanStatus::cancelled || result.status == ScanStatus::failed) return;
    add_to_index(result.pending_index);
    std::lock_guard<std::mutex> lock(cache_mutex);
    for (const auto& item : result.pending_cache_updates) {
        if (item.status == SizeStatus::complete)
            dir_size_cache[item.path.lexically_normal()] = {item.bytes, item.status};
    }
}

std::map<fs::path, int> snapshot_resto_state() {
    return resto_state.resto_page;
}

void restore_resto_state(const std::map<fs::path, int>& pages) {
    resto_state.resto_page = pages;
}
