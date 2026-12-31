#pragma once

#include "fixedgpudlss/Types.hpp"

#include <string>
#include <vector>

// Diagnostics — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

std::vector<Finding> runDiagnostics(const GpuInfo& gpu,
                                    const std::vector<GameEntry>& games,
                                    const std::vector<Profile>& profiles);

std::string renderDiagnosticsMarkdown(const GpuInfo& gpu,
                                      const std::vector<Finding>& findings,
                                      const std::vector<GameEntry>& games,
                                      const std::vector<Profile>& profiles);

} // namespace fgd
