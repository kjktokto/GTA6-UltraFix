#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// SteamVdf — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct VdfNode {
    std::string value;
    std::vector<std::pair<std::string, VdfNode>> children;

    const VdfNode* find(std::string_view key) const;
    std::string stringValue(std::string_view key) const;
};

std::optional<VdfNode> parseVdf(std::string_view text, std::string* error = nullptr);

struct SteamAppInfo {
    std::string appId;
    std::string name;
    std::string installDir;
    std::filesystem::path gameDir;
    uint64_t sizeOnDisk = 0;
};

std::vector<std::filesystem::path> findSteamRoots();
std::vector<std::filesystem::path> readSteamLibraries(const std::filesystem::path& steamRoot);
std::vector<SteamAppInfo> readSteamApps(const std::filesystem::path& libraryPath);

} // namespace fgd
