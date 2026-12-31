#include "fixedgpudlss/GameScanner.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/PeInspector.hpp"
#include "fixedgpudlss/Platform.hpp"
#include "fixedgpudlss/SteamVdf.hpp"
#include "fixedgpudlss/StringUtil.hpp"
#include "fixedgpudlss/UpscalerInventory.hpp"

// Unit: GameScanner. See include/fixedgpudlss/GameScanner.hpp for the contract.
namespace fgd {

namespace fs = std::filesystem;

namespace {

bool looksLikeJunkExe(const std::string& filename) {
    const std::string lower = str::lower(filename);
    static const char* const junk[] = {
        "unins", "vcredist", "dxsetup", "dxwebsetup", "setup", "install", "crash",
        "oalinst", "dotnet", "python", "redist", "update", "updater", "launcher_installer",
    };
    for (const char* needle : junk) {
        if (lower.find(needle) != std::string::npos) return true;
    }
    return false;
}

std::string findLikelyExe(const fs::path& gameDir) {
    std::error_code ec;
    if (!fs::is_directory(gameDir, ec)) return {};
    std::string best;
    int bestScore = -100000;
    fs::recursive_directory_iterator it(gameDir, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it.depth() > 2) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_symlink(ec) || !it->is_regular_file(ec)) continue;
        const fs::path p = it->path();
        if (str::lower(p.extension().string()) != ".exe") continue;
        const std::string filename = p.filename().string();
        if (looksLikeJunkExe(filename)) continue;
        std::error_code sizeEc;
        const auto size = fs::file_size(p, sizeEc);
        int score = 100 - static_cast<int>(it.depth()) * 20;
        std::string lowerPath = str::lower(p.string());
        if (lowerPath.find("binaries/win64") != std::string::npos || lowerPath.find("bin/x64") != std::string::npos)
            score += 40;
        if (lowerPath.find("shipping") != std::string::npos) score += 30;
        if (lowerPath.find("game") != std::string::npos) score += 10;
        if (!sizeEc) score += static_cast<int>(std::min<uint64_t>(size / (1024 * 1024), 100));
        if (score > bestScore) {
            bestScore = score;
            best = p.string();
        }
    }
    return best;
}

void detectEngineAndApis(GameEntry& game) {
    const fs::path dir(game.installDir);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    bool dx11 = false, dx12 = false, vulkan = false, unity = false, unityIl2cpp = false, unreal = false, godot = false;
    int visited = 0;
    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end && visited < 8000; it.increment(ec)) {
        if (it->depth() > 4) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        ++visited;
        const std::string filename = str::lower(it->path().filename().string());
        const std::string full = str::lower(it->path().string());
        if (filename == "d3d11.dll") dx11 = true;
        if (filename == "d3d12.dll" || filename == "d3d12core.dll") dx12 = true;
        if (filename == "vulkan-1.dll" || filename == "libvulkan.so.1") vulkan = true;
        if (filename == "unityplayer.dll") unity = true;
        if (filename == "gameassembly.dll") unityIl2cpp = true;
        if (filename.size() > 4 && str::endsWith(filename, ".pck")) godot = true;
        if (full.find("engine/binaries") != std::string::npos || str::endsWith(filename, "-win64-shipping.exe") ||
            str::endsWith(filename, "-win32-shipping.exe"))
            unreal = true;
    }
    if (dx12) game.apis.push_back("DirectX 12");
    if (dx11) game.apis.push_back("DirectX 11");
    if (vulkan) game.apis.push_back("Vulkan");
    if (game.proton && game.apis.empty()) game.apis.push_back("Proton/Wine");
    if (unreal) game.engine = "Unreal Engine";
    else if (unityIl2cpp) game.engine = "Unity (IL2CPP)";
    else if (unity) game.engine = "Unity";
    else if (godot) game.engine = "Godot";
}

void fillGame(GameEntry& game) {
    game.exePath = findLikelyExe(game.installDir);
    if (!game.exePath.empty()) {
        const PeInfo pe = inspectPe(game.exePath);
        game.exeArch = pe.arch;
    }
    detectEngineAndApis(game);
    refreshGameUpscalers(game);
}

std::string readYamlScalar(const std::string& line, const std::string& key) {
    const std::string trimmed = str::trim(line);
    if (!str::startsWith(trimmed, key + ":")) return {};
    std::string value = str::trim(trimmed.substr(key.size() + 1));
    if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                              (value.front() == '\'' && value.back() == '\''))) {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

void scanLutris(GameScanResult& result) {
    const PlatformInfo& info = platformInfo();
    std::vector<fs::path> dirs = {
        info.home / ".config/lutris/games",
        fs::path(getEnvVar("XDG_CONFIG_HOME", (info.home / ".config").string())) / "lutris/games",
    };
    std::error_code ec;
    for (const auto& dir : dirs) {
        if (!fs::is_directory(dir, ec)) continue;
        const size_t before = result.games.size();
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc)) continue;
            const std::string ext = str::lower(entry.path().extension().string());
            if (ext != ".yml" && ext != ".yaml") continue;
            auto text = fsutil::readFile(entry.path());
            if (!text) continue;
            std::string name, exe, directory, prefix, appid;
            for (const auto& rawLine : str::split(*text, '\n')) {
                if (auto v = readYamlScalar(rawLine, "name"); !v.empty()) name = v;
                else if (auto v1 = readYamlScalar(rawLine, "game"); !v1.empty() && name.empty()) name = v1;
                else if (auto v2 = readYamlScalar(rawLine, "exe"); !v2.empty()) exe = v2;
                else if (auto v3 = readYamlScalar(rawLine, "directory"); !v3.empty()) directory = v3;
                else if (auto v3b = readYamlScalar(rawLine, "working_dir"); !v3b.empty() && directory.empty()) directory = v3b;
                else if (auto v4 = readYamlScalar(rawLine, "prefix"); !v4.empty()) prefix = v4;
                else if (auto v5 = readYamlScalar(rawLine, "appid"); !v5.empty()) appid = v5;
            }
            prefix = fsutil::expandUser(prefix);
            directory = fsutil::expandUser(directory);
            exe = fsutil::expandUser(exe);
            fs::path gameDir;
            if (!directory.empty() && fsutil::isDirectory(directory)) gameDir = directory;
            else if (!exe.empty() && fsutil::isRegularFile(exe)) gameDir = fs::path(exe).parent_path();
            if (gameDir.empty()) continue;

            const std::string installKey = str::lower(gameDir.string());
            bool duplicate = false;
            for (const auto& existing : result.games) {
                if (str::lower(existing.installDir) == installKey) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) continue;

            GameEntry game;
            game.appId = "lutris:" + (appid.empty() ? str::slugify(entry.path().stem().string()) : appid);
            game.name = name.empty() ? entry.path().stem().string() : name;
            game.source = "lutris";
            game.installDir = gameDir.string();
            if (!prefix.empty()) game.prefixDir = prefix;
            game.proton = !prefix.empty();
            // fillGame() will replace this if a better candidate is found in the install dir.
            game.exePath = exe;
            fillGame(game);
            if (game.exePath.empty()) game.exePath = exe;
            result.games.push_back(std::move(game));
        }
        if (result.games.size() > before) break;
    }
}

} // namespace

void refreshGameUpscalers(GameEntry& game) {
    game.upscalers = scanUpscalerDirectory(game.installDir, 6);
}

GameEntry scanManualDirectory(const fs::path& dir) {
    GameEntry game;
    std::error_code ec;
    const fs::path absolute = fs::weakly_canonical(dir, ec);
    const fs::path chosen = ec ? dir : absolute;
    game.name = chosen.filename().string();
    if (game.name.empty()) game.name = "Manual game";
    game.appId = "manual:" + str::slugify(game.name);
    game.source = "manual";
    game.installDir = chosen.string();
    fillGame(game);
    return game;
}

GameScanResult scanAllGames(const fs::path& extraDir) {
    GameScanResult result;
    std::vector<std::string> seenDirs;

    auto addGame = [&](GameEntry game) {
        fillGame(game);
        const std::string key = str::lower(game.installDir);
        if (std::find(seenDirs.begin(), seenDirs.end(), key) != seenDirs.end()) return;
        seenDirs.push_back(key);
        result.games.push_back(std::move(game));
    };

    const auto steamRoots = findSteamRoots();
    if (steamRoots.empty()) {
        result.warnings.push_back("No Steam installation found (checked ~/.steam, ~/.local/share/Steam, Flatpak and snap).");
    }
    for (const auto& root : steamRoots) {
        for (const auto& library : readSteamLibraries(root)) {
            const fs::path steamapps = library.filename() == "steamapps" ? library : library / "steamapps";
            const auto apps = readSteamApps(library);
            for (const auto& app : apps) {
                GameEntry game;
                game.appId = app.appId;
                game.name = app.name;
                game.source = "steam";
                game.installDir = app.gameDir.string();
                const fs::path compat = steamapps / "compatdata" / app.appId / "pfx";
                std::error_code ec;
                if (fs::is_directory(compat, ec)) {
                    game.prefixDir = compat.string();
                    game.proton = true;
                }
                addGame(std::move(game));
            }
        }
    }

    scanLutris(result);

    if (!extraDir.empty()) {
        std::error_code ec;
        if (!fs::is_directory(extraDir, ec)) {
            result.warnings.push_back("Requested scan directory does not exist: " + extraDir.string());
        } else {
            addGame(scanManualDirectory(extraDir));
        }
    }

    std::sort(result.games.begin(), result.games.end(), [](const GameEntry& a, const GameEntry& b) {
        if (a.name != b.name) return str::lower(a.name) < str::lower(b.name);
        return a.appId < b.appId;
    });
    return result;
}

} // namespace fgd
