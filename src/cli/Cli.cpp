#include "fixedgpudlss/Cli.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include "fixedgpudlss/Advisor.hpp"
#include "fixedgpudlss/Diagnostics.hpp"
#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/FixEngine.hpp"
#include "fixedgpudlss/GameScanner.hpp"
#include "fixedgpudlss/HardwareDetector.hpp"
#include "fixedgpudlss/ImageAnalyzer.hpp"
#include "fixedgpudlss/Log.hpp"
#include "fixedgpudlss/Platform.hpp"
#include "fixedgpudlss/ProfileStore.hpp"
#include "fixedgpudlss/StringUtil.hpp"
#include "fixedgpudlss/Version.hpp"

// Unit: Cli. See include/fixedgpudlss/Cli.hpp for the contract.
namespace fgd {

namespace {

namespace fs = std::filesystem;

struct GlobalOptions {
    bool json = false;
    bool quiet = false;
    bool verbose = false;
    bool noColor = false;
    std::string configDir;
    std::string dataDir;
};

struct ParsedArgs {
    std::vector<std::string> pos;
    std::map<std::string, std::string> values;
    std::set<std::string> flags;
};

bool stderrIsTty() {
#ifdef _WIN32
    return _isatty(_fileno(stderr)) != 0;
#else
    return isatty(STDERR_FILENO) != 0;
#endif
}

std::string formatTimestamp(int64_t epochSeconds) {
    const std::time_t t = static_cast<std::time_t>(epochSeconds);
    std::tm tm{};
#ifdef _WIN32
    if (gmtime_s(&tm, &t) != 0) return std::to_string(epochSeconds);
#else
    if (gmtime_r(&t, &tm) == nullptr) return std::to_string(epochSeconds);
#endif
    char buf[64] = {};
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &tm) == 0) return std::to_string(epochSeconds);
    return buf;
}

bool parseGlobals(int argc, char** argv, GlobalOptions& global, std::vector<std::string>& args,
                  std::string& error) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i] ? argv[i] : "";
        if (arg == "--json") {
            global.json = true;
        } else if (arg == "--no-color") {
            global.noColor = true;
        } else if (arg == "--quiet" || arg == "-q") {
            global.quiet = true;
        } else if (arg == "--verbose" || arg == "-v") {
            global.verbose = true;
        } else if (arg == "--config-dir" || arg == "--data-dir") {
            if (i + 1 >= argc) {
                error = "option " + arg + " requires a directory";
                return false;
            }
            if (arg == "--config-dir") global.configDir = argv[++i];
            else global.dataDir = argv[++i];
        } else if (str::startsWith(arg, "--config-dir=")) {
            global.configDir = arg.substr(std::string("--config-dir=").size());
        } else if (str::startsWith(arg, "--data-dir=")) {
            global.dataDir = arg.substr(std::string("--data-dir=").size());
        } else {
            args.push_back(arg);
        }
    }
    return true;
}

bool parseOptions(const std::vector<std::string>& args, const std::set<std::string>& valueOptions,
                  const std::set<std::string>& flagOptions, ParsedArgs& out, std::string& error) {
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--") {
            for (++i; i < args.size(); ++i) out.pos.push_back(args[i]);
            break;
        }
        if (str::startsWith(arg, "--")) {
            std::string name = arg;
            std::string value;
            bool hasInlineValue = false;
            const size_t eq = arg.find('=');
            if (eq != std::string::npos) {
                name = arg.substr(0, eq);
                value = arg.substr(eq + 1);
                hasInlineValue = true;
            }
            if (flagOptions.count(name)) {
                if (hasInlineValue) {
                    error = "option " + name + " does not take a value";
                    return false;
                }
                out.flags.insert(name);
            } else if (valueOptions.count(name)) {
                if (!hasInlineValue) {
                    if (i + 1 >= args.size()) {
                        error = "option " + name + " requires a value";
                        return false;
                    }
                    value = args[++i];
                }
                out.values[name] = value;
            } else {
                error = "unknown option: " + name;
                return false;
            }
        } else if (arg.size() > 1 && arg[0] == '-') {
            error = "unknown option: " + arg;
            return false;
        } else {
            out.pos.push_back(arg);
        }
    }
    return true;
}

int fail(const GlobalOptions& global, const std::string& message, int code = 1) {
    if (global.json) {
        Json j = Json::object();
        j["ok"] = false;
        j["error"] = message;
        std::cout << j.dump(2) << "\n";
    } else {
        std::cerr << "error: " << message << "\n";
    }
    return code;
}

void printJson(const Json& j) {
    std::cout << j.dump(2) << "\n";
}

std::string padRight(const std::string& s, size_t width) {
    if (s.size() >= width) return s;
    return s + std::string(width - s.size(), ' ');
}

void printTable(const std::vector<std::string>& headers, const std::vector<std::vector<std::string>>& rows) {
    if (headers.empty()) return;
    std::vector<size_t> widths(headers.size(), 0);
    for (size_t c = 0; c < headers.size(); ++c) widths[c] = headers[c].size();
    for (const auto& row : rows) {
        for (size_t c = 0; c < row.size() && c < widths.size(); ++c) {
            widths[c] = std::max(widths[c], row[c].size());
        }
    }
    auto printRow = [&](const std::vector<std::string>& cells) {
        for (size_t c = 0; c < headers.size(); ++c) {
            if (c + 1 < headers.size()) std::cout << padRight(c < cells.size() ? cells[c] : "", widths[c]) << "  ";
            else std::cout << (c < cells.size() ? cells[c] : "");
        }
        std::cout << "\n";
    };
    printRow(headers);
    for (size_t c = 0; c < headers.size(); ++c) {
        if (c) std::cout << "  ";
        std::cout << std::string(widths[c], '-');
    }
    std::cout << "\n";
    for (const auto& row : rows) printRow(row);
}

std::vector<std::string> wrapText(const std::string& text, size_t width) {
    std::vector<std::string> lines;
    for (const auto& paragraph : str::split(text, '\n', true)) {
        if (paragraph.empty()) {
            lines.emplace_back();
            continue;
        }
        std::istringstream words(paragraph);
        std::string word;
        std::string line;
        while (words >> word) {
            if (line.empty()) {
                line = word;
            } else if (line.size() + 1 + word.size() <= width) {
                line += " " + word;
            } else {
                lines.push_back(line);
                line = word;
            }
        }
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

std::string uniqueUpscalerKinds(const GameEntry& game) {
    std::vector<std::string> kinds;
    for (const auto& dll : game.upscalers) {
        const std::string name = toString(dll.kind);
        if (std::find(kinds.begin(), kinds.end(), name) == kinds.end()) kinds.push_back(name);
    }
    return kinds.empty() ? "-" : str::join(kinds, ", ");
}

Json stringsToJson(const std::vector<std::string>& items) {
    Json arr = Json::array();
    for (const auto& s : items) arr.push(s);
    return arr;
}

Json upscalerToJson(const UpscalerDll& dll) {
    Json j = Json::object();
    j["path"] = dll.path.string();
    j["filename"] = dll.filename;
    j["kind"] = toString(dll.kind);
    j["arch"] = dll.arch;
    j["version"] = dll.version;
    j["productName"] = dll.productName;
    j["fileDescription"] = dll.fileDescription;
    j["companyName"] = dll.companyName;
    j["sha256"] = dll.sha256;
    j["sizeBytes"] = dll.sizeBytes;
    j["validPe"] = dll.validPe;
    return j;
}

Json gpuToJson(const GpuInfo& gpu) {
    Json j = Json::object();
    j["name"] = gpu.name;
    j["vendor"] = toString(gpu.vendor);
    j["architecture"] = toString(gpu.arch);
    j["driver"] = gpu.driver;
    j["driverVersion"] = gpu.driverVersion;
    j["pciBus"] = gpu.pciBus;
    j["pciIds"] = gpu.pciIds;
    j["vramMb"] = gpu.vramMb;
    Json caps = Json::object();
    caps["dlssSuperResolution"] = gpu.supportsDlss;
    caps["dlssFrameGeneration"] = gpu.supportsDlssFrameGen;
    caps["dlssRayReconstruction"] = gpu.supportsDlssRayReconstruction;
    caps["fsr"] = gpu.supportsFsr;
    caps["xess"] = gpu.supportsXess;
    caps["cas"] = gpu.supportsCas;
    j["capabilities"] = std::move(caps);
    j["notes"] = stringsToJson(gpu.notes);
    j["availability"] = describeUpscalerAvailability(gpu);
    return j;
}

Json gameToJson(const GameEntry& game) {
    Json j = Json::object();
    j["appId"] = game.appId;
    j["name"] = game.name;
    j["source"] = game.source;
    j["installDir"] = game.installDir;
    j["prefixDir"] = game.prefixDir;
    j["exePath"] = game.exePath;
    j["exeArch"] = game.exeArch;
    j["engine"] = game.engine;
    j["proton"] = game.proton;
    j["apis"] = stringsToJson(game.apis);
    Json upscalers = Json::array();
    for (const auto& dll : game.upscalers) upscalers.push(upscalerToJson(dll));
    j["upscalers"] = std::move(upscalers);
    return j;
}

Json actionToJson(const FixAction& action) {
    Json j = Json::object();
    j["type"] = action.type;
    j["target"] = action.target;
    j["mode"] = action.mode;
    j["description"] = action.description;
    j["content"] = action.content;
    if (!action.source.empty()) j["source"] = action.source;
    if (!action.platforms.empty()) j["platforms"] = stringsToJson(action.platforms);
    return j;
}

Json profileToJson(const Profile& profile) {
    Json j = Json::object();
    j["id"] = profile.id;
    j["name"] = profile.name;
    j["description"] = profile.description;
    j["category"] = profile.category;
    Json actions = Json::array();
    for (const auto& action : profile.actions) actions.push(actionToJson(action));
    j["actions"] = std::move(actions);
    return j;
}

Json planToJson(const FixPlan& plan) {
    Json j = Json::object();
    j["gameId"] = plan.gameId;
    j["gameName"] = plan.gameName;
    j["profileId"] = plan.profileId;
    Json actions = Json::array();
    for (const auto& action : plan.actions) actions.push(actionToJson(action));
    j["actions"] = std::move(actions);
    j["notes"] = stringsToJson(plan.notes);
    j["warnings"] = stringsToJson(plan.warnings);
    return j;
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
    j["timestampUtc"] = formatTimestamp(e.timestamp);
    return j;
}

Json findingToJson(const Finding& f) {
    Json j = Json::object();
    j["id"] = f.id;
    j["category"] = f.category;
    j["severity"] = toString(f.severity);
    j["title"] = f.title;
    j["detail"] = f.detail;
    j["suggestion"] = f.suggestion;
    return j;
}

Json recommendationToJson(const Recommendation& r) {
    Json j = Json::object();
    j["profileId"] = r.profileId;
    j["title"] = r.title;
    j["reason"] = r.reason;
    j["primary"] = r.primary;
    return j;
}

Json systemToJson() {
    const PlatformInfo& info = platformInfo();
    Json j = Json::object();
    j["osName"] = info.osName;
    j["osFamily"] = info.osFamily;
    j["kernel"] = info.kernel;
    j["hostname"] = info.hostname;
    j["arch"] = info.arch;
    j["home"] = info.home.string();
    j["configDir"] = info.configDir.string();
    j["dataDir"] = info.dataDir.string();
    j["cacheDir"] = info.cacheDir.string();
    j["exeDir"] = info.exeDir.string();
    j["steamDeckLike"] = isSteamDeckLike();
    Json displays = Json::array();
    for (const auto& d : detectDisplays()) {
        Json dj = Json::object();
        dj["name"] = d.name;
        dj["status"] = d.status;
        dj["hdrMetadataPresent"] = d.hdrMetadataPresent;
        displays.push(std::move(dj));
    }
    j["displays"] = std::move(displays);
    return j;
}

std::string allProfileIds(const ProfileStore& store) {
    std::vector<std::string> ids;
    for (const auto& p : store.all()) ids.push_back(p.id);
    return str::join(ids, ", ");
}

int findGameIndex(const std::vector<GameEntry>& games, const std::string& selector, std::string& error) {
    const std::string wanted = str::lower(str::trim(selector));
    if (wanted.empty()) {
        error = "empty game selector";
        return -1;
    }
    auto pickExact = [&](bool byId) -> std::vector<size_t> {
        std::vector<size_t> matches;
        for (size_t i = 0; i < games.size(); ++i) {
            const std::string value = str::lower(byId ? games[i].appId : games[i].name);
            if (value == wanted) matches.push_back(i);
        }
        return matches;
    };
    std::vector<size_t> matches = pickExact(true);
    if (matches.empty()) matches = pickExact(false);
    if (matches.empty() || matches.size() > 1) {
        // Different ids can share a display name; prefer the exact id if present.
        if (matches.size() > 1) {
            for (size_t idx : matches) {
                if (str::lower(games[idx].appId) == wanted) {
                    matches = {idx};
                    break;
                }
            }
        }
    }
    if (matches.size() == 1) return static_cast<int>(matches.front());
    if (matches.size() > 1) {
        std::ostringstream msg;
        msg << "ambiguous game name '" << selector << "'; use one of these ids: ";
        for (size_t i = 0; i < matches.size() && i < 6; ++i) {
            if (i) msg << ", ";
            msg << games[matches[i]].appId;
        }
        if (matches.size() > 6) msg << ", ...";
        error = msg.str();
        return -1;
    }

    std::vector<size_t> partial;
    for (size_t i = 0; i < games.size(); ++i) {
        if (str::lower(games[i].appId).find(wanted) != std::string::npos ||
            str::lower(games[i].name).find(wanted) != std::string::npos) {
            partial.push_back(i);
        }
    }
    if (partial.size() == 1) return static_cast<int>(partial.front());
    if (partial.empty()) {
        error = "game not found: '" + selector + "'. Run 'fixedgpudlss games' to list discovered games, "
                "or pass --dir PATH for a standalone game folder.";
    } else {
        std::ostringstream msg;
        msg << "ambiguous game selector '" << selector << "'; matches: ";
        for (size_t i = 0; i < partial.size() && i < 6; ++i) {
            if (i) msg << ", ";
            msg << games[partial[i]].appId << " (" << games[partial[i]].name << ")";
        }
        if (partial.size() > 6) msg << ", ...";
        error = msg.str();
    }
    return -1;
}

int resolveAppliedGameId(const std::vector<AppliedEntry>& applied, const std::string& selector,
                         std::string& resolved, std::string& error) {
    const std::string wanted = str::lower(str::trim(selector));
    if (wanted.empty()) {
        error = "empty game selector";
        return -1;
    }
    auto collect = [&](bool byId, bool substring) {
        std::vector<std::pair<std::string, std::string>> found; // gameId, gameName
        for (const auto& e : applied) {
            const std::string id = str::lower(e.gameId);
            const std::string name = str::lower(e.gameName);
            const bool match = substring
                                   ? (id.find(wanted) != std::string::npos || name.find(wanted) != std::string::npos)
                                   : (byId ? id == wanted : name == wanted);
            if (!match) continue;
            bool exists = false;
            for (const auto& item : found) {
                if (item.first == e.gameId) {
                    exists = true;
                    break;
                }
            }
            if (!exists) found.emplace_back(e.gameId, e.gameName);
        }
        return found;
    };

    auto direct = collect(true, false);
    if (direct.size() == 1) {
        resolved = direct.front().first;
        return 0;
    }
    if (direct.empty()) {
        auto byName = collect(false, false);
        if (byName.size() == 1) {
            resolved = byName.front().first;
            return 0;
        }
        if (byName.size() > 1) {
            std::ostringstream msg;
            msg << "ambiguous game name '" << selector << "'; use the game id: ";
            for (size_t i = 0; i < byName.size(); ++i) {
                if (i) msg << ", ";
                msg << byName[i].first;
            }
            error = msg.str();
            return -1;
        }
        auto partial = collect(true, true);
        if (partial.size() == 1) {
            resolved = partial.front().first;
            return 0;
        }
        if (partial.size() > 1) {
            std::ostringstream msg;
            msg << "ambiguous game selector '" << selector << "'; matches: ";
            for (size_t i = 0; i < partial.size(); ++i) {
                if (i) msg << ", ";
                msg << partial[i].first;
            }
            error = msg.str();
            return -1;
        }
        error = "no tracked changes found for '" + selector + "'. Check 'fixedgpudlss status'.";
        return -1;
    }
    std::ostringstream msg;
    msg << "ambiguous game selector '" << selector << "'; matches: ";
    for (size_t i = 0; i < direct.size(); ++i) {
        if (i) msg << ", ";
        msg << direct[i].first;
    }
    error = msg.str();
    return -1;
}

void printGpuBlock(const GpuInfo& gpu, size_t index) {
    std::cout << "GPU " << index << ": " << gpu.name << "\n";
    std::cout << "  Vendor / architecture: " << toString(gpu.vendor) << " / " << toString(gpu.arch) << "\n";
    std::cout << "  VRAM: " << (gpu.vramMb > 0 ? std::to_string(gpu.vramMb) + " MB" : "unknown") << "\n";
    if (!gpu.driver.empty() || !gpu.driverVersion.empty()) {
        std::cout << "  Driver: " << (gpu.driver.empty() ? "unknown" : gpu.driver);
        if (!gpu.driverVersion.empty()) std::cout << " " << gpu.driverVersion;
        std::cout << "\n";
    }
    if (!gpu.pciBus.empty() || !gpu.pciIds.empty()) {
        std::cout << "  PCI: " << (gpu.pciBus.empty() ? "-" : gpu.pciBus) << " (" << gpu.pciIds << ")\n";
    }
    std::cout << "  Capabilities: DLSS SR " << (gpu.supportsDlss ? "yes" : "no")
              << ", DLSS FG " << (gpu.supportsDlssFrameGen ? "yes" : "no")
              << ", DLSS RR " << (gpu.supportsDlssRayReconstruction ? "yes" : "no")
              << ", FSR " << (gpu.supportsFsr ? "yes" : "no")
              << ", XeSS " << (gpu.supportsXess ? "yes" : "no")
              << ", CAS " << (gpu.supportsCas ? "yes" : "no") << "\n";
    std::cout << "  Availability: " << describeUpscalerAvailability(gpu) << "\n";
    for (const auto& note : gpu.notes) std::cout << "  Note: " << note << "\n";
}

void printPlanHuman(const FixPlan& plan, const GameEntry& game, const GpuInfo& gpu) {
    std::cout << "Game: " << game.name << " (" << game.appId << ")\n";
    std::cout << "Profile: " << plan.profileId << "\n";
    std::cout << "GPU: " << gpu.name << " [" << toString(gpu.vendor) << " / " << toString(gpu.arch) << "]\n";
    if (!game.installDir.empty()) std::cout << "Install folder: " << game.installDir << "\n";
    std::cout << "\n";
    if (plan.actions.empty()) {
        std::cout << "File actions (0): none on this platform.\n";
    } else {
        std::cout << "File actions (" << plan.actions.size() << "):\n";
        for (size_t i = 0; i < plan.actions.size(); ++i) {
            const FixAction& action = plan.actions[i];
            std::cout << "  " << (i + 1) << ". " << action.type << " [" << action.mode << "] " << action.target << "\n";
            if (action.type == "copy_file" && !action.source.empty()) {
                std::cout << "     source: " << action.source << "\n";
            }
            if (!action.description.empty()) std::cout << "     " << action.description << "\n";
        }
    }
    if (!plan.warnings.empty()) {
        std::cout << "\nWarnings:\n";
        for (const auto& warning : plan.warnings) {
            for (const auto& line : wrapText(warning, 96)) std::cout << "  ! " << line << "\n";
        }
    }
    if (!plan.notes.empty()) {
        std::cout << "\nNotes:\n";
        for (const auto& note : plan.notes) {
            for (const auto& line : wrapText(note, 96)) std::cout << "  - " << line << "\n";
        }
    }
}

int cmdGpu(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {}, {}, parsed, error)) return fail(global, error, 2);
    if (!parsed.pos.empty()) return fail(global, "gpu does not take positional arguments", 2);

    const std::vector<GpuInfo> gpus = detectAllGpus();
    const GpuInfo primary = gpus.front();
    if (global.json) {
        Json j = Json::object();
        j["primary"] = gpuToJson(primary);
        Json arr = Json::array();
        for (const auto& gpu : gpus) arr.push(gpuToJson(gpu));
        j["gpus"] = std::move(arr);
        printJson(j);
        return 0;
    }
    std::cout << "Detected " << gpus.size() << " GPU(s):\n\n";
    for (size_t i = 0; i < gpus.size(); ++i) {
        printGpuBlock(gpus[i], i);
        if (i + 1 < gpus.size()) std::cout << "\n";
    }
    std::cout << "\nPrimary GPU: " << primary.name << "\n";
    std::cout << "Run 'fixedgpudlss recommend' for profiles suited to this machine.\n";
    return 0;
}

int cmdGames(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {"--dir"}, {}, parsed, error)) return fail(global, error, 2);
    if (!parsed.pos.empty()) return fail(global, "games does not take positional arguments", 2);
    const std::string extraDir = parsed.values.count("--dir") ? parsed.values.at("--dir") : "";

    const GameScanResult scan = scanAllGames(extraDir.empty() ? fs::path() : fs::path(extraDir));
    for (const auto& warning : scan.warnings) logWarn(warning);
    if (global.json) {
        Json j = Json::object();
        Json arr = Json::array();
        for (const auto& game : scan.games) arr.push(gameToJson(game));
        j["games"] = std::move(arr);
        j["warnings"] = stringsToJson(scan.warnings);
        j["count"] = static_cast<uint64_t>(scan.games.size());
        printJson(j);
        return 0;
    }
    if (scan.games.empty()) {
        std::cout << "No games found. Checked Steam and Lutris locations";
        if (!extraDir.empty()) std::cout << " plus " << extraDir;
        std::cout << ".\nPass --dir /path/to/game to inspect a standalone game folder.\n";
        return 0;
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& game : scan.games) {
        rows.push_back({
            game.appId,
            game.name,
            game.source,
            game.engine.empty() ? "-" : game.engine,
            game.exeArch.empty() ? "-" : game.exeArch,
            game.apis.empty() ? "-" : str::join(game.apis, ", "),
            uniqueUpscalerKinds(game),
        });
    }
    printTable({"ID", "Name", "Source", "Engine", "Arch", "APIs", "Upscalers"}, rows);
    std::cout << "\n" << scan.games.size() << " game(s). Use --json for full paths and DLL details.\n";
    return 0;
}

int cmdProfiles(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {}, {}, parsed, error)) return fail(global, error, 2);
    if (!parsed.pos.empty()) return fail(global, "profiles does not take positional arguments", 2);

    ProfileStore store;
    if (global.json) {
        Json j = Json::object();
        Json arr = Json::array();
        for (const auto& profile : store.all()) arr.push(profileToJson(profile));
        j["profiles"] = std::move(arr);
        printJson(j);
        return 0;
    }
    if (store.all().empty()) {
        std::cout << "No profiles available.\n";
        return 0;
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& profile : store.all()) {
        rows.push_back({profile.id, profile.category, profile.name, str::ellipsize(profile.description, 86)});
    }
    printTable({"ID", "Category", "Name", "Description"}, rows);
    std::cout << "\nUse 'fixedgpudlss profile <id>' or 'fixedgpudlss recommend' for details.\n";
    return 0;
}

int cmdProfile(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {}, {}, parsed, error)) return fail(global, error, 2);
    if (parsed.pos.size() != 1) return fail(global, "usage: fixedgpudlss profile <id>", 2);

    ProfileStore store;
    const Profile* profile = store.find(parsed.pos[0]);
    if (!profile) {
        return fail(global, "unknown profile '" + parsed.pos[0] + "'. Available: " + allProfileIds(store));
    }
    if (global.json) {
        printJson(profileToJson(*profile));
        return 0;
    }
    std::cout << profile->name << " (" << profile->id << ")\n";
    std::cout << "Category: " << profile->category << "\n";
    std::cout << "Description: " << profile->description << "\n\n";
    std::cout << "Actions (" << profile->actions.size() << "):\n";
    for (size_t i = 0; i < profile->actions.size(); ++i) {
        const FixAction& action = profile->actions[i];
        std::cout << "  " << (i + 1) << ". [" << action.type;
        if (!action.mode.empty()) std::cout << "/" << action.mode;
        std::cout << "]";
        if (!action.platforms.empty()) std::cout << " platforms=" << str::join(action.platforms, ",");
        std::cout << "\n";
        if (!action.source.empty()) {
            std::cout << "     source: " << action.source << "\n";
            std::cout << "     target: " << action.target << "\n";
        } else if (!action.target.empty()) {
            std::cout << "     target: " << action.target << "\n";
        }
        if (action.type == "note") {
            for (const auto& line : wrapText(action.content, 92)) std::cout << "     " << line << "\n";
        } else if (!action.description.empty()) {
            std::cout << "     " << action.description << "\n";
        }
    }
    std::cout << "\nUse --json to see the exact file contents written by each action.\n";
    return 0;
}

int cmdRecommend(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {"--game", "--dir"}, {}, parsed, error)) return fail(global, error, 2);
    if (!parsed.pos.empty()) return fail(global, "recommend does not take positional arguments; use --game <id>", 2);
    const std::string selector = parsed.values.count("--game") ? parsed.values.at("--game") : "";
    const std::string extraDir = parsed.values.count("--dir") ? parsed.values.at("--dir") : "";
    if (extraDir.size() && selector.empty()) return fail(global, "--dir requires --game when used with recommend", 2);

    std::vector<GameEntry> games;
    const GameEntry* selected = nullptr;
    if (!selector.empty()) {
        const GameScanResult scan = scanAllGames(extraDir.empty() ? fs::path() : fs::path(extraDir));
        for (const auto& warning : scan.warnings) logWarn(warning);
        games = scan.games;
        std::string findError;
        const int index = findGameIndex(games, selector, findError);
        if (index < 0) return fail(global, findError);
        selected = &games[static_cast<size_t>(index)];
    }

    const GpuInfo gpu = detectAllGpus().front();
    const std::vector<Recommendation> recs = recommendProfiles(gpu, selected);

    if (global.json) {
        Json j = Json::object();
        j["gpu"] = gpuToJson(gpu);
        if (selected) j["game"] = gameToJson(*selected);
        else j["game"] = nullptr;
        Json arr = Json::array();
        for (const auto& rec : recs) arr.push(recommendationToJson(rec));
        j["recommendations"] = std::move(arr);
        printJson(j);
        return 0;
    }

    std::cout << "GPU: " << gpu.name << " [" << toString(gpu.vendor) << " / " << toString(gpu.arch) << "]\n";
    std::cout << "Availability: " << describeUpscalerAvailability(gpu) << "\n";
    if (selected) std::cout << "Game: " << selected->name << " (" << selected->appId << ")\n";
    std::cout << "\nRecommended profiles:\n";
    size_t index = 0;
    for (const auto& rec : recs) {
        ++index;
        std::cout << "  " << index << ". " << rec.profileId << " - " << rec.title;
        if (rec.primary) std::cout << " [primary]";
        std::cout << "\n";
        for (const auto& line : wrapText(rec.reason, 94)) std::cout << "     " << line << "\n";
    }
    const std::string primaryId = recs.empty() ? std::string("universal_safe") : recs.front().profileId;
    const std::string gameId = selected ? selected->appId : std::string("<game-id>");
    std::cout << "\nNext steps:\n";
    std::cout << "  fixedgpudlss plan '" << gameId << "' --profile " << primaryId << "\n";
    std::cout << "  fixedgpudlss apply '" << gameId << "' --profile " << primaryId << "\n";
    return 0;
}

int cmdPlan(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {"--profile", "--dir"}, {}, parsed, error)) return fail(global, error, 2);
    if (parsed.pos.size() != 1) {
        return fail(global, "usage: fixedgpudlss plan <game> --profile <id> [--dir PATH]", 2);
    }
    if (!parsed.values.count("--profile")) return fail(global, "plan requires --profile <id>", 2);

    ProfileStore store;
    const std::string profileId = parsed.values.at("--profile");
    const Profile* profile = store.find(profileId);
    if (!profile) return fail(global, "unknown profile '" + profileId + "'. Available: " + allProfileIds(store));

    const std::string extraDir = parsed.values.count("--dir") ? parsed.values.at("--dir") : "";
    const GameScanResult scan = scanAllGames(extraDir.empty() ? fs::path() : fs::path(extraDir));
    for (const auto& warning : scan.warnings) logWarn(warning);
    std::string findError;
    const int index = findGameIndex(scan.games, parsed.pos[0], findError);
    if (index < 0) return fail(global, findError);
    const GameEntry& game = scan.games[static_cast<size_t>(index)];
    const GpuInfo gpu = detectAllGpus().front();
    const FixPlan plan = buildFixPlan(game, *profile, gpu);

    if (global.json) {
        Json j = Json::object();
        j["ok"] = true;
        j["game"] = gameToJson(game);
        Json p = Json::object();
        p["id"] = profile->id;
        p["name"] = profile->name;
        p["description"] = profile->description;
        j["profile"] = std::move(p);
        j["plan"] = planToJson(plan);
        printJson(j);
        return 0;
    }
    std::cout << "Fix plan: " << profile->name << " (" << profile->id << ")\n\n";
    printPlanHuman(plan, game, gpu);
    std::cout << "\nNo files were changed. Apply with:\n";
    std::cout << "  fixedgpudlss apply '" << game.appId << "' --profile " << profile->id;
    if (!extraDir.empty()) std::cout << " --dir '" << extraDir << "'";
    std::cout << "\n";
    return 0;
}

int cmdApply(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {"--profile", "--dir"}, {"--dry-run"}, parsed, error)) {
        return fail(global, error, 2);
    }
    if (parsed.pos.size() != 1) {
        return fail(global, "usage: fixedgpudlss apply <game> --profile <id> [--dry-run] [--dir PATH]", 2);
    }
    if (!parsed.values.count("--profile")) return fail(global, "apply requires --profile <id>", 2);
    const bool dryRun = parsed.flags.count("--dry-run") > 0;

    ProfileStore store;
    const std::string profileId = parsed.values.at("--profile");
    const Profile* profile = store.find(profileId);
    if (!profile) return fail(global, "unknown profile '" + profileId + "'. Available: " + allProfileIds(store));

    const std::string extraDir = parsed.values.count("--dir") ? parsed.values.at("--dir") : "";
    const GameScanResult scan = scanAllGames(extraDir.empty() ? fs::path() : fs::path(extraDir));
    for (const auto& warning : scan.warnings) logWarn(warning);
    std::string findError;
    const int index = findGameIndex(scan.games, parsed.pos[0], findError);
    if (index < 0) return fail(global, findError);
    const GameEntry& game = scan.games[static_cast<size_t>(index)];
    const GpuInfo gpu = detectAllGpus().front();
    const FixPlan plan = buildFixPlan(game, *profile, gpu);
    const ApplyResult result = applyFixPlan(game, plan, dryRun);

    if (global.json) {
        Json j = Json::object();
        j["ok"] = result.ok;
        j["dryRun"] = dryRun;
        j["game"] = gameToJson(game);
        Json p = Json::object();
        p["id"] = profile->id;
        p["name"] = profile->name;
        j["profile"] = std::move(p);
        j["plan"] = planToJson(plan);
        j["applied"] = stringsToJson(result.applied);
        j["warnings"] = stringsToJson(result.warnings);
        j["errors"] = stringsToJson(result.errors);
        j["backupDir"] = result.backupDir;
        printJson(j);
        return result.ok ? 0 : 1;
    }

    std::cout << (dryRun ? "Dry run: " : "Apply: ") << profile->name << " (" << profile->id << ") -> "
              << game.name << " (" << game.appId << ")\n\n";
    printPlanHuman(plan, game, gpu);
    std::cout << "\n";
    if (dryRun) {
        for (const auto& line : result.applied) std::cout << "  " << line << "\n";
        std::cout << "Dry run only: no files were changed.\n";
        return 0;
    }
    if (result.applied.empty() && result.errors.empty()) {
        std::cout << "No file changes were needed.\n";
    } else {
        std::cout << "Applied changes:\n";
        for (const auto& line : result.applied) std::cout << "  + " << line << "\n";
    }
    if (!result.backupDir.empty()) std::cout << "Backups: " << result.backupDir << "\n";
    for (const auto& err : result.errors) std::cout << "  error: " << err << "\n";
    if (!result.errors.empty()) {
        std::cout << "Completed with errors. Fix the errors above or run 'fixedgpudlss revert --game "
                  << game.appId << "' to undo.\n";
    } else if (!result.applied.empty()) {
        std::cout << "Undo with: fixedgpudlss revert --game '" << game.appId << "'\n";
    }
    return result.ok ? 0 : 1;
}

int cmdRevert(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {"--game"}, {"--all"}, parsed, error)) return fail(global, error, 2);
    if (!parsed.pos.empty()) return fail(global, "revert does not take positional arguments; use --game <id> or --all", 2);
    const bool all = parsed.flags.count("--all") > 0;
    const bool hasGame = parsed.values.count("--game") > 0;
    if (all == hasGame) return fail(global, "specify exactly one of --all or --game <id>", 2);

    const std::vector<AppliedEntry> applied = listApplied();
    std::string scope = "all";
    std::string resolvedGameId;
    if (hasGame) {
        const std::string selector = parsed.values.at("--game");
        std::string resolveError;
        if (resolveAppliedGameId(applied, selector, resolvedGameId, resolveError) != 0) {
            return fail(global, resolveError);
        }
        scope = "game";
    }

    const std::vector<std::string> messages = all ? revertAllGames() : revertGame(resolvedGameId);
    bool hadError = false;
    for (const auto& m : messages) {
        if (str::startsWith(m, "error:")) hadError = true;
    }
    if (global.json) {
        Json j = Json::object();
        j["ok"] = !hadError;
        j["scope"] = scope;
        if (hasGame) j["gameId"] = resolvedGameId;
        j["messages"] = stringsToJson(messages);
        printJson(j);
        return hadError ? 1 : 0;
    }
    std::cout << "Revert (" << (all ? "all tracked changes" : resolvedGameId) << "):\n";
    for (const auto& m : messages) std::cout << "  " << m << "\n";
    return hadError ? 1 : 0;
}

int cmdStatus(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {}, {}, parsed, error)) return fail(global, error, 2);
    if (!parsed.pos.empty()) return fail(global, "status does not take positional arguments", 2);

    const std::vector<AppliedEntry> applied = listApplied();
    if (global.json) {
        Json j = Json::object();
        Json arr = Json::array();
        for (const auto& entry : applied) arr.push(appliedToJson(entry));
        j["applied"] = std::move(arr);
        j["count"] = static_cast<uint64_t>(applied.size());
        printJson(j);
        return 0;
    }
    if (applied.empty()) {
        std::cout << "No tracked changes. Profiles applied with 'fixedgpudlss apply' will appear here.\n";
        return 0;
    }
    std::cout << "Tracked changes (" << applied.size() << "):\n";
    for (const auto& entry : applied) {
        std::cout << "- [" << formatTimestamp(entry.timestamp) << "] "
                  << (entry.gameName.empty() ? entry.gameId : entry.gameName) << " (" << entry.gameId
                  << ") via " << entry.profileId << "\n";
        std::cout << "    target: " << entry.target << " [" << entry.mode << "]\n";
        if (entry.existed) std::cout << "    backup: " << entry.backupPath << "\n";
        else std::cout << "    created by FixedGPUDLSS; removed on revert\n";
    }
    std::cout << "\nUndo one game: fixedgpudlss revert --game <id>   Undo all: fixedgpudlss revert --all\n";
    return 0;
}

int cmdDiagnose(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {"--dir", "--write"}, {}, parsed, error)) return fail(global, error, 2);
    if (!parsed.pos.empty()) return fail(global, "diagnose does not take positional arguments", 2);

    const std::string extraDir = parsed.values.count("--dir") ? parsed.values.at("--dir") : "";
    const std::string writePath = parsed.values.count("--write") ? parsed.values.at("--write") : "";
    const GpuInfo gpu = detectAllGpus().front();
    const GameScanResult scan = scanAllGames(extraDir.empty() ? fs::path() : fs::path(extraDir));
    for (const auto& warning : scan.warnings) logWarn(warning);
    ProfileStore store;
    std::vector<std::string> profileIds;
    for (const auto& p : store.all()) profileIds.push_back(p.id);

    const std::vector<Finding> findings = runDiagnostics(gpu, scan.games, store.all());
    const std::string markdown = renderDiagnosticsMarkdown(gpu, findings, scan.games, store.all());

    std::string savedTo;
    if (!writePath.empty() && writePath != "-") {
        if (!fsutil::writeFileAtomic(fs::path(writePath), markdown)) {
            return fail(global, "could not write diagnostics report to " + writePath);
        }
        savedTo = fs::path(writePath).lexically_normal().string();
    }

    if (global.json) {
        Json j = Json::object();
        j["ok"] = true;
        j["gpu"] = gpuToJson(gpu);
        j["system"] = systemToJson();
        Json farr = Json::array();
        for (const auto& f : findings) farr.push(findingToJson(f));
        j["findings"] = std::move(farr);
        Json garr = Json::array();
        for (const auto& game : scan.games) garr.push(gameToJson(game));
        j["games"] = std::move(garr);
        j["profiles"] = stringsToJson(profileIds);
        j["markdown"] = markdown;
        j["savedTo"] = savedTo;
        printJson(j);
        return 0;
    }
    std::cout << markdown;
    if (!savedTo.empty()) std::cout << "\nReport written to " << savedTo << "\n";
    return 0;
}

int cmdAnalyzeImage(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {}, {}, parsed, error)) return fail(global, error, 2);
    if (parsed.pos.size() != 1) return fail(global, "usage: fixedgpudlss analyze-image <image-file>", 2);

    const ImageReport report = analyzeImage(fs::path(parsed.pos[0]));
    if (global.json) {
        printJson(report.toJson());
        return report.ok ? 0 : 1;
    }
    std::cout << report.formatText() << "\n";
    return report.ok ? 0 : 1;
}

int cmdDeployDll(const GlobalOptions& global, const std::vector<std::string>& args) {
    ParsedArgs parsed;
    std::string error;
    if (!parseOptions(args, {"--name", "--dir"}, {}, parsed, error)) return fail(global, error, 2);
    if (parsed.pos.size() != 2) {
        return fail(global, "usage: fixedgpudlss deploy-dll <game> <dll-path> [--name <dllname>] [--dir PATH]", 2);
    }
    const fs::path dllPath = fs::path(parsed.pos[1]);
    std::string dllName = parsed.values.count("--name") ? parsed.values.at("--name") : dllPath.filename().string();
    if (dllName.empty()) return fail(global, "could not determine the DLL name; pass --name <file.dll>", 2);

    const std::string extraDir = parsed.values.count("--dir") ? parsed.values.at("--dir") : "";
    const GameScanResult scan = scanAllGames(extraDir.empty() ? fs::path() : fs::path(extraDir));
    for (const auto& warning : scan.warnings) logWarn(warning);
    std::string findError;
    const int index = findGameIndex(scan.games, parsed.pos[0], findError);
    if (index < 0) return fail(global, findError);
    const GameEntry& game = scan.games[static_cast<size_t>(index)];

    std::string deployError;
    if (!deployUpscalerDll(game, dllPath, dllName, &deployError)) {
        return fail(global, deployError);
    }
    const fs::path target = gameExecutableDir(game) / dllName;
    const std::string note = "Only install DLLs from trusted/official sources, and check anti-cheat rules "
                             "before changing files in multiplayer games.";
    if (global.json) {
        Json j = Json::object();
        j["ok"] = true;
        j["gameId"] = game.appId;
        j["gameName"] = game.name;
        j["dllName"] = dllName;
        j["target"] = target.string();
        j["note"] = note;
        printJson(j);
        return 0;
    }
    std::cout << "Installed " << dllName << " for " << game.name << " (" << game.appId << ").\n";
    std::cout << "  Target: " << target.string() << "\n";
    std::cout << "  If a file already existed at the target, it was backed up automatically.\n";
    std::cout << "  Undo with: fixedgpudlss revert --game '" << game.appId << "'\n";
    std::cout << "Note: " << note << "\n";
    return 0;
}

void printHelp() {
    std::cout
        << kProjectName << " " << kVersion << " - universal GPU compatibility and visual fix toolkit\n\n"
        << "Usage: fixedgpudlss [global options] <command> [options]\n\n"
        << "Global options:\n"
        << "  --json              Machine-readable JSON on stdout\n"
        << "  --no-color          Disable colored log output\n"
        << "  -v, --verbose       Verbose diagnostics on stderr\n"
        << "  -q, --quiet         Only warnings/errors on stderr\n"
        << "  --config-dir DIR    Override the config directory (profiles/, state files)\n"
        << "  --data-dir DIR      Override the data directory (backups, state.json)\n"
        << "  -h, --help          Show help (also: fixedgpudlss <command> --help)\n"
        << "  --version           Show version\n\n"
        << "Commands:\n"
        << "  gpu                                    Detect GPUs and upscaler capabilities\n"
        << "  games [--dir PATH]                     Scan Steam, Lutris and an optional folder\n"
        << "  profiles                               List available fix profiles\n"
        << "  profile <id>                           Show one profile's actions\n"
        << "  recommend [--game ID] [--dir PATH]     Recommend profiles for this GPU/game\n"
        << "  plan <game> --profile <id> [--dir PATH]\n"
        << "                                         Preview a fix plan without changing files\n"
        << "  apply <game> --profile <id> [--dry-run] [--dir PATH]\n"
        << "                                         Write configs with automatic backups\n"
        << "  revert (--all | --game <id>)           Restore/remove files changed by apply\n"
        << "  status                                 List tracked changes and backups\n"
        << "  diagnose [--write PATH] [--dir PATH]   Run checks and print/save a Markdown report\n"
        << "  analyze-image <file>                   Analyze a screenshot for blur/color issues\n"
        << "  deploy-dll <game> <dll-path> [--name NAME] [--dir PATH]\n"
        << "                                         Back up and install a DLL beside the game exe\n\n"
        << "Typical flow:\n"
        << "  fixedgpudlss gpu\n"
        << "  fixedgpudlss recommend\n"
        << "  fixedgpudlss plan <game-id> --profile <profile-id>\n"
        << "  fixedgpudlss apply <game-id> --profile <profile-id>\n"
        << "  fixedgpudlss revert --game <game-id>\n\n"
        << "Profiles shipped in config/profiles:\n"
        << "  universal_safe, blur_fix, color_fix, clarity_color_fix, rtx_dlss_quality,\n"
        << "  gtx_fallback, amd_fsr_quality, intel_xess_quality, low_vram, latency_fix\n\n"
        << "FixedGPUDLSS does not inject DLSS into unsupported GPUs or games, bypass anti-cheat,\n"
        << "or download proprietary DLLs. All file edits are backed up and reversible.\n";
}

void printCommandHelp(const std::string& command) {
    if (command == "gpu") {
        std::cout << "Usage: fixedgpudlss gpu [--json]\n\n"
                  << "Detects NVIDIA, AMD, Intel and Apple GPUs (Linux sysfs/lspci, Windows display\n"
                  << "registry), classifies architecture and reports DLSS/FSR/XeSS/CAS capabilities.\n";
    } else if (command == "games") {
        std::cout << "Usage: fixedgpudlss games [--dir PATH] [--json]\n\n"
                  << "Scans Steam (libraryfolders.vdf, appmanifest_*.acf) and Lutris YAML entries, plus an\n"
                  << "optional standalone game folder. Reports engine, APIs, executable arch and upscaler DLLs.\n";
    } else if (command == "profiles") {
        std::cout << "Usage: fixedgpudlss profiles [--json]\n\nLists profiles loaded from config/profiles.\n";
    } else if (command == "profile") {
        std::cout << "Usage: fixedgpudlss profile <id> [--json]\n\nShows a profile's actions, target paths and platforms.\n";
    } else if (command == "recommend") {
        std::cout << "Usage: fixedgpudlss recommend [--game ID] [--dir PATH] [--json]\n\n"
                  << "Chooses a primary profile from GPU capabilities (RTX 50 -> rtx_dlss_quality,\n"
                  << "GTX 1080 Ti -> gtx_fallback, AMD -> amd_fsr_quality, Intel -> intel_xess_quality)\n"
                  << "and lists visual/VRAM/latency add-ons. With --game, notes DLSS/FSR DLL mismatches.\n";
    } else if (command == "plan") {
        std::cout << "Usage: fixedgpudlss plan <game> --profile <id> [--dir PATH] [--json]\n\n"
                  << "Resolves templates and shows every file that apply would write. Changes nothing.\n";
    } else if (command == "apply") {
        std::cout << "Usage: fixedgpudlss apply <game> --profile <id> [--dry-run] [--dir PATH] [--json]\n\n"
                  << "Writes the plan with automatic backups tracked in dataDir/state.json. Existing\n"
                  << "dxvk.conf content is preserved via FixedGPUDLSS marker blocks. Use --dry-run to preview.\n";
    } else if (command == "revert") {
        std::cout << "Usage: fixedgpudlss revert --game <id> | fixedgpudlss revert --all [--json]\n\n"
                  << "Restores backed-up files and removes files created by apply or deploy-dll.\n";
    } else if (command == "status") {
        std::cout << "Usage: fixedgpudlss status [--json]\n\nLists tracked applied changes and backup paths.\n";
    } else if (command == "diagnose") {
        std::cout << "Usage: fixedgpudlss diagnose [--write PATH] [--dir PATH] [--json]\n\n"
                  << "Runs GPU, display, profile and per-game upscaler checks. Prints a Markdown report\n"
                  << "and optionally saves it to PATH ('-' prints only).\n";
    } else if (command == "analyze-image") {
        std::cout << "Usage: fixedgpudlss analyze-image <file> [--json]\n\n"
                  << "Decodes PNG/JPEG/BMP/TGA and other stb_image formats and reports luma, contrast,\n"
                  << "Laplacian sharpness, edge strength, saturation, color cast, clipped pixels and\n"
                  << "dynamic range with tuning suggestions. This is a heuristic on one captured frame.\n";
    } else if (command == "deploy-dll") {
        std::cout << "Usage: fixedgpudlss deploy-dll <game> <dll-path> [--name NAME] [--dir PATH] [--json]\n\n"
                  << "Copies a user-supplied DLL (for example DXVK or an official upscaler update) beside\n"
                  << "the detected game executable, backing up any existing file so revert can restore it.\n";
    } else {
        std::cout << "Unknown command '" << command << "'. Run 'fixedgpudlss --help'.\n";
    }
}

std::string normalizeCommand(std::string cmd) {
    if (cmd == "detect") return "gpu";
    if (cmd == "scan") return "games";
    if (cmd == "doctor") return "diagnose";
    if (cmd == "list-profiles") return "profiles";
    if (cmd == "show-profile") return "profile";
    return cmd;
}

bool isKnownCommand(const std::string& cmd) {
    static const std::set<std::string> known = {
        "gpu", "games", "profiles", "profile", "recommend", "plan", "apply", "revert",
        "status", "diagnose", "analyze-image", "deploy-dll",
    };
    return known.count(cmd) > 0;
}

} // namespace

int runCli(int argc, char** argv) {
    GlobalOptions global;
    std::vector<std::string> args;
    std::string parseError;
    if (!parseGlobals(argc, argv, global, args, parseError)) {
        if (global.json) {
            Json j = Json::object();
            j["ok"] = false;
            j["error"] = parseError;
            std::cout << j.dump(2) << "\n";
        } else {
            std::cerr << "error: " << parseError << "\n";
        }
        return 2;
    }

    if (!global.configDir.empty() || !global.dataDir.empty()) {
        setDirectoryOverrides(global.configDir.empty() ? fs::path() : fs::path(global.configDir),
                              global.dataDir.empty() ? fs::path() : fs::path(global.dataDir));
    }
    setLogColor(!global.noColor && getEnvVar("NO_COLOR").empty() && stderrIsTty());
    setLogLevel(global.quiet ? LogLevel::Warn : (global.verbose ? LogLevel::Debug : LogLevel::Info));

    if (args.empty()) {
        printHelp();
        return 0;
    }
    if (args[0] == "--help" || args[0] == "-h" || args[0] == "help") {
        if (args.size() == 1) {
            printHelp();
            return 0;
        }
        const std::string target = normalizeCommand(args[1]);
        if (!isKnownCommand(target)) return fail(global, "unknown command '" + args[1] + "'", 2);
        printCommandHelp(target);
        return 0;
    }
    if (args[0] == "--version" || args[0] == "version") {
        if (global.json) {
            Json j = Json::object();
            j["name"] = kProjectName;
            j["version"] = kVersion;
            printJson(j);
        } else {
            std::cout << kProjectName << " " << kVersion << "\n";
        }
        return 0;
    }

    const std::string command = normalizeCommand(args[0]);
    if (!isKnownCommand(command)) {
        if (global.json) return fail(global, "unknown command '" + args[0] + "'", 2);
        std::cerr << "error: unknown command '" << args[0] << "'\n\n";
        printHelp();
        return 2;
    }
    std::vector<std::string> rest(args.begin() + 1, args.end());
    for (const auto& arg : rest) {
        if (arg == "--help" || arg == "-h") {
            printCommandHelp(command);
            return 0;
        }
    }

    if (command == "gpu") return cmdGpu(global, rest);
    if (command == "games") return cmdGames(global, rest);
    if (command == "profiles") return cmdProfiles(global, rest);
    if (command == "profile") return cmdProfile(global, rest);
    if (command == "recommend") return cmdRecommend(global, rest);
    if (command == "plan") return cmdPlan(global, rest);
    if (command == "apply") return cmdApply(global, rest);
    if (command == "revert") return cmdRevert(global, rest);
    if (command == "status") return cmdStatus(global, rest);
    if (command == "diagnose") return cmdDiagnose(global, rest);
    if (command == "analyze-image") return cmdAnalyzeImage(global, rest);
    if (command == "deploy-dll") return cmdDeployDll(global, rest);
    return 2;
}

} // namespace fgd
