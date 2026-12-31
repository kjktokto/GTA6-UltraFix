#include "fixedgpudlss/HardwareDetector.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <utility>

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/Platform.hpp"
#include "fixedgpudlss/StringUtil.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

// Unit: HardwareDetector. See include/fixedgpudlss/HardwareDetector.hpp for the contract.
namespace fgd {

namespace {

std::string readText(const std::filesystem::path& path) {
    auto text = fsutil::readFile(path);
    return text ? *text : std::string();
}

std::string trimLine(std::string s) {
    return str::trim(s);
}

uint64_t parseUnsigned(const std::string& s) {
    try {
        size_t used = 0;
        const unsigned long long value = std::stoull(str::trim(s), &used, 10);
        return static_cast<uint64_t>(value);
    } catch (...) {
        return 0;
    }
}

uint32_t parseHexOrDecimal(const std::string& s) {
    const std::string t = str::trim(s);
    if (t.empty()) return 0;
    try {
        if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
            return static_cast<uint32_t>(std::stoul(t.substr(2), nullptr, 16));
        }
        return static_cast<uint32_t>(std::stoul(t, nullptr, 16));
    } catch (...) {
        return 0;
    }
}

GpuVendor vendorFromPci(uint32_t vendorId) {
    switch (vendorId) {
        case 0x10de: return GpuVendor::Nvidia;
        case 0x1002: return GpuVendor::Amd;
        case 0x8086: return GpuVendor::Intel;
        case 0x106b: return GpuVendor::Apple;
        default: return GpuVendor::Unknown;
    }
}

GpuVendor vendorFromText(const std::string& text) {
    const std::string lower = str::lower(text);
    if (lower.find("nvidia") != std::string::npos || lower.find("10de") != std::string::npos)
        return GpuVendor::Nvidia;
    if (lower.find("amd") != std::string::npos || lower.find("radeon") != std::string::npos ||
        lower.find("advanced micro devices") != std::string::npos || lower.find("1002") != std::string::npos)
        return GpuVendor::Amd;
    if (lower.find("intel") != std::string::npos || lower.find("8086") != std::string::npos)
        return GpuVendor::Intel;
    if (lower.find("apple") != std::string::npos) return GpuVendor::Apple;
    return GpuVendor::Unknown;
}

GpuArch classifyArch(GpuVendor vendor, const std::string& name) {
    const std::string n = str::lower(name);
    if (vendor == GpuVendor::Nvidia) {
        if (n.find("blackwell") != std::string::npos || n.find("gb20") != std::string::npos ||
            n.find("rtx pro") != std::string::npos)
            return GpuArch::NvidiaBlackwell;
        // Workstation "Ada Generation" names (e.g. RTX 5000 Ada) must be checked
        // before the consumer "RTX 50xx" pattern.
        if (n.find(" ada") != std::string::npos || n.find("ada generation") != std::string::npos ||
            n.find("rtx 40") != std::string::npos || n.find("ad10") != std::string::npos)
            return GpuArch::NvidiaAda;
        if (n.find("quadro rtx") != std::string::npos || n.find("titan rtx") != std::string::npos)
            return GpuArch::NvidiaTuring;
        if (n.find("rtx 50") != std::string::npos) return GpuArch::NvidiaBlackwell;
        if (n.find("rtx 30") != std::string::npos || n.find("rtx a") != std::string::npos ||
            n.find("ga10") != std::string::npos)
            return GpuArch::NvidiaAmpere;
        if (n.find("rtx 20") != std::string::npos || n.find("tu10") != std::string::npos ||
            n.find("gtx 16") != std::string::npos || n.find("turing") != std::string::npos)
            return GpuArch::NvidiaTuring;
        if (n.find("gtx 10") != std::string::npos || n.find("pascal") != std::string::npos ||
            n.find("p40") != std::string::npos || n.find("p100") != std::string::npos ||
            n.find("gtx 1080") != std::string::npos || n.find("gtx 1070") != std::string::npos ||
            n.find("gtx 1060") != std::string::npos || n.find("gtx 1050") != std::string::npos)
            return GpuArch::NvidiaPascal;
        if (n.find("gtx 780") != std::string::npos || n.find("gtx 770") != std::string::npos ||
            n.find("gtx 760") != std::string::npos || n.find("gtx titan") != std::string::npos ||
            n.find("titan black") != std::string::npos || n.find("kepler") != std::string::npos)
            return GpuArch::NvidiaKepler;
        if (n.find("gtx 9") != std::string::npos || n.find("gtx 7") != std::string::npos ||
            n.find("maxwell") != std::string::npos)
            return GpuArch::NvidiaMaxwell;
        if (n.find("gtx 6") != std::string::npos) return GpuArch::NvidiaKepler;
        return GpuArch::Unknown;
    }
    if (vendor == GpuVendor::Amd) {
        if (n.find("rx 9") != std::string::npos || n.find("navi 4") != std::string::npos)
            return GpuArch::AmdRdna4;
        if (n.find("rx 7") != std::string::npos || n.find("navi 3") != std::string::npos ||
            n.find("780m") != std::string::npos || n.find("760m") != std::string::npos)
            return GpuArch::AmdRdna3;
        if (n.find("rx 6") != std::string::npos || n.find("navi 2") != std::string::npos ||
            n.find("680m") != std::string::npos || n.find("660m") != std::string::npos)
            return GpuArch::AmdRdna2;
        if (n.find("rx 5700") != std::string::npos || n.find("rx 5600") != std::string::npos ||
            n.find("rx 5500") != std::string::npos || n.find("navi 1") != std::string::npos)
            return GpuArch::AmdRdna1;
        if (n.find("vega") != std::string::npos || n.find("polaris") != std::string::npos ||
            n.find("gcn") != std::string::npos || n.find("rx 5") != std::string::npos ||
            n.find("rx 4") != std::string::npos)
            return GpuArch::AmdGcn;
        return GpuArch::Unknown;
    }
    if (vendor == GpuVendor::Intel) {
        if (n.find("arc") != std::string::npos || n.find("battlemage") != std::string::npos ||
            n.find("alchemist") != std::string::npos)
            return GpuArch::IntelArc;
        if (n.find("graphics") != std::string::npos || n.find("iris") != std::string::npos ||
            n.find("uhd") != std::string::npos)
            return GpuArch::IntelGen;
        return GpuArch::Unknown;
    }
    if (vendor == GpuVendor::Apple) return GpuArch::AppleSilicon;
    return GpuArch::Unknown;
}

bool isNvidiaRtxName(const std::string& name) {
    const std::string n = str::lower(name);
    return n.find("rtx") != std::string::npos || n.find("titan rtx") != std::string::npos;
}

void fillCapabilities(GpuInfo& gpu) {
    gpu.supportsDlss = false;
    gpu.supportsDlssFrameGen = false;
    gpu.supportsDlssRayReconstruction = false;
    gpu.supportsFsr = gpu.vendor != GpuVendor::Unknown;
    gpu.supportsXess = gpu.vendor != GpuVendor::Unknown;
    gpu.supportsCas = gpu.vendor != GpuVendor::Unknown;

    if (gpu.vendor == GpuVendor::Nvidia) {
        const bool rtx = isNvidiaRtxName(gpu.name);
        const bool turingOrNewer =
            gpu.arch == GpuArch::NvidiaTuring || gpu.arch == GpuArch::NvidiaAmpere ||
            gpu.arch == GpuArch::NvidiaAda || gpu.arch == GpuArch::NvidiaBlackwell;
        const bool gtx16 = str::lower(gpu.name).find("gtx 16") != std::string::npos;
        gpu.supportsDlss = rtx && turingOrNewer && !gtx16;
        gpu.supportsDlssFrameGen =
            rtx && (gpu.arch == GpuArch::NvidiaAda || gpu.arch == GpuArch::NvidiaBlackwell);
        gpu.supportsDlssRayReconstruction = gpu.supportsDlss;

        if (gpu.arch == GpuArch::NvidiaPascal || gpu.arch == GpuArch::NvidiaMaxwell ||
            gpu.arch == GpuArch::NvidiaKepler) {
            gpu.notes.push_back("No RT/tensor cores: native DLSS is unavailable; use FSR/XeSS or CAS sharpening.");
        } else if (gpu.arch == GpuArch::NvidiaTuring && gpu.supportsDlss) {
            gpu.notes.push_back("Turing RTX: DLSS Super Resolution and Ray Reconstruction are supported; Frame Generation needs RTX 40/50.");
        } else if (gpu.arch == GpuArch::NvidiaTuring) {
            gpu.notes.push_back("Turing GTX 16 (no RT/Tensor cores): native DLSS is unavailable; use FSR/XeSS or CAS sharpening.");
        } else if (gpu.arch == GpuArch::NvidiaAmpere) {
            gpu.notes.push_back("Ampere RTX: DLSS Super Resolution/Ray Reconstruction supported; Frame Generation needs RTX 40/50.");
        } else if (gpu.arch == GpuArch::NvidiaAda) {
            gpu.notes.push_back("Ada RTX: DLSS Super Resolution, Ray Reconstruction and Frame Generation supported.");
        } else if (gpu.arch == GpuArch::NvidiaBlackwell) {
            gpu.notes.push_back("Blackwell RTX 50: latest DLSS 4 / Frame Generation features are supported with a current driver.");
        }
    } else if (gpu.vendor == GpuVendor::Amd) {
        gpu.notes.push_back("AMD: use FSR/FSR Frame Generation, XeSS DP4a where offered, or CAS sharpening; DLSS is NVIDIA RTX-only.");
    } else if (gpu.vendor == GpuVendor::Intel) {
        gpu.notes.push_back("Intel: use XeSS/FSR and CAS sharpening; native DLSS is NVIDIA RTX-only.");
    } else if (gpu.vendor == GpuVendor::Unknown) {
        gpu.notes.push_back("GPU vendor not detected; use universal_safe and verify your driver/display setup.");
    }
    if (gpu.vramMb > 0 && gpu.vramMb < 4096) {
        gpu.notes.push_back("Less than 4 GB VRAM detected: avoid Frame Generation and high-resolution texture packs.");
    }
}

std::string nvidiaDriverVersion() {
#ifdef _WIN32
    return {};
#else
    const std::string text = readText("/proc/driver/nvidia/version");
    const size_t pos = text.find("Kernel Module");
    if (pos == std::string::npos) return text.empty() ? std::string() : str::trim(str::split(text, '\n').front());
    std::istringstream in(text.substr(pos));
    std::string word;
    std::string version;
    while (in >> word) {
        if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0])) && word.find('.') != std::string::npos) {
            version = word;
            break;
        }
    }
    return version;
#endif
}

#ifndef _WIN32
std::string lspciNameForBus(const std::string& bus) {
    FILE* pipe = popen("lspci -nn 2>/dev/null", "r");
    if (!pipe) return {};
    char lineBuf[1024];
    std::string result;
    while (fgets(lineBuf, sizeof(lineBuf), pipe)) {
        std::string line = str::trim(lineBuf);
        if (line.find("VGA compatible controller") == std::string::npos &&
            line.find("3D controller") == std::string::npos &&
            line.find("Display controller") == std::string::npos) {
            continue;
        }
        const std::string busToken = line.substr(0, line.find(' '));
        std::string normalizedBus = busToken;
        if (!bus.empty() && normalizedBus != bus && normalizedBus.find(':') != std::string::npos) {
            // sysfs uses 0000:01:00.0 while lspci may show 01:00.0
            const size_t firstColon = normalizedBus.find(':');
            if (bus.size() > firstColon && bus.substr(bus.size() - normalizedBus.size()) == normalizedBus) {
                // keep match
            }
        }
        if (!bus.empty() && bus.find(busToken) == std::string::npos && busToken.find(bus) == std::string::npos) {
            continue;
        }
        const size_t cls = line.find("]: ");
        if (cls == std::string::npos) continue;
        std::string name = line.substr(cls + 3);
        const size_t bracket = name.rfind(" [");
        if (bracket != std::string::npos) name = name.substr(0, bracket);
        result = str::trim(name);
        if (!result.empty()) break;
    }
    pclose(pipe);
    return result;
}

std::vector<GpuInfo> detectGpusFromLspci() {
    std::vector<GpuInfo> out;
    FILE* pipe = popen("lspci -nn 2>/dev/null", "r");
    if (!pipe) return out;
    char lineBuf[1024];
    while (fgets(lineBuf, sizeof(lineBuf), pipe)) {
        std::string line = str::trim(lineBuf);
        if (line.find("VGA compatible controller") == std::string::npos &&
            line.find("3D controller") == std::string::npos &&
            line.find("Display controller") == std::string::npos) {
            continue;
        }
        GpuInfo gpu;
        const std::string busToken = line.substr(0, line.find(' '));
        gpu.pciBus = busToken.find(':') != std::string::npos && std::count(busToken.begin(), busToken.end(), ':') == 1
                         ? "0000:" + busToken
                         : busToken;
        const size_t cls = line.find("]: ");
        if (cls != std::string::npos) {
            std::string name = line.substr(cls + 3);
            const size_t bracket = name.rfind(" [");
            if (bracket != std::string::npos) {
                const std::string ids = name.substr(bracket + 2);
                const size_t endBracket = ids.find(']');
                if (endBracket != std::string::npos) {
                    const std::string idText = ids.substr(0, endBracket);
                    const size_t colon = idText.find(':');
                    if (colon != std::string::npos) {
                        gpu.pciIds = idText;
                        gpu.vendor = vendorFromPci(parseHexOrDecimal(idText.substr(0, colon)));
                    }
                }
                name = name.substr(0, bracket);
            }
            gpu.name = str::trim(name);
            if (gpu.vendor == GpuVendor::Unknown) gpu.vendor = vendorFromText(gpu.name);
        }
        gpu.arch = classifyArch(gpu.vendor, gpu.name);
        fillCapabilities(gpu);
        out.push_back(std::move(gpu));
    }
    pclose(pipe);
    return out;
}
#endif

#ifdef _WIN32
std::string regString(HKEY key, const wchar_t* name) {
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) return {};
    if ((type != REG_SZ && type != REG_EXPAND_SZ) || size < 2) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(value.data()), &size) != ERROR_SUCCESS)
        return {};
    while (!value.empty() && value.back() == L'\0') value.pop_back();
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) return {};
    std::string out(static_cast<size_t>(bytes - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, out.data(), bytes, nullptr, nullptr);
    return out;
}

uint64_t regU64(HKEY key, const wchar_t* name) {
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) return 0;
    if (type == REG_QWORD && size == sizeof(uint64_t)) {
        uint64_t value = 0;
        if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size) == ERROR_SUCCESS)
            return value;
    }
    if (type == REG_BINARY && size >= 4) {
        std::vector<uint8_t> bytes(size);
        if (RegQueryValueExW(key, name, nullptr, &type, bytes.data(), &size) == ERROR_SUCCESS) {
            if (size >= 8) {
                uint64_t value = 0;
                std::memcpy(&value, bytes.data(), sizeof(value));
                return value;
            }
            uint32_t value = 0;
            std::memcpy(&value, bytes.data(), sizeof(value));
            return value;
        }
    }
    if (type == REG_DWORD && size == sizeof(uint32_t)) {
        uint32_t value = 0;
        if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size) == ERROR_SUCCESS)
            return value;
    }
    return 0;
}

std::vector<GpuInfo> detectGpusWindows() {
    std::vector<GpuInfo> out;
    const wchar_t* classKey =
        L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    HKEY hClass = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, classKey, 0, KEY_READ, &hClass) != ERROR_SUCCESS) return out;
    for (DWORD index = 0;; ++index) {
        wchar_t subName[256] = {};
        DWORD len = 256;
        const LONG rc = RegEnumKeyExW(hClass, index, subName, &len, nullptr, nullptr, nullptr, nullptr);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) continue;
        if (subName[0] < L'0' || subName[0] > L'9') continue;
        HKEY hDev = nullptr;
        if (RegOpenKeyExW(hClass, subName, 0, KEY_READ, &hDev) != ERROR_SUCCESS) continue;
        const std::string desc = regString(hDev, L"DriverDesc");
        if (!desc.empty()) {
            GpuInfo gpu;
            gpu.name = desc;
            gpu.driver = regString(hDev, L"ProviderName");
            gpu.driverVersion = regString(hDev, L"DriverVersion");
            const std::string match = regString(hDev, L"MatchingDeviceId");
            const std::string upperMatch = str::upper(match);
            const size_t ven = upperMatch.find("VEN_");
            if (ven != std::string::npos && ven + 8 <= upperMatch.size()) {
                gpu.pciIds = upperMatch.substr(ven + 4, 4);
                gpu.vendor = vendorFromPci(parseHexOrDecimal(gpu.pciIds));
            }
            if (gpu.vendor == GpuVendor::Unknown) gpu.vendor = vendorFromText(desc + " " + gpu.driver);
            uint64_t bytes = regU64(hDev, L"HardwareInformation.qwMemorySize");
            if (bytes == 0) bytes = regU64(hDev, L"HardwareInformation.MemorySize");
            if (bytes > 0) gpu.vramMb = bytes / (1024ull * 1024ull);
            gpu.arch = classifyArch(gpu.vendor, gpu.name);
            fillCapabilities(gpu);
            out.push_back(std::move(gpu));
        }
        RegCloseKey(hDev);
    }
    RegCloseKey(hClass);
    return out;
}
#endif

} // namespace

std::vector<GpuInfo> detectAllGpus() {
    std::vector<GpuInfo> gpus;
#ifdef _WIN32
    gpus = detectGpusWindows();
#else
    std::error_code ec;
    const std::filesystem::path drm("/sys/class/drm");
    if (std::filesystem::is_directory(drm, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(drm, ec)) {
            if (ec) break;
            const std::string name = entry.path().filename().string();
            if (name.size() < 5 || name.compare(0, 4, "card") != 0) continue;
            if (!std::all_of(name.begin() + 4, name.end(), [](unsigned char c) { return std::isdigit(c); })) continue;
            const std::filesystem::path dev = entry.path() / "device";
            std::error_code devEc;
            if (!std::filesystem::is_directory(dev, devEc)) continue;

            GpuInfo gpu;
            const std::string vendorText = trimLine(readText(dev / "vendor"));
            const std::string deviceText = trimLine(readText(dev / "device"));
            const uint32_t vendorId = parseHexOrDecimal(vendorText);
            const uint32_t deviceId = parseHexOrDecimal(deviceText);
            gpu.vendor = vendorFromPci(vendorId);
            char ids[32];
            std::snprintf(ids, sizeof(ids), "%04x:%04x", vendorId & 0xffffu, deviceId & 0xffffu);
            gpu.pciIds = ids;

            std::error_code canonEc;
            const auto canon = std::filesystem::canonical(dev, canonEc);
            if (!canonEc) gpu.pciBus = canon.filename().string();
            std::error_code linkEc;
            const auto driverLink = std::filesystem::read_symlink(dev / "driver", linkEc);
            if (!linkEc) gpu.driver = driverLink.filename().string();
            if (gpu.driver.empty()) {
                const std::string uevent = readText(dev / "uevent");
                for (const auto& line : str::split(uevent, '\n')) {
                    if (str::startsWith(line, "DRIVER=")) gpu.driver = line.substr(7);
                }
            }
            gpu.vramMb = parseUnsigned(trimLine(readText(dev / "mem_info_vram_total"))) / (1024ull * 1024ull);
            if (gpu.vendor == GpuVendor::Nvidia) {
                gpu.driverVersion = nvidiaDriverVersion();
                if (!gpu.pciBus.empty()) {
                    const std::string info = readText("/proc/driver/nvidia/gpus/" + gpu.pciBus + "/information");
                    for (const auto& line : str::split(info, '\n')) {
                        if (str::startsWith(line, "Model:")) gpu.name = str::trim(line.substr(6));
                    }
                }
                if (gpu.name.empty() || gpu.name == "Unknown GPU") {
                    const std::string lspciName = lspciNameForBus(gpu.pciBus);
                    if (!lspciName.empty()) gpu.name = lspciName;
                }
            }
            if (gpu.name.empty() || gpu.name == "Unknown GPU") {
                const std::string lspciName = lspciNameForBus(gpu.pciBus);
                if (!lspciName.empty()) gpu.name = lspciName;
            }
            if (gpu.name.empty() || gpu.name == "Unknown GPU") {
                if (gpu.vendor == GpuVendor::Nvidia) gpu.name = "NVIDIA GPU (" + gpu.pciIds + ")";
                else if (gpu.vendor == GpuVendor::Amd) gpu.name = "AMD GPU (" + gpu.pciIds + ")";
                else if (gpu.vendor == GpuVendor::Intel) gpu.name = "Intel GPU (" + gpu.pciIds + ")";
                else gpu.name = "Unknown GPU (" + gpu.pciIds + ")";
            }
            gpu.arch = classifyArch(gpu.vendor, gpu.name);
            fillCapabilities(gpu);
            if (gpu.vendor != GpuVendor::Unknown) gpus.push_back(std::move(gpu));
        }
    }
    if (gpus.empty()) gpus = detectGpusFromLspci();
#endif
    std::sort(gpus.begin(), gpus.end(), [](const GpuInfo& a, const GpuInfo& b) {
        const auto pr = [](GpuVendor v) {
            if (v == GpuVendor::Nvidia) return 0;
            if (v == GpuVendor::Amd) return 1;
            if (v == GpuVendor::Intel) return 2;
            if (v == GpuVendor::Apple) return 3;
            return 4;
        };
        if (pr(a.vendor) != pr(b.vendor)) return pr(a.vendor) < pr(b.vendor);
        return a.vramMb > b.vramMb;
    });
    if (gpus.empty()) {
        GpuInfo unknown;
        unknown.notes.push_back("No GPU found in /sys/class/drm, lspci, or the Windows display registry.");
        gpus.push_back(unknown);
    }
    return gpus;
}

GpuInfo detectPrimaryGpu() {
    const auto all = detectAllGpus();
    for (const auto& gpu : all) {
        if (gpu.vendor != GpuVendor::Unknown) return gpu;
    }
    return all.empty() ? GpuInfo{} : all.front();
}

GpuArch classifyGpuArchitecture(GpuVendor vendor, const std::string& name) {
    return classifyArch(vendor, name);
}

} // namespace fgd
