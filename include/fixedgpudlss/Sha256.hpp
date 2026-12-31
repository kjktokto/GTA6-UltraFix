#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Sha256 — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

class Sha256 {
public:
    Sha256();

    void update(const void* data, size_t len);
    void update(std::string_view data);
    std::array<uint8_t, 32> digest();
    std::string hexDigest();

    static std::string hashHex(std::string_view data);

private:
    void transform(const uint8_t block[64]);

    uint32_t state_[8];
    uint64_t bitlen_ = 0;
    uint8_t buffer_[64];
    size_t bufferLen_ = 0;
};

} // namespace fgd
