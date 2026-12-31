#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Platform — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct PlatformInfo {
    std::string osName;
    std::string osFamily; // windows | linux | macos | unknown
    std::string kernel;
    std::string hostname;
    std::string arch;
    std::filesystem::path home;
    std::filesystem::path configDir;
    std::filesystem::path dataDir;
    std::filesystem::path cacheDir;
    std::filesystem::path exeDir;
};

struct DisplayInfo {
    std::string name;
    std::string status;
    bool hdrMetadataPresent = false;
};

void setDirectoryOverrides(const std::filesystem::path& configDir,
                           const std::filesystem::path& dataDir);
const PlatformInfo& platformInfo();
std::vector<std::string> runningProcessNames();
std::vector<DisplayInfo> detectDisplays();
std::string getEnvVar(const std::string& name, const std::string& fallback = "");
bool isSteamDeckLike();

} // namespace fgd
