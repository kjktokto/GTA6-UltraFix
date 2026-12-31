#include "fixedgpudlss/ProfileStore.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>
#include <utility>

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/Log.hpp"
#include "fixedgpudlss/Platform.hpp"
#include "fixedgpudlss/StringUtil.hpp"

// Unit: ProfileStore. See include/fixedgpudlss/ProfileStore.hpp for the contract.
namespace fgd {

namespace fs = std::filesystem;

namespace {

std::vector<std::string> parsePlatforms(const Json& item, const std::string& profileId) {
    std::vector<std::string> platforms;
    if (!item.contains("platforms")) return platforms;
    const Json& node = item.at("platforms");
    if (!node.isArray()) {
        logWarn("profile '" + profileId + "': 'platforms' must be an array; ignoring it");
        return platforms;
    }
    for (const Json& entry : node.arrayItems()) {
        const std::string value = str::lower(entry.asString());
        if (value.empty()) continue;
        if (value == "all") return {};
        if (value != "linux" && value != "windows" && value != "macos") {
            logWarn("profile '" + profileId + "': unknown platform '" + value + "' ignored");
            continue;
        }
        if (std::find(platforms.begin(), platforms.end(), value) == platforms.end()) {
            platforms.push_back(value);
        }
    }
    return platforms;
}

} // namespace

bool ProfileStore::parseProfile(const Json& root, Profile& out, std::string* error) {
    if (!root.isObject()) {
        if (error) *error = "profile must be a JSON object";
        return false;
    }
    out = Profile{};
    out.id = root.at("id").asString();
    out.name = root.at("name").asString();
    out.description = root.at("description").asString();
    out.category = root.at("category").asStringOr("general");
    if (out.id.empty()) {
        if (error) *error = "profile is missing 'id'";
        return false;
    }
    for (unsigned char c : out.id) {
        if (!std::isalnum(c) && c != '_' && c != '-' && c != '.') {
            if (error) *error = "profile id '" + out.id + "' may only contain letters, digits, '_', '-' and '.'";
            return false;
        }
    }
    if (out.name.empty()) out.name = out.id;
    const Json& actions = root.at("actions");
    if (!actions.isArray()) {
        if (error) *error = "profile '" + out.id + "' is missing an actions array";
        return false;
    }
    for (const Json& item : actions.arrayItems()) {
        if (!item.isObject()) {
            if (error) *error = "profile '" + out.id + "' has a non-object action";
            return false;
        }
        FixAction action;
        action.type = item.at("type").asStringOr("write_file");
        action.target = item.at("target").asString();
        action.source = item.at("source").asString();
        action.content = item.at("content").asString();
        action.description = item.at("description").asString();
        action.mode = item.at("mode").asStringOr(action.type == "write_file" ? "managed_block"
                                                : action.type == "copy_file" ? "replace"
                                                                             : "");
        action.platforms = parsePlatforms(item, out.id);

        if (action.type == "write_file") {
            if (action.target.empty() || action.content.empty()) {
                if (error) *error = "profile '" + out.id + "' write_file action needs target and content";
                return false;
            }
            if (action.mode != "replace" && action.mode != "managed_block") {
                if (error) *error = "profile '" + out.id + "' has unsupported mode '" + action.mode + "'";
                return false;
            }
        } else if (action.type == "copy_file") {
            if (action.target.empty() || action.source.empty()) {
                if (error) *error = "profile '" + out.id + "' copy_file action needs target and source";
                return false;
            }
            // Copied files are whole-file assets and are never merged into existing files.
            action.mode = "replace";
        } else if (action.type == "note") {
            action.mode.clear();
        } else {
            if (error) *error = "profile '" + out.id + "' has unsupported action type '" + action.type + "'";
            return false;
        }
        out.actions.push_back(std::move(action));
    }
    return true;
}

ProfileStore::ProfileStore() {
    reload();
}

void ProfileStore::reload() {
    profiles_.clear();
    const PlatformInfo& info = platformInfo();
    std::vector<fs::path> dirs;

    auto addDir = [&](const fs::path& p, bool mustExist) {
        if (p.empty()) return;
        std::error_code ec;
        if (!fs::is_directory(p, ec)) {
            if (mustExist) logWarn("profiles: directory does not exist: " + p.string());
            return;
        }
        const fs::path canonical = fs::weakly_canonical(p, ec);
        const fs::path chosen = ec ? p : canonical;
        const std::string key = str::lower(chosen.string());
        for (const auto& existing : dirs) {
            std::error_code ec2;
            if (str::lower(fs::weakly_canonical(existing, ec2).string()) == key) return;
        }
        dirs.push_back(chosen);
    };

    // Lowest precedence first: later directories replace profiles with the same id.
#ifdef FGD_SOURCE_DIR
    addDir(fs::path(FGD_SOURCE_DIR) / "config" / "profiles", false);
#endif
    std::error_code cwdEc;
    const fs::path cwd = fs::current_path(cwdEc);
    if (!cwdEc) addDir(cwd / "config" / "profiles", false);
    addDir(info.exeDir / "profiles", false);
    addDir(info.exeDir / ".." / "share" / "fixedgpudlss" / "profiles", false);
    addDir(info.exeDir / ".." / "share" / "FixedGPUDLSS" / "profiles", false);
    addDir(info.configDir / "profiles", false);
    const std::string envDir = getEnvVar("FGD_PROFILES_DIR");
    if (!envDir.empty()) addDir(fs::path(envDir), true);

    std::vector<std::string> warnings;
    for (const auto& dir : dirs) {
        loadFromDirectory(dir, &warnings);
    }
    if (profiles_.empty()) {
        loadBuiltinFallbacks();
        warnings.push_back("no profile files found; using minimal built-in fallbacks");
    }
    for (const auto& warning : warnings) logWarn("profiles: " + warning);
    std::sort(profiles_.begin(), profiles_.end(), [](const Profile& a, const Profile& b) {
        return a.id < b.id;
    });
}

bool ProfileStore::loadFromDirectory(const fs::path& dir, std::vector<std::string>* warnings) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        std::error_code entryEc;
        if (entry.is_regular_file(entryEc) && str::lower(entry.path().extension().string()) == ".json") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    bool loadedAny = false;
    for (const auto& file : files) {
        auto text = fsutil::readFile(file);
        if (!text) {
            if (warnings) warnings->push_back("cannot read " + file.string());
            continue;
        }
        std::string parseError;
        const Json root = Json::parse(*text, &parseError);
        if (!parseError.empty()) {
            if (warnings) warnings->push_back(file.filename().string() + ": " + parseError);
            continue;
        }
        Profile profile;
        std::string profileError;
        if (!parseProfile(root, profile, &profileError)) {
            if (warnings) warnings->push_back(file.filename().string() + ": " + profileError);
            continue;
        }
        auto it = std::find_if(profiles_.begin(), profiles_.end(), [&](const Profile& p) {
            return p.id == profile.id;
        });
        if (it != profiles_.end()) *it = std::move(profile);
        else profiles_.push_back(std::move(profile));
        loadedAny = true;
    }
    return loadedAny;
}

const Profile* ProfileStore::find(const std::string& id) const {
    for (const auto& profile : profiles_) {
        if (profile.id == id) return &profile;
    }
    return nullptr;
}

void ProfileStore::loadBuiltinFallbacks() {
    // Minimal safety net when config/profiles is not installed. The full curated set
    // lives in config/profiles/*.json and is normally loaded from disk.
    Profile universal;
    universal.id = "universal_safe";
    universal.name = "Universal Safe (built-in)";
    universal.description = "Minimal CAS sharpening fallback that works on every GPU.";
    universal.category = "universal";

    FixAction dxvk;
    dxvk.type = "write_file";
    dxvk.target = "${EXE_DIR}/dxvk.conf";
    dxvk.content = "d3d11.samplerAnisotropy = 8\nd3d9.samplerAnisotropy = 8\ndxgi.maxFrameLatency = 1\n";
    dxvk.mode = "managed_block";
    dxvk.description = "Managed block in dxvk.conf (mild anisotropic filtering and low latency).";

    FixAction vk;
    vk.type = "write_file";
    vk.target = "${GAME_DIR}/fixedgpudlss-vkbasalt.conf";
    vk.content = "effects = cas\ncasSharpness = ${CAS_SHARPNESS}\nenableOnLaunch = True\ntoggleKey = Home\n";
    vk.mode = "replace";
    vk.description = "Dedicated vkBasalt CAS config (does not touch an existing vkBasalt.conf).";
    vk.platforms = {"linux"};

    FixAction env;
    env.type = "write_file";
    env.target = "${GAME_DIR}/fixedgpudlss.env";
    env.content = "ENABLE_VKBASALT=1\nVKBASALT_CONFIG_FILE=${VKBASALT_CONFIG_QUOTED}\n"
                  "DXVK_CONFIG_FILE=${DXVK_CONFIG_QUOTED}\n";
    env.mode = "replace";
    env.description = "Environment file consumed by the launcher script / Steam launch options.";
    env.platforms = {"linux"};

    FixAction note;
    note.type = "note";
    note.content = "Steam (Linux/Proton) launch options: ENABLE_VKBASALT=1 "
                   "VKBASALT_CONFIG_FILE=${VKBASALT_CONFIG_QUOTED} "
                   "DXVK_CONFIG_FILE=${DXVK_CONFIG_QUOTED} %command%";
    note.platforms = {"linux"};

    universal.actions = {dxvk, vk, env, note};
    profiles_ = {std::move(universal)};
}

} // namespace fgd
