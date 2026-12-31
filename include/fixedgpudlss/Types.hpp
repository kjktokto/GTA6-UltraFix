#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Types — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

enum class GpuVendor {
    Nvidia,
    Amd,
    Intel,
    Apple,
    Unknown,
};

enum class GpuArch {
    Unknown,
    NvidiaKepler,
    NvidiaMaxwell,
    NvidiaPascal,
    NvidiaTuring,
    NvidiaAmpere,
    NvidiaAda,
    NvidiaBlackwell,
    AmdGcn,
    AmdRdna1,
    AmdRdna2,
    AmdRdna3,
    AmdRdna4,
    IntelGen,
    IntelArc,
    AppleSilicon,
};

enum class UpscalerKind {
    DlssSuperResolution,
    DlssFrameGeneration,
    DlssRayReconstruction,
    Fsr,
    FsrFrameGeneration,
    Xess,
    XessFrameGeneration,
    Cas,
    Dxvk,
    VkBasalt,
    Other,
};

enum class Severity {
    Info,
    Note,
    Warning,
    Critical,
};

struct GpuInfo {
    GpuVendor vendor = GpuVendor::Unknown;
    GpuArch arch = GpuArch::Unknown;
    std::string name = "Unknown GPU";
    std::string driver;
    std::string driverVersion;
    std::string pciBus;
    std::string pciIds;
    uint64_t vramMb = 0;

    bool supportsDlss = false;
    bool supportsDlssFrameGen = false;
    bool supportsDlssRayReconstruction = false;
    bool supportsFsr = true;
    bool supportsXess = false;
    bool supportsCas = true;

    std::vector<std::string> notes;
};

struct UpscalerDll {
    std::filesystem::path path;
    std::string filename;
    UpscalerKind kind = UpscalerKind::Other;
    std::string arch;
    std::string version;
    std::string productName;
    std::string fileDescription;
    std::string companyName;
    std::string sha256;
    uint64_t sizeBytes = 0;
    bool validPe = false;
};

struct GameEntry {
    std::string appId;
    std::string name;
    std::string source;
    std::string installDir;
    std::string prefixDir;
    std::string exePath;
    std::string exeArch;
    std::string engine;
    bool proton = false;
    std::vector<std::string> apis;
    std::vector<UpscalerDll> upscalers;
};

struct Finding {
    std::string id;
    std::string category;
    Severity severity = Severity::Info;
    std::string title;
    std::string detail;
    std::string suggestion;
};

struct FixAction {
    std::string type; // write_file | copy_file | note
    std::string target;
    std::string content;
    std::string mode; // replace | managed_block
    std::string description;
    std::string source;                 // source template for copy_file actions
    std::vector<std::string> platforms; // empty = every platform; otherwise linux/windows/macos
};

struct FixPlan {
    std::string gameId;
    std::string gameName;
    std::string profileId;
    std::vector<FixAction> actions;
    std::vector<std::string> notes;
    std::vector<std::string> warnings;
};

inline const char* toString(GpuVendor v) {
    switch (v) {
        case GpuVendor::Nvidia: return "NVIDIA";
        case GpuVendor::Amd: return "AMD";
        case GpuVendor::Intel: return "Intel";
        case GpuVendor::Apple: return "Apple";
        case GpuVendor::Unknown: return "Unknown";
    }
    return "Unknown";
}

inline const char* toString(GpuArch a) {
    switch (a) {
        case GpuArch::NvidiaKepler: return "NVIDIA Kepler";
        case GpuArch::NvidiaMaxwell: return "NVIDIA Maxwell";
        case GpuArch::NvidiaPascal: return "NVIDIA Pascal";
        case GpuArch::NvidiaTuring: return "NVIDIA Turing";
        case GpuArch::NvidiaAmpere: return "NVIDIA Ampere";
        case GpuArch::NvidiaAda: return "NVIDIA Ada Lovelace";
        case GpuArch::NvidiaBlackwell: return "NVIDIA Blackwell";
        case GpuArch::AmdGcn: return "AMD GCN";
        case GpuArch::AmdRdna1: return "AMD RDNA 1";
        case GpuArch::AmdRdna2: return "AMD RDNA 2";
        case GpuArch::AmdRdna3: return "AMD RDNA 3";
        case GpuArch::AmdRdna4: return "AMD RDNA 4";
        case GpuArch::IntelGen: return "Intel Gen";
        case GpuArch::IntelArc: return "Intel Arc";
        case GpuArch::AppleSilicon: return "Apple Silicon";
        case GpuArch::Unknown: return "Unknown architecture";
    }
    return "Unknown architecture";
}

inline const char* toString(UpscalerKind k) {
    switch (k) {
        case UpscalerKind::DlssSuperResolution: return "DLSS Super Resolution";
        case UpscalerKind::DlssFrameGeneration: return "DLSS Frame Generation";
        case UpscalerKind::DlssRayReconstruction: return "DLSS Ray Reconstruction";
        case UpscalerKind::Fsr: return "FSR";
        case UpscalerKind::FsrFrameGeneration: return "FSR Frame Generation";
        case UpscalerKind::Xess: return "Intel XeSS";
        case UpscalerKind::XessFrameGeneration: return "Intel XeSS Frame Generation";
        case UpscalerKind::Cas: return "AMD CAS";
        case UpscalerKind::Dxvk: return "DXVK";
        case UpscalerKind::VkBasalt: return "vkBasalt";
        case UpscalerKind::Other: return "Other";
    }
    return "Other";
}

inline const char* toString(Severity s) {
    switch (s) {
        case Severity::Info: return "INFO";
        case Severity::Note: return "NOTE";
        case Severity::Warning: return "WARNING";
        case Severity::Critical: return "CRITICAL";
    }
    return "INFO";
}

} // namespace fgd
