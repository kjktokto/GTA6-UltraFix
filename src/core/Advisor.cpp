#include "fixedgpudlss/Advisor.hpp"

#include <algorithm>
#include <utility>

#include "fixedgpudlss/StringUtil.hpp"

// Unit: Advisor. See include/fixedgpudlss/Advisor.hpp for the contract.
namespace fgd {

namespace {

bool hasKind(const GameEntry& game, UpscalerKind kind) {
    for (const auto& dll : game.upscalers) {
        if (dll.kind == kind) return true;
    }
    return false;
}

std::string joinKinds(const GameEntry& game) {
    std::vector<std::string> names;
    for (const auto& dll : game.upscalers) {
        const std::string name = toString(dll.kind);
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    }
    return str::join(names, ", ");
}

std::string gameContext(const GpuInfo& gpu, const GameEntry* game) {
    if (!game) return {};
    std::string text;
    if (game->upscalers.empty()) {
        text += " No upscaler libraries were found inside the game folder; enable the game's own "
                "FSR/XeSS/DLSS option if it offers one. FixedGPUDLSS configures existing renderers "
                "and sharpening layers; it does not inject DLSS into games that do not support it.";
    } else {
        text += " Upscaler libraries detected in the game folder: " + joinKinds(game) + ".";
        if (!gpu.supportsDlss && (hasKind(*game, UpscalerKind::DlssSuperResolution) ||
                                  hasKind(*game, UpscalerKind::DlssFrameGeneration) ||
                                  hasKind(*game, UpscalerKind::DlssRayReconstruction))) {
            text += " The game ships DLSS libraries, but this GPU cannot run native DLSS; "
                    "choose the game's FSR/XeSS option or use CAS sharpening instead.";
        } else if (gpu.supportsDlss && hasKind(*game, UpscalerKind::Fsr)) {
            text += " FSR is also present and is a useful fallback (or Frame Generation option on RTX 20/30).";
        }
    }
    if (str::lower(game->exeArch) == "x86") {
        text += " The main executable is 32-bit; many current DLSS/XeSS binaries are 64-bit only.";
    }
    return text;
}

} // namespace

std::string describeUpscalerAvailability(const GpuInfo& gpu) {
    std::string out;
    if (gpu.supportsDlss) {
        out = "Native DLSS: Super Resolution + Ray Reconstruction";
        if (gpu.supportsDlssFrameGen) out += " + Frame Generation";
        else out += " (Frame Generation needs RTX 40/50)";
    } else {
        out = "Native DLSS: unavailable (NVIDIA RTX-only)";
    }
    out += " | FSR: game-provided | XeSS: game-provided (XMX/DP4a) | CAS sharpening: available";
    return out;
}

std::vector<Recommendation> recommendProfiles(const GpuInfo& gpu, const GameEntry* game) {
    std::vector<Recommendation> out;
    const std::string context = gameContext(gpu, game);

    if (gpu.supportsDlss) {
        Recommendation primary;
        primary.profileId = "rtx_dlss_quality";
        primary.title = "RTX DLSS Quality";
        primary.primary = true;
        if (gpu.arch == GpuArch::NvidiaBlackwell) {
            primary.reason = "Blackwell (RTX 50) supports DLSS Super Resolution, Ray Reconstruction and "
                             "Frame Generation with a current driver. This profile writes a concise DLSS "
                             "quality checklist and notes the Linux/Proton NVAPI switch.";
        } else if (gpu.arch == GpuArch::NvidiaAda) {
            primary.reason = "Ada (RTX 40) supports DLSS Super Resolution, Ray Reconstruction and Frame "
                             "Generation. Use Quality mode at 1440p/4K and keep headroom when Frame "
                             "Generation is enabled.";
        } else {
            primary.reason = "This RTX GPU supports DLSS Super Resolution and Ray Reconstruction. "
                             "Frame Generation is only available on RTX 40/50; use FSR Frame Generation "
                             "in games that offer it if needed.";
        }
        primary.reason += context;
        out.push_back(std::move(primary));
    } else if (gpu.vendor == GpuVendor::Nvidia) {
        Recommendation primary;
        primary.profileId = "gtx_fallback";
        primary.title = "GTX / Non-RTX Fallback";
        primary.primary = true;
        if (gpu.arch == GpuArch::NvidiaPascal) {
            primary.reason = "Pascal (GTX 10 series, including the GTX 1080 Ti) has no Tensor cores, so "
                             "native DLSS is unavailable. Its raster performance is still strong: use the "
                             "game's FSR/XeSS option where offered and add light CAS/DLS sharpening.";
        } else {
            primary.reason = "This NVIDIA GPU has no native DLSS path. The fallback profile configures "
                             "FSR/XeSS guidance, DXVK filtering and vkBasalt sharpening that work on "
                             "Maxwell, Pascal and GTX 16-series cards.";
        }
        primary.reason += context;
        out.push_back(std::move(primary));
    } else if (gpu.vendor == GpuVendor::Amd) {
        Recommendation primary;
        primary.profileId = "amd_fsr_quality";
        primary.title = "AMD FSR Quality";
        primary.primary = true;
        if (gpu.arch == GpuArch::AmdRdna4) {
            primary.reason = "RDNA 4 (Radeon RX 9000) supports FSR 4 in games/drivers that expose it, "
                             "with FSR 3.1/2 as fallback. Use Quality mode and a light CAS pass.";
        } else if (gpu.arch == GpuArch::AmdRdna3 || gpu.arch == GpuArch::AmdRdna2) {
            primary.reason = "RDNA 2/3 supports FSR 2/3 and FSR Frame Generation where games offer it; "
                             "FSR 4 depends on game/driver support and is not assumed here. This profile "
                             "sets FSR quality guidance, DXVK filtering and vkBasalt CAS.";
        } else {
            primary.reason = "AMD GPUs use FSR/CAS rather than DLSS. This profile provides native FSR "
                             "quality guidance, DXVK filtering and light vkBasalt CAS sharpening.";
        }
        primary.reason += context;
        out.push_back(std::move(primary));
    } else if (gpu.vendor == GpuVendor::Intel) {
        Recommendation primary;
        primary.profileId = "intel_xess_quality";
        primary.title = "Intel XeSS Quality";
        primary.primary = true;
        if (gpu.arch == GpuArch::IntelArc) {
            primary.reason = "Intel Arc runs XeSS on XMX hardware, with FSR as a fallback. This profile "
                             "sets XeSS quality guidance, DXVK filtering and light vkBasalt CAS.";
        } else {
            primary.reason = "Intel integrated graphics can use XeSS DP4a where a game offers it, or "
                             "FSR otherwise. This profile keeps the settings conservative.";
        }
        primary.reason += context;
        out.push_back(std::move(primary));
    } else {
        Recommendation primary;
        primary.profileId = "universal_safe";
        primary.title = "Universal Safe";
        primary.primary = true;
        primary.reason = "The GPU vendor was not detected. The universal profile only writes conservative "
                         "settings that every Vulkan/DXVK setup can ignore safely.";
        primary.reason += context;
        out.push_back(std::move(primary));
    }

    Recommendation blur;
    blur.profileId = "blur_fix";
    blur.title = "Blur / Soft Image Fix";
    blur.reason = "Reduces softness from TAA and upscaling with higher anisotropic filtering, a small "
                  "negative LOD bias and vkBasalt DLS+CAS. Use clarity_color_fix instead if you also "
                  "want the color LUT in the same vkBasalt config.";
    out.push_back(std::move(blur));

    Recommendation color;
    color.profileId = "color_fix";
    color.title = "Washed-Out Color / Contrast Fix";
    color.reason = "Applies the bundled gentle contrast+vibrance SDR LUT through vkBasalt (or exports the "
                   "cube file for ReShade), and lists checks for limited RGB range, HDR/SDR mismatch and "
                   "color casts. Do not use the LUT on HDR output.";
    out.push_back(std::move(color));

    if (gpu.vramMb > 0 && gpu.vramMb <= 6144) {
        Recommendation low;
        low.profileId = "low_vram";
        low.title = "Low VRAM Guard";
        low.reason = "Only " + std::to_string(gpu.vramMb) + " MB of VRAM was reported. This profile caps "
                     "DXVK's reported memory budget (not a hard limit) and adds texture-pressure advice.";
        out.push_back(std::move(low));
    }

    Recommendation latency;
    latency.profileId = "latency_fix";
    latency.title = "Latency / Frame Pacing";
    latency.reason = "Sets DXVK frame latency to 1 and provides a checklist for Reflex/Anti-Lag, VRR frame "
                     "caps and reducing stutter. Safe to combine with any of the profiles above.";
    out.push_back(std::move(latency));

    return out;
}

} // namespace fgd
