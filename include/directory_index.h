#pragma once
#include "file_utils.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

using NativeString = std::filesystem::path::string_type;

// One measured directory: its own files and the totals of everything below it.
// File names share one string because an index can hold millions of them.
struct IndexedDirectory {
    struct File {
        std::uint32_t name_offset = 0;
        std::uint32_t name_length = 0;
        std::uintmax_t size = 0;
        std::optional<std::filesystem::file_time_type> modified;
    };
    struct Child {
        NativeString name;
        std::optional<std::filesystem::file_time_type> modified;
    };
    NativeString names;
    std::vector<File> files;
    std::vector<Child> directories; // links are not included
    std::uintmax_t total_bytes = 0;
    std::uintmax_t total_files = 0;
    SizeStatus status = SizeStatus::complete;
    std::vector<ScanIssue> issues; // problems of this directory, not of its children
};

using IndexedDirectoryPtr = std::shared_ptr<const IndexedDirectory>;
using DirectoryIndex = std::unordered_map<NativeString, IndexedDirectoryPtr>;

// Absolute spelling shared by every way of naming a directory.
NativeString index_key(const std::filesystem::path& path);
NativeString child_index_key(const NativeString& parent, const NativeString& name);

// The index shared by all scans. Safe to call from several threads.
IndexedDirectoryPtr find_indexed(const NativeString& key);
void add_to_index(const DirectoryIndex& measured);
void clear_index();
// Forgets a directory, what it contains and the totals of its parents, so that the
// next scan only reads those again.
void forget_indexed(const std::filesystem::path& path);
