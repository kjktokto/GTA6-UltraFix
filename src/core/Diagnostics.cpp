#include "fixedgpudlss/Diagnostics.hpp"

#include <algorithm>
#include <sstream>
#include <string>
#include <utility>

#include "fixedgpudlss/Advisor.hpp"
#include "fixedgpudlss/FixEngine.hpp"
#include "fixedgpudlss/Platform.hpp"
#include "fixedgpudlss/StringUtil.hpp"
#include "fixedgpudlss/Version.hpp"

// Unit: Diagnostics. See include/fixedgpudlss/Diagnostics.hpp for the contract.
namespace fgd {

namespace {

Finding makeFinding(std::string id, std::string category, Severity severity, std::string title,
                    std::string detail, std::string suggestion) {
    Finding f;
    f.id = std::move(id);
    f.category = std::move(category);
    f.severity = severity;
    f.title = std::move(title);
    f.detail = std::move(detail);
    f.suggestion = std::move(suggestion);
    return f;
}

bool hasUpscalerKind(const GameEntry& game, UpscalerKind kind) {
    for (const auto& dll : game.upscalers) {
        if (dll.kind == kind) return true;
    }
    return false;
}

std::string upscalerSummary(const GameEntry& game) {
    if (game.upscalers.empty()) return "none detected";
    std::vector<std::string> parts;
    for (const auto& dll : game.upscalers) {
        parts.push_back(std::string(toString(dll.kind)) + " (" + dll.filename + ")");
    }
    return str::join(parts, ", ");
}

std::string markdownCell(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        if (c == '|') out += "\\|";
        else if (c == '\n' || c == '\r') out.push_back(' ');
        else out.push_back(c);
    }
    return out;
}

int severityRank(Severity s) {
    switch (s) {
        case Severity::Critical: return 3;
        case Severity::Warning: return 2;
        case Severity::Note: return 1;
        case Severity::Info: return 0;
    }
    return 0;
}

} // namespace

std::vector<Finding> runDiagnostics(const GpuInfo& gpu,
                                    const std::vector<GameEntry>& games,
                                    const std::vector<Profile>& profiles) {
    std::vector<Finding> findings;
    const PlatformInfo& info = platformInfo();

    if (gpu.vendor == GpuVendor::Unknown) {
        findings.push_back(makeFinding(
            "gpu-unknown", "gpu", Severity::Critical, "No supported GPU was detected",
            "The primary device is reported as '" + gpu.name + "'. Hardware detection could not identify "
            "a supported NVIDIA, AMD, Intel or Apple GPU. Driverless or virtual machines and some "
            "containers do not expose GPU information.",
            "Install/repair the vendor driver, verify the GPU is visible to the OS, then rerun "
            "'fixedgpudlss gpu'. Until then use the universal_safe profile only."));
    }

    if (gpu.vendor == GpuVendor::Nvidia) {
        if (gpu.supportsDlss && gpu.arch == GpuArch::NvidiaBlackwell) {
            findings.push_back(makeFinding(
                "gpu-blackwell", "gpu", Severity::Info, "NVIDIA Blackwell GPU detected",
                gpu.name + " supports DLSS Super Resolution, Ray Reconstruction and Frame Generation "
                "(when the game implements them). DLSS 4-class features depend on the game's DLSS "
                "integration and a current NVIDIA driver; a newer nvngx_dlss.dll alone does not add "
                "features the game never calls.",
                "Use 'rtx_dlss_quality' and open its recommendations file. On Linux/Proton keep Proton "
                "and the NVIDIA driver current and try PROTON_ENABLE_NVAPI=1 if DLSS is greyed out."));
        } else if (gpu.supportsDlss && gpu.arch == GpuArch::NvidiaAda) {
            findings.push_back(makeFinding(
                "gpu-ada", "gpu", Severity::Info, "NVIDIA Ada RTX GPU detected",
                gpu.name + " supports DLSS Super Resolution, Ray Reconstruction and Frame Generation. "
                "Frame Generation still needs game support and works best from a base rate of roughly "
                "45-60 FPS.",
                "Use 'rtx_dlss_quality'. Avoid stacking in-game sharpening with vkBasalt DLS/CAS; "
                "start with one sharpener at 0.25-0.40."));
        } else if (gpu.supportsDlss && gpu.arch == GpuArch::NvidiaAmpere) {
            findings.push_back(makeFinding(
                "gpu-ampere", "gpu", Severity::Note, "NVIDIA Ampere RTX GPU detected",
                gpu.name + " supports DLSS Super Resolution and Ray Reconstruction. DLSS Frame "
                "Generation is an RTX 40/50 feature; games that also offer FSR Frame Generation can "
                "use that instead.",
                "Use 'rtx_dlss_quality'. Ignore Frame Generation tips in the profile unless the game "
                "offers an alternative frame-generation path such as FSR FG."));
        } else if (gpu.supportsDlss) {
            findings.push_back(makeFinding(
                "gpu-turing-rtx", "gpu", Severity::Note, "NVIDIA Turing RTX GPU detected",
                gpu.name + " supports DLSS Super Resolution and Ray Reconstruction. It does not have "
                "the optical-flow hardware used for DLSS Frame Generation.",
                "Use 'rtx_dlss_quality' for the DLSS checklist and 'blur_fix' if the image is soft."));
        } else {
            std::string archNote;
            if (gpu.arch == GpuArch::NvidiaPascal) {
                archNote = "Pascal has no Tensor cores. The GTX 1080 Ti and other Pascal cards remain "
                           "strong raster GPUs but cannot run native DLSS; FSR/XeSS (where offered) "
                           "and CAS/DLS sharpening are the supported paths. Pascal's 11 GB on the "
                           "1080 Ti is still useful at 1440p/4K.";
            } else if (gpu.arch == GpuArch::NvidiaMaxwell || gpu.arch == GpuArch::NvidiaKepler) {
                archNote = "This Maxwell/Kepler GPU has no Tensor cores and cannot run native DLSS. "
                           "Use the game's FSR/XeSS option if offered, or vkBasalt DLS/CAS sharpening.";
            } else {
                archNote = "This NVIDIA GPU has no usable RT/Tensor path for DLSS (GTX 16-series cards "
                           "are Turing but lack RT/Tensor cores). Use FSR/XeSS where a game offers them "
                           "and add light CAS/DLS sharpening.";
            }
            findings.push_back(makeFinding(
                "gpu-no-dlss", "gpu", Severity::Warning, "No native DLSS on this NVIDIA GPU",
                gpu.name + ": " + archNote,
                "Use 'gtx_fallback' (or 'universal_safe') and prefer in-game FSR/XeSS Quality modes "
                "over expensive supersampling. Do not apply 'rtx_dlss_quality'."));
        }

#ifndef _WIN32
        if (gpu.driverVersion.empty()) {
            findings.push_back(makeFinding(
                "gpu-nvidia-driver", "driver", Severity::Warning,
                "NVIDIA kernel driver version not found",
                "Could not read a version from /proc/driver/nvidia/version. Either the proprietary "
                "NVIDIA driver is not loaded/installed or the GPU is handled by another driver stack.",
                "Install the current NVIDIA driver for your distribution (or nvidia-open on supported "
                "GPUs) and reboot before tuning games."));
        }
#endif
    } else if (gpu.vendor == GpuVendor::Amd) {
        std::string detail = gpu.name + " (" + toString(gpu.arch) + ") uses FSR, FSR Frame Generation "
                             "and CAS for upscaling/sharpening. Native DLSS is NVIDIA RTX-only; games "
                             "that only ship DLSS will not expose it on this GPU.";
        if (gpu.arch == GpuArch::AmdRdna4) {
            detail += " RDNA 4 supports FSR 4 in games/drivers that expose it; FSR 3.1/2 remains the "
                      "compatibility fallback.";
        }
        findings.push_back(makeFinding(
            "gpu-amd", "gpu", Severity::Info, "AMD GPU detected", detail,
            "Use 'amd_fsr_quality'. If a game offers XeSS as well as FSR, XeSS can also run on AMD "
            "hardware via DP4a; compare image quality in the title's benchmark."));
    } else if (gpu.vendor == GpuVendor::Intel) {
        std::string detail = gpu.name + " (" + toString(gpu.arch) + ") can use XeSS in games that offer "
                             "it (XMX on Arc, DP4a on many integrated/discrete GPUs) and FSR as a "
                             "vendor-neutral fallback. Native DLSS is NVIDIA RTX-only.";
        if (gpu.arch == GpuArch::IntelArc) {
            detail += " Resizable BAR is strongly recommended for Arc performance.";
        }
        findings.push_back(makeFinding(
            "gpu-intel", "gpu", Severity::Info, "Intel GPU detected", detail,
            "Use 'intel_xess_quality'. Keep the Intel graphics driver current; for Arc also enable "
            "Resizable BAR in firmware."));
    } else if (gpu.vendor == GpuVendor::Apple) {
        findings.push_back(makeFinding(
            "gpu-apple", "gpu", Severity::Note, "Apple GPU detected",
            "Apple Silicon GPUs do not use DLSS or the DXVK/vkBasalt stack. Game support for FSR/XeSS "
            "and MetalFX varies by title, and FixedGPUDLSS can only provide general recommendations.",
            "Use 'universal_safe' for guidance notes; prefer the game's native MetalFX/FSR options."));
    }

    if (gpu.vendor != GpuVendor::Unknown) {
        if (gpu.vramMb == 0) {
            findings.push_back(makeFinding(
                "gpu-vram-unknown", "gpu", Severity::Note, "VRAM size not reported",
                "The detector could not read a VRAM size for " + gpu.name + ". Recommendation and "
                "low-VRAM checks therefore stay conservative.",
                "If games run out of memory, apply 'low_vram' manually or check 'fixedgpudlss gpu' "
                "after a driver update."));
        } else if (gpu.vramMb < 4096) {
            findings.push_back(makeFinding(
                "gpu-vram-low", "gpu", Severity::Warning, "Very low VRAM",
                std::to_string(gpu.vramMb) + " MB of VRAM is below the 4 GB comfort zone for modern "
                "upscalers and high-resolution textures.",
                "Use 'low_vram', lower texture quality, avoid Frame Generation, and prefer "
                "Performance/Balanced upscaling at 1080p."));
        } else if (gpu.vramMb <= 6144) {
            findings.push_back(makeFinding(
                "gpu-vram-mid", "gpu", Severity::Note, "Limited VRAM",
                std::to_string(gpu.vramMb) + " MB of VRAM is workable at 1080p, but 1440p/4K with "
                "ray tracing or Frame Generation can exceed it and cause stutter or texture streaming "
                "problems.",
                "Apply 'low_vram' for demanding titles and keep textures at High or below when the "
                "game reports VRAM pressure."));
        }
    }

    const auto displays = detectDisplays();
    bool anyHdr = false;
    std::vector<std::string> hdrNames;
    for (const auto& d : displays) {
        if (d.hdrMetadataPresent) {
            anyHdr = true;
            if (!d.name.empty()) hdrNames.push_back(d.name);
        }
    }
    if (anyHdr) {
        findings.push_back(makeFinding(
            "display-hdr", "display", Severity::Note, "HDR metadata present on a display",
            "HDR metadata was found on: " + str::join(hdrNames, ", ") + ". SDR LUTs, limited/full RGB "
            "range advice and desktop contrast LUTs do not apply cleanly to HDR output and can crush "
            "or wash out highlights.",
            "For HDR games, use the in-game HDR calibration and OS compositor HDR settings; use "
            "'color_fix' only for SDR output or a separate SDR game profile."));
    }
    if (isSteamDeckLike()) {
        findings.push_back(makeFinding(
            "handheld", "platform", Severity::Note, "Handheld / Steam Deck-like device detected",
            "The device reports itself as a Steam Deck-style handheld. Vulkan/DXVK and vkBasalt are "
            "usually available, but GPU headroom and display brightness are limited.",
            "Prefer 1280x800/800p with FSR Balanced/Performance and a 30-40 FPS cap; keep vkBasalt "
            "effects to CAS or one combined DLS+CAS pass."));
    }

    const bool onlyBuiltinFallback =
        profiles.size() == 1 && profiles.front().id == "universal_safe" &&
        profiles.front().name.find("(built-in)") != std::string::npos;
    if (profiles.empty() || onlyBuiltinFallback) {
        findings.push_back(makeFinding(
            "profiles-empty", "profiles", Severity::Warning, "No profile JSON files loaded",
            "No profile JSON files were found in the source/install/user profile directories, so only "
            "the minimal built-in universal_safe fallback can be used.",
            "Reinstall FixedGPUDLSS or set FGD_PROFILES_DIR to the directory containing the profile "
            "JSON files."));
    }

    if (games.empty()) {
        findings.push_back(makeFinding(
            "games-none", "games", Severity::Note, "No games discovered",
            "Steam and Lutris libraries did not yield any installed games and no --dir was supplied. "
            "Game-specific checks were skipped.",
            "Pass '--dir /path/to/game' to scan a standalone game folder, or run "
            "'fixedgpudlss games' to verify Steam/Lutris discovery."));
    }

    int withoutUpscalers = 0;
    std::vector<std::string> withoutNames;
    int dlssUnsupportedCount = 0;
    for (const auto& game : games) {
        const bool hasDlss = hasUpscalerKind(game, UpscalerKind::DlssSuperResolution) ||
                             hasUpscalerKind(game, UpscalerKind::DlssRayReconstruction);
        const bool hasDlssFg = hasUpscalerKind(game, UpscalerKind::DlssFrameGeneration);

        if (game.upscalers.empty()) {
            ++withoutUpscalers;
            if (withoutNames.size() < 8) withoutNames.push_back(game.name);
        } else {
            std::vector<std::string> badDlls;
            std::vector<std::string> mismatchDlls;
            for (const auto& dll : game.upscalers) {
                if (str::endsWithCi(dll.filename, ".dll") && !dll.validPe) {
                    badDlls.push_back(dll.filename);
                }
                if (hasDlss || hasDlssFg ||
                    dll.kind == UpscalerKind::Xess || dll.kind == UpscalerKind::XessFrameGeneration) {
                    if (str::lower(game.exeArch) == "x86" && str::lower(dll.arch) == "x64") {
                        mismatchDlls.push_back(dll.filename);
                    }
                }
            }
            if (!badDlls.empty()) {
                findings.push_back(makeFinding(
                    "game-invalid-pe-" + str::slugify(game.appId), "upscaler", Severity::Warning,
                    "Unreadable upscaler DLL in " + game.name,
                    "These files look like upscaler libraries by name but are not valid PE binaries: " +
                        str::join(badDlls, ", ") + ".",
                    "Verify the game files or reinstall the upscaler DLL from an official source; "
                    "an empty or HTML/placeholder DLL will make the upscaler unavailable."));
            }
            if (!mismatchDlls.empty()) {
                findings.push_back(makeFinding(
                    "game-arch-mismatch-" + str::slugify(game.appId), "upscaler", Severity::Warning,
                    "32-bit executable with 64-bit upscaler DLLs in " + game.name,
                    "The detected executable is x86 while these upscaler DLLs are x64: " +
                        str::join(mismatchDlls, ", ") + ".",
                    "Use the 32-bit variant of the upscaler (if the vendor provides one) or keep the "
                    "game's built-in upscaler. A 32-bit process cannot load x64 DLLs."));
            }
        }

        if (hasDlss && !gpu.supportsDlss) {
            ++dlssUnsupportedCount;
            findings.push_back(makeFinding(
                "game-dlss-unsupported-" + str::slugify(game.appId), "upscaler", Severity::Warning,
                game.name + " ships DLSS libraries, but this GPU cannot run DLSS",
                "Detected: " + upscalerSummary(game) + ". Native DLSS requires an NVIDIA RTX GPU "
                "(Turing or newer with Tensor cores).",
                "Enable the game's FSR or XeSS option if present, then apply '" +
                    std::string(gpu.vendor == GpuVendor::Amd ? "amd_fsr_quality"
                                  : gpu.vendor == GpuVendor::Intel ? "intel_xess_quality"
                                                                   : "gtx_fallback") +
                    "' for sharpening guidance."));
        } else if (hasDlssFg && gpu.supportsDlss && !gpu.supportsDlssFrameGen) {
            findings.push_back(makeFinding(
                "game-dlssfg-unsupported-" + str::slugify(game.appId), "upscaler", Severity::Warning,
                game.name + " ships DLSS Frame Generation, but this RTX GPU does not support it",
                "Detected: " + upscalerSummary(game) + ". DLSS Frame Generation requires RTX 40/50 "
                "hardware and a supported driver; DLSS Super Resolution and Ray Reconstruction still "
                "work on RTX 20/30.",
                "Use DLSS Super Resolution/Ray Reconstruction in-game. If the title also offers FSR "
                "Frame Generation, that path can run on this GPU."));
        }
    }
    if (withoutUpscalers > 0) {
        std::string names = str::join(withoutNames, ", ");
        if (withoutUpscalers > static_cast<int>(withoutNames.size())) names += ", ...";
        findings.push_back(makeFinding(
            "games-without-upscalers", "games", Severity::Info,
            std::to_string(withoutUpscalers) + " game(s) have no upscaler libraries in their folders",
            "No DLSS/FSR/XeSS/vkBasalt/DXVK library files were found for: " + names + ". This is normal "
            "for games that rely only on engine upscaling, DX12/Vulkan built-ins, or have no upscaling "
            "at all.",
            "Check each game's graphics menu for FSR/XeSS/DLSS options. Use 'fixedgpudlss recommend "
            "--game <id>' for title-specific advice; FixedGPUDLSS never injects DLSS into unsupported games."));
    }
    if (dlssUnsupportedCount > 0) {
        findings.push_back(makeFinding(
            "dlss-mismatch-summary", "games", Severity::Note,
            std::to_string(dlssUnsupportedCount) + " game(s) ship DLSS for a GPU that cannot run it",
            "Those games will hide or grey out DLSS on this machine. Their FSR/XeSS options are the "
            "working upscaling paths.",
            "Use 'gtx_fallback' for non-RTX NVIDIA GPUs, 'amd_fsr_quality' for AMD, or "
            "'intel_xess_quality' for Intel."));
    }

    std::sort(findings.begin(), findings.end(), [](const Finding& a, const Finding& b) {
        const int ra = severityRank(a.severity);
        const int rb = severityRank(b.severity);
        if (ra != rb) return ra > rb;
        if (a.category != b.category) return a.category < b.category;
        return a.id < b.id;
    });
    (void)info;
    return findings;
}

std::string renderDiagnosticsMarkdown(const GpuInfo& gpu,
                                      const std::vector<Finding>& findings,
                                      const std::vector<GameEntry>& games,
                                      const std::vector<Profile>& profiles) {
    const PlatformInfo& info = platformInfo();
    std::ostringstream out;
    out << "# FixedGPUDLSS Diagnostics Report\n\n";
    out << "Generated by " << kProjectName << " " << kVersion << "\n\n";

    out << "## System\n\n";
    out << "- OS: " << info.osName << " (" << info.osFamily << ")\n";
    if (!info.kernel.empty()) out << "- Kernel: " << info.kernel << "\n";
    if (!info.arch.empty()) out << "- Architecture: " << info.arch << "\n";
    if (!info.hostname.empty()) out << "- Hostname: " << info.hostname << "\n";
    out << "- Config directory: `" << info.configDir.string() << "`\n";
    out << "- Data directory: `" << info.dataDir.string() << "`\n";
    out << "- Steam Deck-like device: " << (isSteamDeckLike() ? "yes" : "no") << "\n";
    const auto displays = detectDisplays();
    int hdrCount = 0;
    for (const auto& d : displays) {
        if (d.hdrMetadataPresent) ++hdrCount;
    }
    out << "- Displays reported: " << displays.size() << " (" << hdrCount << " with HDR metadata)\n\n";

    out << "## Primary GPU\n\n";
    out << "- Name: **" << gpu.name << "**\n";
    out << "- Vendor: " << toString(gpu.vendor) << "\n";
    out << "- Architecture: " << toString(gpu.arch) << "\n";
    if (gpu.vramMb > 0) out << "- VRAM: " << gpu.vramMb << " MB\n";
    if (!gpu.pciIds.empty()) out << "- PCI IDs: " << gpu.pciIds << "\n";
    if (!gpu.driver.empty()) out << "- Driver: " << gpu.driver << "\n";
    if (!gpu.driverVersion.empty()) out << "- Driver version: " << gpu.driverVersion << "\n";
    out << "- Availability: " << describeUpscalerAvailability(gpu) << "\n\n";

    out << "| Capability | Supported |\n|---|---|\n";
    auto yesNo = [](bool value) { return value ? "yes" : "no"; };
    out << "| DLSS Super Resolution | " << yesNo(gpu.supportsDlss) << " |\n";
    out << "| DLSS Frame Generation | " << yesNo(gpu.supportsDlssFrameGen) << " |\n";
    out << "| DLSS Ray Reconstruction | " << yesNo(gpu.supportsDlssRayReconstruction) << " |\n";
    out << "| FSR (game-provided) | " << yesNo(gpu.supportsFsr) << " |\n";
    out << "| XeSS (game-provided) | " << yesNo(gpu.supportsXess) << " |\n";
    out << "| CAS sharpening | " << yesNo(gpu.supportsCas) << " |\n\n";
    if (!gpu.notes.empty()) {
        out << "GPU notes:\n\n";
        for (const auto& note : gpu.notes) out << "- " << note << "\n";
        out << "\n";
    }

    out << "## Findings\n\n";
    if (findings.empty()) {
        out << "No issues were found by the automated checks.\n\n";
    } else {
        int counts[4] = {0, 0, 0, 0};
        for (const auto& f : findings) ++counts[static_cast<int>(f.severity)];
        out << "Summary: " << counts[0] << " info, " << counts[1] << " note, " << counts[2]
            << " warning, " << counts[3] << " critical.\n\n";
        for (const auto& f : findings) {
            out << "### [" << toString(f.severity) << "] " << f.title << "\n\n";
            if (!f.detail.empty()) out << f.detail << "\n\n";
            if (!f.suggestion.empty()) out << "**Suggestion:** " << f.suggestion << "\n\n";
        }
    }

    out << "## Games (" << games.size() << ")\n\n";
    if (games.empty()) {
        out << "No installed games were discovered.\n\n";
    } else {
        out << "| Game | Source | Engine | Exe arch | Upscalers |\n|---|---|---|---|---|\n";
        for (const auto& game : games) {
            out << "| " << markdownCell(game.name) << " | " << markdownCell(game.source) << " | "
                << markdownCell(game.engine.empty() ? "unknown" : game.engine) << " | "
                << markdownCell(game.exeArch.empty() ? "unknown" : game.exeArch) << " | "
                << markdownCell(upscalerSummary(game)) << " |\n";
        }
        out << "\n";
    }

    out << "## Recommended profiles\n\n";
    const auto recs = recommendProfiles(gpu, nullptr);
    if (recs.empty()) {
        out << "No profile recommendations available.\n\n";
    } else {
        for (const auto& rec : recs) {
            out << "- **" << rec.profileId << "**" << (rec.primary ? " (primary)" : "") << " - "
                << rec.reason << "\n";
        }
        out << "\nChoose a profile by id, for example:\n\n";
        out << "```sh\nfixedgpudlss plan <game-id> --profile " << recs.front().profileId << "\n";
        out << "fixedgpudlss apply <game-id> --profile " << recs.front().profileId << "\n```\n\n";
    }

    const auto applied = listApplied();
    out << "## Applied changes\n\n";
    if (applied.empty()) {
        out << "No FixedGPUDLSS changes are currently tracked.\n\n";
    } else {
        out << "| Game | Profile | Target |\n|---|---|---|\n";
        size_t shown = 0;
        for (const auto& entry : applied) {
            if (shown++ >= 25) break;
            out << "| " << markdownCell(entry.gameName.empty() ? entry.gameId : entry.gameName) << " | "
                << markdownCell(entry.profileId) << " | " << markdownCell(entry.target) << " |\n";
        }
        out << "\n" << applied.size() << " tracked change(s). Revert with "
            << "`fixedgpudlss revert --all` or `fixedgpudlss revert --game <game-id>`.\n\n";
    }

    out << "## Next steps\n\n";
    out << "1. Inspect a plan before writing: `fixedgpudlss plan <game-id> --profile <id>`\n";
    out << "2. Apply with automatic backups: `fixedgpudlss apply <game-id> --profile <id>`\n";
    out << "3. Undo everything: `fixedgpudlss revert --all`\n";
    out << "4. Check a screenshot for blur/color problems: "
        << "`fixedgpudlss analyze-image screenshot.png`\n";
    (void)profiles;
    return out.str();
}

} // namespace fgd
