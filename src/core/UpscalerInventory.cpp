#include "fixedgpudlss/UpscalerInventory.hpp"

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <utility>

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/PeInspector.hpp"
#include "fixedgpudlss/StringUtil.hpp"

// Unit: UpscalerInventory. See include/fixedgpudlss/UpscalerInventory.hpp for the contract.
namespace fgd {

namespace fs = std::filesystem;

bool isUpscalerLibraryName(const std::string& lowerFilename) {
    static const char* const needles[] = {
        "nvngx_dlss", "nvngx.dll", "_nvngx.dll", "libxess", "xess_fg",
        "amd_fidelityfx", "ffx_", "fidelityfx", "fsr2", "fsr3", "fsr4",
        "amd_fsr", "libvkbasalt", "vkbasalt", "libdxvk", "dxvk.dll",
    };
    for (const char* needle : needles) {
        if (lowerFilename.find(needle) != std::string::npos) return true;
    }
    return false;
}

UpscalerKind classifyUpscalerFile(const fs::path& path) {
    const std::string name = str::lower(path.filename().string());
    if (name.find("nvngx_dlssg") != std::string::npos) return UpscalerKind::DlssFrameGeneration;
    if (name.find("nvngx_dlssd") != std::string::npos) return UpscalerKind::DlssRayReconstruction;
    if (name.find("nvngx_dlss") != std::string::npos) return UpscalerKind::DlssSuperResolution;
    if (name.find("xess_fg") != std::string::npos || name.find("libxess_fg") != std::string::npos)
        return UpscalerKind::XessFrameGeneration;
    if (name.find("libxess") != std::string::npos) return UpscalerKind::Xess;
    if (name.find("framegeneration") != std::string::npos || name.find("fsr_fg") != std::string::npos ||
        name.find("ffx_framegeneration") != std::string::npos) {
        return name.find("ffx") != std::string::npos || name.find("amd") != std::string::npos
                   ? UpscalerKind::FsrFrameGeneration
                   : UpscalerKind::Other;
    }
    if (name.find("fidelityfx") != std::string::npos || name.find("ffx_") != std::string::npos ||
        name.find("fsr") != std::string::npos || name.find("amd_fsr") != std::string::npos) {
        return UpscalerKind::Fsr;
    }
    if (name.find("libvkbasalt") != std::string::npos || name.find("vkbasalt") != std::string::npos)
        return UpscalerKind::VkBasalt;
    if (name.find("libdxvk") != std::string::npos || name.find("dxvk") != std::string::npos)
        return UpscalerKind::Dxvk;
    if (name.find("cas") != std::string::npos) return UpscalerKind::Cas;
    return UpscalerKind::Other;
}

std::vector<UpscalerDll> scanUpscalerDirectory(const fs::path& root, int maxDepth) {
    std::vector<UpscalerDll> out;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return out;

    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it.depth() > maxDepth) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_symlink(ec) || !it->is_regular_file(ec)) continue;
        const std::string filename = it->path().filename().string();
        const std::string lower = str::lower(filename);
        const bool looksLibrary = str::endsWith(lower, ".dll") || lower.find(".so") != std::string::npos;
        if (!looksLibrary || !isUpscalerLibraryName(lower)) continue;

        UpscalerDll dll;
        dll.path = it->path();
        dll.filename = filename;
        dll.kind = classifyUpscalerFile(it->path());
        std::error_code sizeEc;
        dll.sizeBytes = static_cast<uint64_t>(fs::file_size(it->path(), sizeEc));
        if (!sizeEc) dll.sha256 = fsutil::sha256File(it->path());
        if (str::endsWith(lower, ".dll")) {
            const PeInfo pe = inspectPe(it->path());
            dll.validPe = pe.valid;
            dll.arch = pe.arch;
            dll.version = pe.version;
            dll.productName = pe.productName;
            dll.fileDescription = pe.fileDescription;
            dll.companyName = pe.companyName;
        } else {
            dll.arch = "native";
        }
        out.push_back(std::move(dll));
    }

    std::sort(out.begin(), out.end(), [](const UpscalerDll& a, const UpscalerDll& b) {
        if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        if (a.filename != b.filename) return a.filename < b.filename;
        return a.path < b.path;
    });
    return out;
}

} // namespace fgd
