#pragma once

#include "fixedgpudlss/Types.hpp"

#include <string>
#include <vector>

// HardwareDetector — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

std::vector<GpuInfo> detectAllGpus();
GpuInfo detectPrimaryGpu();

// Pure classification helper (vendor + device name -> architecture). Exposed so
// tools and tests can verify naming rules without specific hardware installed.
GpuArch classifyGpuArchitecture(GpuVendor vendor, const std::string& name);

} // namespace fgd
