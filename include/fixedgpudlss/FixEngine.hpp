#pragma once

#include "fixedgpudlss/Types.hpp"

#include <filesystem>
#include <string>
#include <vector>

// FixEngine — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct AppliedEntry {
    std::string gameId;
    std::string gameName;
    std::string profileId;
    std::string target;
    std::string backupPath;
    bool existed = false;
    std::string mode;
    int64_t timestamp = 0;
};

struct ApplyResult {
    bool ok = false;
    std::vector<std::string> applied;
    std::vector<std::string> warnings;
    std::vector<std::string> errors;
    std::string backupDir;
};

FixPlan buildFixPlan(const GameEntry& game, const Profile& profile, const GpuInfo& gpu);
ApplyResult applyFixPlan(const GameEntry& game, const FixPlan& plan, bool dryRun);
std::vector<std::string> revertGame(const std::string& gameId);
std::vector<std::string> revertAllGames();
std::vector<AppliedEntry> listApplied(const std::string& gameId = "");
// Directory where DLLs and dxvk.conf are placed: the detected game executable's
// folder, or the install directory when no executable was found.
std::filesystem::path gameExecutableDir(const GameEntry& game);
bool deployUpscalerDll(const GameEntry& game,
                       const std::filesystem::path& dllPath,
                       const std::string& dllName,
                       std::string* error = nullptr);
std::string profileCompatibilityWarning(const Profile& profile, const GpuInfo& gpu);

} // namespace fgd
