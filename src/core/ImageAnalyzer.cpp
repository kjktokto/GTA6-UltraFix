#include "fixedgpudlss/ImageAnalyzer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <utility>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/StringUtil.hpp"

// Unit: ImageAnalyzer. See include/fixedgpudlss/ImageAnalyzer.hpp for the contract.
namespace fgd {

namespace {

double clamp01(double v) {
    return std::max(0.0, std::min(1.0, v));
}

double lumaBinPercentile(const std::array<uint64_t, 256>& hist, uint64_t total, double fraction) {
    if (total == 0) return 0.0;
    uint64_t cumulative = 0;
    for (int i = 0; i < 256; ++i) {
        cumulative += hist[static_cast<size_t>(i)];
        if (static_cast<double>(cumulative) >= fraction * static_cast<double>(total)) return static_cast<double>(i);
    }
    return 255.0;
}

} // namespace

Json ImageReport::toJson() const {
    Json j = Json::object();
    j["ok"] = ok;
    j["file"] = file;
    if (!ok) {
        j["error"] = error;
        return j;
    }
    j["width"] = width;
    j["height"] = height;
    j["metrics"] = Json::object();
    Json& m = j["metrics"];
    m["meanLuma"] = meanLuma;
    m["contrastStdDev"] = contrastStdDev;
    m["sharpnessLaplacian"] = sharpnessLaplacian;
    m["edgeStrength"] = edgeStrength;
    m["saturation"] = saturation;
    m["colorCastPct"] = colorCast;
    m["meanR"] = meanR;
    m["meanG"] = meanG;
    m["meanB"] = meanB;
    m["clippedBlackPct"] = clippedBlackPct;
    m["clippedWhitePct"] = clippedWhitePct;
    m["dynamicRangePct"] = dynamicRangePct;
    j["verdict"] = verdict;
    Json suggestionsJson = Json::array();
    for (const auto& s : suggestions) {
        suggestionsJson.push(s);
    }
    j["suggestions"] = std::move(suggestionsJson);
    return j;
}

std::string ImageReport::formatText() const {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "FixedGPUDLSS image report\n";
    out << "File: " << file << "\n";
    if (!ok) {
        out << "Status: could not analyze image\n";
        out << "Error: " << error << "\n";
        return out.str();
    }
    out << "Resolution: " << width << " x " << height << "\n";
    out << "Verdict: " << verdict << "\n\n";
    out << "Luma mean: " << meanLuma << "   Contrast (std dev): " << contrastStdDev << "\n";
    const double relativeSharpness = sharpnessLaplacian / std::max(contrastStdDev, 0.02);
    out << "Sharpness (mean |Laplacian|): " << sharpnessLaplacian
        << "   Edge strength: " << edgeStrength
        << "   Relative sharpness: " << relativeSharpness << "\n";
    out << "Saturation (mean HSV): " << saturation << "\n";
    out << "Mean channels: R " << meanR << "   G " << meanG << "   B " << meanB
        << "   Color cast: " << std::setprecision(1) << colorCast << "%\n";
    out << "Dynamic range (p1-p99): " << dynamicRangePct << "%"
        << "   Clipped black: " << clippedBlackPct << "%"
        << "   Clipped white: " << clippedWhitePct << "%\n";
    out << "\nSuggestions:\n";
    if (suggestions.empty()) {
        out << "  - None.\n";
    } else {
        for (const auto& s : suggestions) out << "  - " << s << "\n";
    }
    return out.str();
}

ImageReport analyzeImage(const std::filesystem::path& path) {
    ImageReport report;
    report.file = path.string();

    if (!fsutil::isRegularFile(path)) {
        report.error = "file does not exist or is not a regular file";
        return report;
    }
    auto bytes = fsutil::readFile(path);
    if (!bytes) {
        report.error = "could not read file";
        return report;
    }
    if (bytes->empty()) {
        report.error = "file is empty";
        return report;
    }
    if (bytes->size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        report.error = "file is too large to decode";
        return report;
    }

    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(
        reinterpret_cast<const stbi_uc*>(bytes->data()), static_cast<int>(bytes->size()),
        &width, &height, &channels, 4);
    if (!pixels) {
        const char* reason = stbi_failure_reason();
        report.error = std::string("unsupported or corrupt image") +
                       (reason && *reason ? std::string(": ") + reason : std::string());
        return report;
    }
    if (width <= 0 || height <= 0) {
        stbi_image_free(pixels);
        report.error = "decoder returned invalid dimensions";
        return report;
    }

    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<float> luma(pixelCount, 0.0f);
    std::array<uint64_t, 256> lumaHist{};
    lumaHist.fill(0);

    double sumLuma = 0.0;
    double sumLumaSq = 0.0;
    double sumR = 0.0;
    double sumG = 0.0;
    double sumB = 0.0;
    double sumSaturation = 0.0;
    uint64_t clippedBlack = 0;
    uint64_t clippedWhite = 0;

    for (size_t i = 0; i < pixelCount; ++i) {
        const stbi_uc* p = pixels + i * 4;
        const double r = static_cast<double>(p[0]) / 255.0;
        const double g = static_cast<double>(p[1]) / 255.0;
        const double b = static_cast<double>(p[2]) / 255.0;
        const double l = clamp01(0.2126 * r + 0.7152 * g + 0.0722 * b);
        luma[i] = static_cast<float>(l);

        sumR += r;
        sumG += g;
        sumB += b;
        sumLuma += l;
        sumLumaSq += l * l;

        const double maxC = std::max({r, g, b});
        const double minC = std::min({r, g, b});
        sumSaturation += maxC > 1e-9 ? (maxC - minC) / maxC : 0.0;

        if (r <= 0.02 && g <= 0.02 && b <= 0.02) ++clippedBlack;
        if (r >= 0.98 && g >= 0.98 && b >= 0.98) ++clippedWhite;
        const int bin = std::max(0, std::min(255, static_cast<int>(std::lround(l * 255.0))));
        ++lumaHist[static_cast<size_t>(bin)];
    }

    const double n = static_cast<double>(pixelCount);
    report.width = width;
    report.height = height;
    report.meanR = sumR / n;
    report.meanG = sumG / n;
    report.meanB = sumB / n;
    report.meanLuma = sumLuma / n;
    const double variance = std::max(0.0, sumLumaSq / n - report.meanLuma * report.meanLuma);
    report.contrastStdDev = std::sqrt(variance);
    report.saturation = sumSaturation / n;
    report.clippedBlackPct = 100.0 * static_cast<double>(clippedBlack) / n;
    report.clippedWhitePct = 100.0 * static_cast<double>(clippedWhite) / n;

    const double maxMean = std::max({report.meanR, report.meanG, report.meanB});
    const double minMean = std::min({report.meanR, report.meanG, report.meanB});
    report.colorCast = std::min(100.0, 100.0 * (maxMean - minMean) / std::max(report.meanLuma, 0.05));

    const uint64_t totalPixels = static_cast<uint64_t>(pixelCount);
    const double p1 = lumaBinPercentile(lumaHist, totalPixels, 0.01);
    const double p99 = lumaBinPercentile(lumaHist, totalPixels, 0.99);
    report.dynamicRangePct = 100.0 * std::max(0.0, p99 - p1) / 255.0;

    double lapSum = 0.0;
    double gradSum = 0.0;
    uint64_t interiorCount = 0;
    if (width >= 3 && height >= 3) {
        for (int y = 1; y < height - 1; ++y) {
            for (int x = 1; x < width - 1; ++x) {
                const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
                const double c = luma[idx];
                const double up = luma[idx - static_cast<size_t>(width)];
                const double down = luma[idx + static_cast<size_t>(width)];
                const double left = luma[idx - 1];
                const double right = luma[idx + 1];
                lapSum += std::fabs(4.0 * c - up - down - left - right);
                const double gx = right - left;
                const double gy = down - up;
                gradSum += std::sqrt(gx * gx + gy * gy);
                ++interiorCount;
            }
        }
    }
    if (interiorCount > 0) {
        report.sharpnessLaplacian = lapSum / static_cast<double>(interiorCount);
        report.edgeStrength = gradSum / static_cast<double>(interiorCount);
    }
    stbi_image_free(pixels);

    const double relativeSharpness = report.sharpnessLaplacian / std::max(report.contrastStdDev, 0.02);
    const bool nearlyFlat = report.contrastStdDev < 0.02;
    const bool likelyBlurry = !nearlyFlat &&
                              (report.sharpnessLaplacian < 0.0045 || relativeSharpness < 0.055);
    const bool lowDynamicRange = report.dynamicRangePct < 55.0 || report.contrastStdDev < 0.09;
    const bool washedOut = report.saturation < 0.16 && report.meanLuma > 0.18 && report.meanLuma < 0.9;
    const bool oversaturated = report.saturation > 0.62;
    const bool colorCast = report.colorCast > 20.0 && report.saturation > 0.05;
    const bool clippedHighlights = report.clippedWhitePct > 8.0;
    const bool crushedShadows = report.clippedBlackPct > 20.0;

    std::vector<std::string> concerns;
    if (report.meanLuma < 0.015 && nearlyFlat) concerns.push_back("frame is almost completely black");
    if (nearlyFlat) concerns.push_back("very low contrast / flat frame");
    if (likelyBlurry) concerns.push_back("likely blurry or soft");
    if (washedOut) concerns.push_back("washed-out colors");
    if (oversaturated) concerns.push_back("oversaturated colors");
    if (colorCast) concerns.push_back("noticeable color cast");
    if (clippedHighlights) concerns.push_back("clipped highlights");
    if (crushedShadows) concerns.push_back("crushed shadows");
    if (lowDynamicRange && !nearlyFlat && !washedOut) concerns.push_back("low dynamic range");

    if (concerns.empty()) {
        report.verdict = "No obvious blur or color problem detected by the heuristic.";
    } else {
        report.verdict = "Possible issues: " + str::join(concerns, "; ") + ".";
    }

    if (report.meanLuma < 0.015 && nearlyFlat) {
        report.suggestions.push_back(
            "The frame is almost black or uniform. Capture a representative gameplay frame in a lit scene "
            "before judging sharpening or color.");
    }
    if (likelyBlurry) {
        report.suggestions.push_back(
            "Image looks soft. Check render resolution scale, DLSS/FSR/XeSS mode, TAA sharpening and "
            "disable motion blur/film grain for a still test. Try the blur_fix or clarity_color_fix profile, "
            "or raise casSharpness toward 0.35-0.50.");
    }
    if (washedOut || lowDynamicRange) {
        report.suggestions.push_back(
            "Colors/contrast look flat. Make sure RGB range is Full (0-255) instead of Limited (16-235) "
            "on both GPU and display, match SDR/HDR output modes across game, Proton and desktop, and avoid "
            "stacking tone-mapping or sharpening filters. For SDR output try the color_fix profile.");
    }
    if (colorCast) {
        std::ostringstream msg;
        msg << std::fixed << std::setprecision(2)
            << "Check for a color cast (mean channels R " << report.meanR << ", G " << report.meanG
            << ", B " << report.meanB << "). Disable Night Light/night mode, reset GPU color temperature/"
               "digital vibrance, check monitor picture modes and ICC profiles, and reset the game's "
               "brightness/color calibration.";
        report.suggestions.push_back(msg.str());
    }
    if (oversaturated) {
        report.suggestions.push_back(
            "Colors look oversaturated. Lower saturation/digital vibrance or in-game color settings and "
            "remove stacked LUT/ReShade/vkBasalt color effects.");
    }
    if (clippedHighlights) {
        report.suggestions.push_back(
            "Highlights are clipped. Lower in-game brightness/exposure or HDR paper white, and avoid "
            "stacking contrast LUTs on already bright scenes.");
    }
    if (crushedShadows) {
        report.suggestions.push_back(
            "Shadows are crushed. Raise black level/gamma slightly, verify limited/full RGB range, and "
            "reduce contrast if a LUT is active.");
    }
    if (report.suggestions.empty()) {
        report.suggestions.push_back(
            "No automatic correction is suggested. If the scene still looks wrong, compare a second "
            "screenshot with overlays/filters disabled.");
    }

    report.ok = true;
    return report;
}

} // namespace fgd
