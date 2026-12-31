#pragma once

#include "fixedgpudlss/Json.hpp"

#include <filesystem>
#include <string>
#include <vector>

// ImageAnalyzer — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct ImageReport {
    bool ok = false;
    std::string file;
    int width = 0;
    int height = 0;

    double meanLuma = 0.0;
    double contrastStdDev = 0.0;
    double sharpnessLaplacian = 0.0;
    double edgeStrength = 0.0;
    double saturation = 0.0;
    double colorCast = 0.0;
    double meanR = 0.0;
    double meanG = 0.0;
    double meanB = 0.0;
    double clippedBlackPct = 0.0;
    double clippedWhitePct = 0.0;
    double dynamicRangePct = 0.0;

    std::string verdict;
    std::vector<std::string> suggestions;
    std::string error;

    Json toJson() const;
    std::string formatText() const;
};

ImageReport analyzeImage(const std::filesystem::path& path);

} // namespace fgd
