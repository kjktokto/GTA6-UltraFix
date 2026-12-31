#include "fixedgpudlss/Platform.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

#include "fixedgpudlss/StringUtil.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <sys/utsname.h>
#include <unistd.h>
#endif

// Unit: Platform. See include/fixedgpudlss/Platform.hpp for the contract.
namespace fgd {

namespace {

PlatformInfo gInfo;
bool gInitialized = false;
bool gHasOverride = false;
std::filesystem::path gConfigOverride;
std::filesystem::path gDataOverride;

std::filesystem::path envPath(const char* name) {
    const char* v = std::getenv(name);
    return v && *v ? std::filesystem::path(v) : std::filesystem::path();
}

std::string readSmallFile(const std::filesystem::path& p) {
    std::ifstream in(p);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string linuxOsName() {
    const std::string text = readSmallFile("/etc/os-release");
    for (const auto& line : str::split(text, '\n')) {
        if (str::startsWith(line, "PRETTY_NAME=")) {
            std::string value = line.substr(12);
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                value = value.substr(1, value.size() - 2);
            }
            return value;
        }
    }
    return "Linux";
}

PlatformInfo buildInfo() {
    PlatformInfo info;
#ifdef _WIN32
    info.osName = "Windows";
    info.osFamily = "windows";
    info.home = envPath("USERPROFILE");
    if (info.home.empty()) info.home = "C:/Users/Default";
    auto appdata = envPath("APPDATA");
    auto local = envPath("LOCALAPPDATA");
    info.configDir = appdata.empty() ? (info.home / "AppData/Roaming") : appdata;
    info.configDir /= "FixedGPUDLss";
    info.dataDir = local.empty() ? (info.home / "AppData/Local") : local;
    info.dataDir /= "FixedGPUDLss";
    info.cacheDir = info.dataDir / "cache";
    info.arch = "x86_64";
    char host[256] = {};
    DWORD size = sizeof(host);
    if (GetComputerNameA(host, &size)) info.hostname = host;
    char exe[4096] = {};
    if (GetModuleFileNameA(nullptr, exe, sizeof(exe))) {
        info.exeDir = std::filesystem::path(exe).parent_path();
    }
#else
    info.osName = linuxOsName();
#ifdef __APPLE__
    info.osFamily = "macos";
#else
    info.osFamily = "linux";
#endif
    info.home = envPath("HOME");
    if (info.home.empty()) info.home = "/";
    auto xdgConfig = envPath("XDG_CONFIG_HOME");
    auto xdgData = envPath("XDG_DATA_HOME");
    auto xdgCache = envPath("XDG_CACHE_HOME");
    info.configDir = (xdgConfig.empty() ? (info.home / ".config") : xdgConfig) / "fixedgpudlss";
    info.dataDir = (xdgData.empty() ? (info.home / ".local/share") : xdgData) / "fixedgpudlss";
    info.cacheDir = (xdgCache.empty() ? (info.home / ".cache") : xdgCache) / "fixedgpudlss";
    struct utsname uts {};
    if (uname(&uts) == 0) {
        info.kernel = uts.release;
        info.arch = uts.machine;
    }
    char host[256] = {};
    if (gethostname(host, sizeof(host)) == 0) info.hostname = host;
    std::error_code ec;
    auto self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) info.exeDir = self.parent_path();
    else info.exeDir = std::filesystem::current_path(ec);
#endif
    if (gHasOverride && !gConfigOverride.empty()) info.configDir = gConfigOverride;
    if (gHasOverride && !gDataOverride.empty()) info.dataDir = gDataOverride;
    if (info.exeDir.empty()) {
        std::error_code ec;
        info.exeDir = std::filesystem::current_path(ec);
    }
    return info;
}

} // namespace

void setDirectoryOverrides(const std::filesystem::path& configDir,
                           const std::filesystem::path& dataDir) {
    gConfigOverride = configDir;
    gDataOverride = dataDir;
    gHasOverride = true;
    gInitialized = false;
}

const PlatformInfo& platformInfo() {
    if (!gInitialized) {
        gInfo = buildInfo();
        gInitialized = true;
    }
    return gInfo;
}

std::vector<std::string> runningProcessNames() {
    std::vector<std::string> names;
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return names;
    PROCESSENTRY32W entry;
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            char buf[260];
            WideCharToMultiByte(CP_UTF8, 0, entry.szExeFile, -1, buf, sizeof(buf), nullptr, nullptr);
            names.emplace_back(buf);
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
#else
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", ec)) {
        if (ec) break;
        const std::string name = entry.path().filename().string();
        if (name.empty()) continue;
        if (!std::all_of(name.begin(), name.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) continue;
        std::ifstream comm(entry.path() / "comm");
        std::string line;
        if (std::getline(comm, line)) {
            names.push_back(str::trim(line));
        }
    }
    std::sort(names.begin(), names.end());
#endif
    return names;
}

std::vector<DisplayInfo> detectDisplays() {
    std::vector<DisplayInfo> displays;
#ifndef _WIN32
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/drm", ec)) {
        if (ec) break;
        const std::string name = entry.path().filename().string();
        if (name.find('-') == std::string::npos) continue;
        DisplayInfo d;
        d.name = name;
        const std::string status = readSmallFile(entry.path() / "status");
        d.status = str::trim(status);
        if (d.status.empty()) d.status = "unknown";
        std::error_code hdrEc;
        d.hdrMetadataPresent = std::filesystem::exists(entry.path() / "hdr_output_metadata", hdrEc) &&
                               std::filesystem::file_size(entry.path() / "hdr_output_metadata", hdrEc) > 0 &&
                               !hdrEc;
        displays.push_back(d);
    }
#else
    DisplayInfo d;
    d.name = "Windows display";
    d.status = "active";
    displays.push_back(d);
#endif
    return displays;
}

std::string getEnvVar(const std::string& name, const std::string& fallback) {
    const char* v = std::getenv(name.c_str());
    return v && *v ? std::string(v) : fallback;
}

bool isSteamDeckLike() {
    if (!getEnvVar("SteamDeck").empty()) return true;
    const std::string product = readSmallFile("/sys/class/dmi/id/product_name");
    return str::containsCi(product, "Jupiter") || str::containsCi(product, "Galileo");
}

} // namespace fgd
