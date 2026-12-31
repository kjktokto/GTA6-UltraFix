#pragma once

#include "fixedgpudlss/Types.hpp"

#include <filesystem>
#include <vector>

// UpscalerInventory — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

UpscalerKind classifyUpscalerFile(const std::filesystem::path& path);
bool isUpscalerLibraryName(const std::string& lowerFilename);
std::vector<UpscalerDll> scanUpscalerDirectory(const std::filesystem::path& root,
                                               int maxDepth = 8);

} // namespace fgd
