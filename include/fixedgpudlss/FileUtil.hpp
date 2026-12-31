#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// FileUtil — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd::fsutil {

namespace fs = std::filesystem;

bool exists(const fs::path& path);
bool isRegularFile(const fs::path& path);
bool isDirectory(const fs::path& path);

std::optional<std::string> readFile(const fs::path& path);
bool writeFile(const fs::path& path, std::string_view data, bool createParents = true);
bool writeFileAtomic(const fs::path& path, std::string_view data);
bool copyFile(const fs::path& from, const fs::path& to, bool overwrite = true);
bool removeFile(const fs::path& path);
bool removeTree(const fs::path& path);
bool createDirectories(const fs::path& path);
std::string sha256File(const fs::path& path);

std::string formatBytes(uint64_t bytes);
std::string expandUser(const std::string& input);

std::vector<fs::path> listDirectory(const fs::path& dir);
std::vector<fs::path> listFilesRecursive(const fs::path& dir, int maxDepth, const std::vector<std::string>& extensions = {});

} // namespace fgd::fsutil
