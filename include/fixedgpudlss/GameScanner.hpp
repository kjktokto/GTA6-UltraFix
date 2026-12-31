#pragma once

#include "fixedgpudlss/Types.hpp"

#include <filesystem>
#include <string>
#include <vector>

// GameScanner — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct GameScanResult {
    std::vector<GameEntry> games;
    std::vector<std::string> warnings;
};

GameScanResult scanAllGames(const std::filesystem::path& extraDir = {});
GameEntry scanManualDirectory(const std::filesystem::path& dir);
void refreshGameUpscalers(GameEntry& game);

} // namespace fgd
