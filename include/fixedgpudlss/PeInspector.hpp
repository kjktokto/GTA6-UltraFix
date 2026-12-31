#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

// PeInspector — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct PeInfo {
    bool valid = false;
    uint16_t machine = 0;
    std::string arch;
    std::string version;
    std::string productName;
    std::string fileDescription;
    std::string companyName;
    uint64_t fileSize = 0;
};

std::string archFromMachine(uint16_t machine);
PeInfo inspectPe(const std::filesystem::path& path);

} // namespace fgd
