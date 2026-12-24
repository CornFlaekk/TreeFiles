#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

// Suggests folders for a path that is being typed. Each listed directory is read
// once and kept while the object lives.
class PathSuggestions {
public:
    // `home` also offers its folders while the text has no separator; may be empty.
    PathSuggestions(std::filesystem::path root, std::filesystem::path home);
    // UTF-8 texts that can replace `typed`: names that start with its last part come
    // before names that only contain it.
    std::vector<std::string> suggest(const std::string& typed);
    // True when the text already names a directory.
    bool names_directory(const std::string& typed) const;
private:
    const std::vector<std::string>& folders(const std::filesystem::path& directory);
    std::filesystem::path root_;
    std::filesystem::path home_;
    std::map<std::filesystem::path, std::vector<std::string>> cache_;
};
