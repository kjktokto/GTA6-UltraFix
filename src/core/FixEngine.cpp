#include "fixedgpudlss/FixEngine.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <utility>

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/Json.hpp"
#include "fixedgpudlss/Log.hpp"
#include "fixedgpudlss/Platform.hpp"
#include "fixedgpudlss/StringUtil.hpp"

// Unit: FixEngine. See include/fixedgpudlss/FixEngine.hpp for the contract.
namespace fgd {

namespace fs = std::filesystem;

namespace {

constexpr const char* kStartMarker = "# >>> FixedGPUDLSS ";
constexpr const char* kEndMarker = "# <<< FixedGPUDLSS ";
constexpr const char* kEndSuffix = " <<<";
constexpr uint64_t kMaxCopiedAssetBytes = 32ull * 1024ull * 1024ull;

bool resolveTemplate(const std::string& input, const std::map<std::string, std::string>& vars,
                     std::string& output, std::string& missingKey) {
    output = input;
    for (const auto& [key, value] : vars) {
        output = str::replaceAll(output, "${" + key + "}", value);
    }
    const size_t open = output.find("${");
    if (open != std::string::npos) {
        const size_t close = output.find('}', open + 2);
        missingKey = close == std::string::npos ? output.substr(open) : output.substr(open, close - open + 1);
        return false;
    }
    return true;
}

std::string normalizedPathString(const fs::path& p) {
    std::string s = p.lexically_normal().generic_string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
#ifdef _WIN32
    return str::lower(s);
#else
    return s;
#endif
}

bool pathIsWithin(const fs::path& root, const fs::path& target) {
    if (root.empty()) return false;
    const std::string r = normalizedPathString(root);
    const std::string t = normalizedPathString(target);
    if (t == r) return true;
    if (r == "/") return t.size() > 1 && t.front() == '/';
    return t.size() > r.size() && t.compare(0, r.size(), r) == 0 && t[r.size()] == '/';
}

fs::path canonicalish(const fs::path& path) {
    std::error_code ec;
    fs::path absolute = fs::absolute(path, ec);
    if (ec) absolute = path;
    fs::path canonical = fs::weakly_canonical(absolute, ec);
    return ec ? absolute.lexically_normal() : canonical;
}

fs::path gameExeDir(const GameEntry& game) {
    if (!game.exePath.empty()) {
        const fs::path exe(game.exePath);
        if (fsutil::isRegularFile(exe)) return exe.parent_path();
        if (exe.has_parent_path() && fsutil::isDirectory(exe.parent_path())) return exe.parent_path();
    }
    return fs::path(game.installDir);
}

std::vector<fs::path> assetRootCandidates() {
    const PlatformInfo& info = platformInfo();
    std::vector<fs::path> roots;
    const std::string envDir = getEnvVar("FGD_ASSETS_DIR");
    if (!envDir.empty()) roots.emplace_back(envDir);
    roots.push_back(info.exeDir / ".." / "share" / "fixedgpudlss" / "assets");
    roots.push_back(info.exeDir / "assets");
    roots.push_back(info.exeDir / ".." / "share" / "FixedGPUDLSS" / "assets");
#ifdef FGD_SOURCE_DIR
    roots.push_back(fs::path(FGD_SOURCE_DIR) / "assets");
#endif
    std::error_code cwdEc;
    const fs::path cwd = fs::current_path(cwdEc);
    if (!cwdEc) roots.push_back(cwd / "assets");
    roots.push_back(info.configDir / "assets");
    return roots;
}

fs::path findAssetRoot() {
    std::vector<fs::path> candidates = assetRootCandidates();
    if (!candidates.empty() && !getEnvVar("FGD_ASSETS_DIR").empty()) {
        // An explicit override wins even if it is currently broken, so the resulting
        // error message points at the path the user asked for.
        return canonicalish(candidates.front());
    }
    for (const auto& root : candidates) {
        if (fsutil::isDirectory(root)) return canonicalish(root);
    }
    if (!candidates.empty()) return canonicalish(candidates.front());
    return {};
}

bool sourceIsAllowedAsset(const fs::path& source) {
    if (!source.is_absolute()) return false;
    const fs::path normalized = canonicalish(source);
    for (const auto& root : assetRootCandidates()) {
        if (pathIsWithin(canonicalish(root), normalized)) return true;
    }
    return false;
}

bool actionAppliesToPlatform(const FixAction& action) {
    if (action.platforms.empty()) return true;
    const std::string& family = platformInfo().osFamily;
    for (const auto& platform : action.platforms) {
        if (platform == "all" || platform == family) return true;
    }
    return false;
}

bool allowedTarget(const GameEntry& game, const fs::path& target) {
    if (!target.is_absolute()) return false;
    const PlatformInfo& info = platformInfo();
    if (pathIsWithin(game.installDir, target)) return true;
    if (!game.prefixDir.empty() && pathIsWithin(game.prefixDir, target)) return true;
    if (pathIsWithin(info.dataDir, target)) return true;
    if (pathIsWithin(info.configDir, target)) return true;
    return false;
}

std::string applyManagedBlock(const std::string& existing, const std::string& profileId,
                              const std::string& content) {
    const std::string start = std::string(kStartMarker) + profileId + " >>>";
    const std::string end = std::string(kEndMarker) + profileId + kEndSuffix;
    std::string body = content;
    if (!body.empty() && body.back() != '\n') body.push_back('\n');
    const std::string block = start + "\n" + body + end + "\n";

    const size_t sPos = existing.find(start);
    if (sPos != std::string::npos) {
        size_t ePos = existing.find(end, sPos + start.size());
        if (ePos != std::string::npos) {
            ePos += end.size();
            if (ePos < existing.size() && existing[ePos] == '\n') ++ePos;
            return existing.substr(0, sPos) + block + existing.substr(ePos);
        }
        // An unterminated managed block is replaced from its opening marker to the end.
        return existing.substr(0, sPos) + block;
    }
    if (existing.empty()) return block;
    std::string out = existing;
    if (out.back() != '\n') out.push_back('\n');
    out += block;
    return out;
}

fs::path statePath() {
    return platformInfo().dataDir / "state.json";
}

Json loadState() {
    auto text = fsutil::readFile(statePath());
    if (text) {
        std::string err;
        Json root = Json::parse(*text, &err);
        if (err.empty() && root.isObject() && root.at("entries").isArray()) return root;
    }
    Json root = Json::object();
    root["schema"] = 1;
    root["entries"] = Json::array();
    return root;
}

bool saveState(const Json& state) {
    return fsutil::writeFileAtomic(statePath(), state.dump(2) + "\n");
}

Json appliedToJson(const AppliedEntry& e) {
    Json j = Json::object();
    j["gameId"] = e.gameId;
    j["gameName"] = e.gameName;
    j["profileId"] = e.profileId;
    j["target"] = e.target;
    j["backupPath"] = e.backupPath;
    j["existed"] = e.existed;
    j["mode"] = e.mode;
    j["timestamp"] = static_cast<int64_t>(e.timestamp);
    return j;
}

bool jsonToApplied(const Json& j, AppliedEntry& e) {
    if (!j.isObject()) return false;
    e.gameId = j.at("gameId").asString();
    e.gameName = j.at("gameName").asString();
    e.profileId = j.at("profileId").asString();
    e.target = j.at("target").asString();
    e.backupPath = j.at("backupPath").asString();
    e.existed = j.at("existed").asBool();
    e.mode = j.at("mode").asString();
    e.timestamp = j.at("timestamp").asInt();
    return !e.target.empty();
}

void appendStateEntry(const AppliedEntry& entry) {
    Json state = loadState();
    state["entries"].push(appliedToJson(entry));
    if (!saveState(state)) logWarn("could not write state file: " + statePath().string());
}

fs::path uniqueBackupDir(const std::string& gameId) {
    static std::atomic<uint64_t> counter{0};
    const auto stamp = static_cast<long long>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    const uint64_t sequence = counter.fetch_add(1, std::memory_order_relaxed);
    return platformInfo().dataDir / "backups" /
           (std::to_string(stamp) + "-" + std::to_string(sequence) + "-" + str::slugify(gameId));
}

std::vector<std::string> revertWhere(const std::function<bool(const AppliedEntry&)>& predicate) {
    std::vector<std::string> messages;
    Json state = loadState();
    const Json entriesCopy = state.at("entries");
    Json kept = Json::array();
    std::vector<AppliedEntry> toRevert;
    for (const Json& item : entriesCopy.arrayItems()) {
        AppliedEntry e;
        if (!jsonToApplied(item, e)) continue;
        if (predicate(e)) toRevert.push_back(e);
        else kept.push(appliedToJson(e));
    }
    if (toRevert.empty()) {
        messages.push_back("nothing to revert");
        return messages;
    }
    for (auto it = toRevert.rbegin(); it != toRevert.rend(); ++it) {
        const AppliedEntry& e = *it;
        if (e.existed) {
            auto backup = fsutil::readFile(e.backupPath);
            if (!backup) {
                messages.push_back("warning: backup missing for " + e.target);
                kept.push(appliedToJson(e));
                continue;
            }
            if (!fsutil::writeFileAtomic(e.target, *backup)) {
                messages.push_back("error: could not restore " + e.target);
                kept.push(appliedToJson(e));
                continue;
            }
            fsutil::removeFile(e.backupPath);
            messages.push_back("restored " + e.target);
        } else {
            if (fsutil::exists(e.target)) {
                fsutil::removeFile(e.target);
                if (fsutil::exists(e.target)) {
                    messages.push_back("error: could not remove " + e.target);
                    kept.push(appliedToJson(e));
                    continue;
                }
                messages.push_back("removed " + e.target);
            } else {
                messages.push_back("already absent " + e.target);
            }
        }
    }
    state["entries"] = kept;
    if (!saveState(state)) messages.push_back("error: could not update state file " + statePath().string());
    return messages;
}

} // namespace

std::string profileCompatibilityWarning(const Profile& profile, const GpuInfo& gpu) {
    if (profile.id == "rtx_dlss_quality" && !gpu.supportsDlss) {
        return "profile '" + profile.id + "' targets NVIDIA RTX GPUs with DLSS; this GPU does not support native DLSS. "
               "Use gtx_fallback or universal_safe instead.";
    }
    if (profile.id == "gtx_fallback" && gpu.supportsDlss) {
        return "profile 'gtx_fallback' is intended for GPUs without DLSS; it is safe on RTX cards, "
               "but rtx_dlss_quality or blur_fix is usually a better fit.";
    }
    if (profile.id == "low_vram" && gpu.vramMb >= 8192) {
        return "profile 'low_vram' is intended for GPUs with roughly 4-6 GB VRAM; this GPU reports " +
               std::to_string(gpu.vramMb) + " MB. Applying it will still cap DXVK's reported memory budget.";
    }
    if (profile.id == "amd_fsr_quality" && gpu.vendor != GpuVendor::Amd) {
        return "profile 'amd_fsr_quality' is tuned for AMD GPUs; FSR and the shared DXVK/vkBasalt settings are "
               "vendor-neutral, but consider the profile recommended for your GPU instead.";
    }
    if (profile.id == "intel_xess_quality" && gpu.vendor != GpuVendor::Intel) {
        return "profile 'intel_xess_quality' is tuned for Intel Arc/Gen GPUs; XeSS works on other vendors via "
               "DP4a/XMX, but consider the profile recommended for your GPU instead.";
    }
    if (profile.id == "rtx_dlss_quality" && gpu.supportsDlss && !gpu.supportsDlssFrameGen) {
        return "this RTX GPU supports DLSS Super Resolution and Ray Reconstruction, but not DLSS Frame Generation "
               "(Frame Generation requires RTX 40/50). Frame Generation tips in the profile file can be ignored.";
    }
    return {};
}

FixPlan buildFixPlan(const GameEntry& game, const Profile& profile, const GpuInfo& gpu) {
    FixPlan plan;
    plan.gameId = game.appId;
    plan.gameName = game.name;
    plan.profileId = profile.id;

    const PlatformInfo& info = platformInfo();
    const fs::path exeDir = gameExeDir(game);
    const fs::path assetRoot = findAssetRoot();
    const std::string vkConfigPath = (fs::path(game.installDir) / "fixedgpudlss-vkbasalt.conf").string();
    const std::string dxvkConfigPath = (exeDir / "dxvk.conf").string();

    std::map<std::string, std::string> vars;
    vars["GAME_DIR"] = game.installDir;
    vars["EXE_DIR"] = exeDir.string();
    vars["GAME_NAME"] = game.name;
    vars["APP_ID"] = game.appId;
    vars["COMPAT_DIR"] = game.prefixDir;
    vars["DATA_DIR"] = info.dataDir.string();
    vars["CONFIG_DIR"] = info.configDir.string();
    vars["HOME"] = info.home.string();
    vars["ASSET_DIR"] = assetRoot.string();
    vars["GPU_VENDOR"] = toString(gpu.vendor);
    vars["GPU_ARCH"] = toString(gpu.arch);
    vars["GPU_NAME"] = gpu.name;
    vars["GPU_VRAM_MB"] = gpu.vramMb > 0 ? std::to_string(gpu.vramMb) : std::string("unknown");
    vars["PROFILE_ID"] = profile.id;
    const std::string cas = gpu.supportsDlss ? "0.35" : "0.50";
    vars["CAS_SHARPNESS"] = cas;
    vars["DLS_SHARPNESS"] = "0.45";
    vars["DLS_DENOISE"] = "0.20";
    vars["DLSS_SHARPNESS"] = "0.45";
    vars["DLSS_DENOISE"] = "0.20";

    uint64_t vramBudget = 3072;
    if (gpu.vramMb > 0) {
        vramBudget = std::min<uint64_t>(4608, std::max<uint64_t>(1024, gpu.vramMb * 3 / 4));
    }
    vars["VRAM_BUDGET_MB"] = std::to_string(vramBudget);

    // Shell-quoted values are used in launch-option hints and the optional env file.
    vars["GAME_DIR_QUOTED"] = str::shellQuote(game.installDir);
    vars["EXE_DIR_QUOTED"] = str::shellQuote(exeDir.string());
    vars["VKBASALT_CONFIG_QUOTED"] = str::shellQuote(vkConfigPath);
    vars["DXVK_CONFIG_QUOTED"] = str::shellQuote(dxvkConfigPath);

    const std::string compatWarning = profileCompatibilityWarning(profile, gpu);
    if (!compatWarning.empty()) plan.warnings.push_back(compatWarning);
    if (!gpu.supportsDlss && profile.id == "rtx_dlss_quality") {
        plan.warnings.push_back("No RTX/DLSS support detected; RTX-specific settings may do nothing.");
    }
    if (profile.id == "color_fix" || profile.id == "clarity_color_fix") {
        plan.notes.push_back("Color LUT profile: use it with SDR output. For HDR games use the game's HDR calibration instead; "
                             "vkBasalt LUT effects operate on SDR-encoded values.");
    }
    if (profile.id == "blur_fix" || profile.id == "clarity_color_fix" || profile.id == "gtx_fallback") {
        plan.notes.push_back("If sharpening looks haloed or noisy, press Home (X11) to toggle vkBasalt or lower "
                             "dlsSharpness/casSharpness in fixedgpudlss-vkbasalt.conf.");
    }

    for (const FixAction& raw : profile.actions) {
        if (!actionAppliesToPlatform(raw)) continue;

        if (raw.type == "note") {
            std::string note;
            std::string missing;
            const std::string source = raw.content.empty() ? raw.description : raw.content;
            if (resolveTemplate(source, vars, note, missing)) {
                if (!note.empty()) plan.notes.push_back(note);
            } else {
                plan.warnings.push_back("note skipped, unknown template variable " + missing);
            }
            continue;
        }

        if (raw.type == "write_file" || raw.type == "copy_file") {
            std::string target;
            std::string description;
            std::string missing;
            if (!resolveTemplate(raw.target, vars, target, missing) ||
                !resolveTemplate(raw.description, vars, description, missing)) {
                plan.warnings.push_back("action skipped, unknown template variable " + missing);
                continue;
            }
            const fs::path targetPath = fs::path(target).lexically_normal();
            if (!allowedTarget(game, targetPath)) {
                plan.warnings.push_back("action skipped, target is outside the game/prefix/config roots: " + target);
                continue;
            }

            FixAction action;
            action.type = raw.type;
            action.target = targetPath.string();
            action.description = description;
            action.mode = raw.mode.empty() ? (raw.type == "copy_file" ? "replace" : "managed_block") : raw.mode;

            if (raw.type == "write_file") {
                if (!resolveTemplate(raw.content, vars, action.content, missing)) {
                    plan.warnings.push_back("action skipped, unknown template variable " + missing);
                    continue;
                }
                if (action.mode != "replace" && action.mode != "managed_block") {
                    plan.warnings.push_back("action skipped, unsupported mode '" + action.mode + "'");
                    continue;
                }
            } else {
                std::string source;
                if (!resolveTemplate(raw.source, vars, source, missing)) {
                    plan.warnings.push_back("copy_file skipped, unknown template variable " + missing);
                    continue;
                }
                const fs::path sourcePath = canonicalish(source);
                if (!sourceIsAllowedAsset(sourcePath)) {
                    plan.warnings.push_back("copy_file skipped, source is outside the asset roots: " + source);
                    continue;
                }
                if (!fsutil::isRegularFile(sourcePath)) {
                    plan.warnings.push_back("copy_file skipped, asset not found: " + sourcePath.string());
                    continue;
                }
                std::error_code sizeEc;
                const uint64_t size = static_cast<uint64_t>(fs::file_size(sourcePath, sizeEc));
                if (sizeEc || size > kMaxCopiedAssetBytes) {
                    plan.warnings.push_back("copy_file skipped, asset is unreadable or larger than 32 MiB: " +
                                            sourcePath.string());
                    continue;
                }
                auto bytes = fsutil::readFile(sourcePath);
                if (!bytes) {
                    plan.warnings.push_back("copy_file skipped, could not read asset: " + sourcePath.string());
                    continue;
                }
                action.source = sourcePath.string();
                action.content = std::move(*bytes);
                action.mode = "replace";
            }
            plan.actions.push_back(std::move(action));
            continue;
        }
        plan.warnings.push_back("action skipped, unsupported type '" + raw.type + "'");
    }
    return plan;
}

ApplyResult applyFixPlan(const GameEntry& game, const FixPlan& plan, bool dryRun) {
    ApplyResult result;
    result.warnings = plan.warnings;
    if (plan.actions.empty()) {
        result.ok = result.errors.empty();
        return result;
    }
    if (dryRun) {
        for (const auto& action : plan.actions) {
            result.applied.push_back(std::string("would write ") + action.target);
        }
        result.ok = true;
        return result;
    }

    const int64_t nowSec = static_cast<int64_t>(std::time(nullptr));
    const fs::path backupDir = uniqueBackupDir(game.appId);
    bool backupDirCreated = false;
    size_t index = 0;

    auto ensureBackupDir = [&]() -> bool {
        if (backupDirCreated) return true;
        if (!fsutil::createDirectories(backupDir)) {
            result.errors.push_back("could not create backup directory " + backupDir.string());
            return false;
        }
        backupDirCreated = true;
        return true;
    };

    for (const auto& action : plan.actions) {
        if (action.type != "write_file" && action.type != "copy_file") continue;
        const fs::path target = fs::path(action.target).lexically_normal();
        if (!allowedTarget(game, target)) {
            result.errors.push_back("refusing target outside allowed roots: " + target.string());
            continue;
        }

        const bool existed = fsutil::isRegularFile(target);
        fs::path backupPath;
        if (existed) {
            if (!ensureBackupDir()) break;
            backupPath = backupDir / (std::to_string(index) + "-" + target.filename().string());
            if (!fsutil::copyFile(target, backupPath, true)) {
                result.errors.push_back("backup failed for " + target.string());
                continue;
            }
        }
        ++index;

        std::string newContent;
        if (action.mode == "replace") {
            newContent = action.content;
        } else {
            auto existing = fsutil::readFile(target);
            newContent = applyManagedBlock(existing ? *existing : std::string(), plan.profileId, action.content);
        }
        if (!fsutil::writeFileAtomic(target, newContent)) {
            result.errors.push_back("write failed for " + target.string());
            continue;
        }

        AppliedEntry entry;
        entry.gameId = game.appId;
        entry.gameName = game.name;
        entry.profileId = plan.profileId;
        entry.target = target.string();
        entry.backupPath = existed ? backupPath.string() : "";
        entry.existed = existed;
        entry.mode = action.mode;
        entry.timestamp = nowSec;
        appendStateEntry(entry);
        result.applied.push_back(std::string(existed ? "updated " : "created ") + target.string());
    }
    result.ok = result.errors.empty();
    result.backupDir = backupDirCreated ? backupDir.string() : "";
    return result;
}

std::vector<std::string> revertGame(const std::string& gameId) {
    return revertWhere([&](const AppliedEntry& e) { return e.gameId == gameId; });
}

std::vector<std::string> revertAllGames() {
    return revertWhere([](const AppliedEntry&) { return true; });
}

std::vector<AppliedEntry> listApplied(const std::string& gameId) {
    std::vector<AppliedEntry> out;
    Json state = loadState();
    for (const Json& item : state.at("entries").arrayItems()) {
        AppliedEntry e;
        if (!jsonToApplied(item, e)) continue;
        if (!gameId.empty() && e.gameId != gameId) continue;
        out.push_back(std::move(e));
    }
    return out;
}

std::filesystem::path gameExecutableDir(const GameEntry& game) {
    return gameExeDir(game);
}

bool deployUpscalerDll(const GameEntry& game, const fs::path& dllPath,
                       const std::string& dllName, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (dllName.empty() || dllName == "." || dllName == ".." || !str::endsWithCi(dllName, ".dll") ||
        dllName.find('/') != std::string::npos || dllName.find('\\') != std::string::npos ||
        dllName.find(':') != std::string::npos || dllName.find('*') != std::string::npos ||
        dllName.find('?') != std::string::npos || dllName.find('"') != std::string::npos ||
        dllName.find('<') != std::string::npos || dllName.find('>') != std::string::npos ||
        dllName.find('|') != std::string::npos) {
        return fail("DLL name must be a plain filename ending in .dll");
    }
    if (!fsutil::isRegularFile(dllPath)) return fail("DLL source file does not exist: " + dllPath.string());

    const fs::path targetDir = gameExeDir(game);
    if (targetDir.empty() || !fsutil::isDirectory(targetDir)) {
        return fail("game executable directory does not exist: " + targetDir.string());
    }
    const fs::path target = targetDir / dllName;
    if (canonicalish(target) == canonicalish(dllPath)) {
        return fail("source DLL is already the target file: " + target.string());
    }

    const bool existed = fsutil::isRegularFile(target);
    fs::path backupPath;
    if (existed) {
        const fs::path backupDir = uniqueBackupDir(game.appId);
        if (!fsutil::createDirectories(backupDir)) return fail("could not create backup directory");
        backupPath = backupDir / ("dll-" + dllName);
        if (!fsutil::copyFile(target, backupPath, true)) {
            return fail("could not back up existing " + dllName);
        }
    }
    if (!fsutil::copyFile(dllPath, target, true)) return fail("failed to copy DLL to " + target.string());

    AppliedEntry entry;
    entry.gameId = game.appId;
    entry.gameName = game.name;
    entry.profileId = "manual-dll";
    entry.target = target.string();
    entry.backupPath = existed ? backupPath.string() : "";
    entry.existed = existed;
    entry.mode = "replace";
    entry.timestamp = static_cast<int64_t>(std::time(nullptr));
    appendStateEntry(entry);
    return true;
}

} // namespace fgd
