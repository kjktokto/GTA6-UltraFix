#pragma once

#include "fixedgpudlss/Types.hpp"

#include <string>
#include <vector>

// Advisor — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct Recommendation {
    std::string profileId;
    std::string title;
    std::string reason;
    bool primary = false;
};

// Returns an ordered list of profile recommendations for the detected GPU and,
// when supplied, the game that will be modified. Recommendations are based on
// hardware capabilities, never on GPU model names alone.
std::vector<Recommendation> recommendProfiles(const GpuInfo& gpu, const GameEntry* game = nullptr);

// One-line summary of the upscaling paths available on this machine.
std::string describeUpscalerAvailability(const GpuInfo& gpu);

} // namespace fgd
