#include "fixedgpudlss/PeInspector.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/StringUtil.hpp"

// Unit: PeInspector. See include/fixedgpudlss/PeInspector.hpp for the contract.
namespace fgd {

namespace {

uint16_t u16(const std::vector<uint8_t>& d, size_t off) {
    if (off + 2 > d.size()) return 0;
    return static_cast<uint16_t>(d[off] | (static_cast<uint16_t>(d[off + 1]) << 8));
}

uint32_t u32(const std::vector<uint8_t>& d, size_t off) {
    if (off + 4 > d.size()) return 0;
    return static_cast<uint32_t>(d[off]) |
           (static_cast<uint32_t>(d[off + 1]) << 8) |
           (static_cast<uint32_t>(d[off + 2]) << 16) |
           (static_cast<uint32_t>(d[off + 3]) << 24);
}

size_t align4(size_t value) { return (value + 3u) & ~size_t(3u); }

bool readWideString(const std::vector<uint8_t>& d, size_t off, size_t limit,
                    std::string& out, size_t& consumed) {
    out.clear();
    consumed = 0;
    if (off > limit || limit > d.size()) return false;
    const size_t start = off;
    while (off + 2 <= limit) {
        const uint16_t w = static_cast<uint16_t>(d[off] | (static_cast<uint16_t>(d[off + 1]) << 8));
        off += 2;
        if (w == 0) {
            out = str::utf16LeToUtf8(d.data() + start, off - start - 2);
            consumed = off - start;
            return true;
        }
    }
    return false;
}

size_t rvaToOffset(const std::vector<uint8_t>& d, size_t nt, uint32_t rva) {
    const uint16_t nsec = u16(d, nt + 6);
    const uint16_t optSize = u16(d, nt + 20);
    const size_t secTable = nt + 24 + optSize;
    for (uint16_t i = 0; i < nsec; ++i) {
        const size_t sec = secTable + static_cast<size_t>(i) * 40;
        if (sec + 40 > d.size()) break;
        const uint32_t vsize = u32(d, sec + 8);
        const uint32_t va = u32(d, sec + 12);
        const uint32_t rawSize = u32(d, sec + 16);
        const uint32_t rawPtr = u32(d, sec + 20);
        const uint32_t span = std::max(vsize, rawSize);
        if (rva >= va && rva < va + span) {
            return static_cast<size_t>(rawPtr) + (rva - va);
        }
    }
    return static_cast<size_t>(-1);
}

void parseFixedFileInfo(const std::vector<uint8_t>& d, size_t off, size_t limit, PeInfo& info) {
    if (off + 28 > limit) return;
    if (u32(d, off) != 0xFEEF04BDu) return;
    const uint32_t ms = u32(d, off + 8);
    const uint32_t ls = u32(d, off + 12);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
                  (ms >> 16) & 0xffffu, ms & 0xffffu,
                  (ls >> 16) & 0xffffu, ls & 0xffffu);
    info.version = buf;
}

void parseStringFileInfo(const std::vector<uint8_t>& d, size_t off, size_t end, PeInfo& info) {
    size_t pos = off;
    while (pos + 6 <= end) {
        const uint16_t len = u16(d, pos);
        const uint16_t valueLen = u16(d, pos + 2);
        (void)valueLen;
        if (len < 6 || pos + len > end) break;

        std::string key;
        size_t keyConsumed = 0;
        if (!readWideString(d, pos + 6, pos + len, key, keyConsumed)) break;
        size_t child = align4(pos + 6 + keyConsumed);

        if (key == "StringFileInfo") {
            size_t tablePos = child;
            while (tablePos + 6 <= pos + len) {
                const uint16_t tableLen = u16(d, tablePos);
                if (tableLen < 6 || tablePos + tableLen > pos + len) break;
                std::string tableKey;
                size_t tableKeyConsumed = 0;
                if (!readWideString(d, tablePos + 6, tablePos + tableLen, tableKey, tableKeyConsumed)) break;
                size_t stringPos = align4(tablePos + 6 + tableKeyConsumed);
                while (stringPos + 6 <= tablePos + tableLen) {
                    const uint16_t stringLen = u16(d, stringPos);
                    const uint16_t stringValueLen = u16(d, stringPos + 2);
                    const uint16_t stringType = u16(d, stringPos + 4);
                    (void)stringType;
                    if (stringLen < 6 || stringPos + stringLen > tablePos + tableLen) break;
                    std::string field;
                    size_t fieldConsumed = 0;
                    if (!readWideString(d, stringPos + 6, stringPos + stringLen, field, fieldConsumed)) break;
                    const size_t valueOff = align4(stringPos + 6 + fieldConsumed);
                    std::string value;
                    if (stringValueLen == 0) {
                        value.clear();
                    } else {
                        size_t valueConsumed = 0;
                        readWideString(d, valueOff, stringPos + stringLen, value, valueConsumed);
                    }
                    if (field == "FileVersion" && !value.empty()) info.version = value;
                    else if (field == "ProductName") info.productName = value;
                    else if (field == "FileDescription") info.fileDescription = value;
                    else if (field == "CompanyName") info.companyName = value;
                    stringPos += align4(stringLen);
                }
                tablePos += align4(tableLen);
            }
        }
        pos += align4(len);
    }
}

void readVersionResource(const std::vector<uint8_t>& d, size_t nt, PeInfo& info) {
    const uint16_t magic = u16(d, nt + 24);
    const size_t opt = nt + 24;
    size_t dataDir = 0;
    if (magic == 0x10b) dataDir = opt + 96;
    else if (magic == 0x20b) dataDir = opt + 112;
    else return;
    const uint32_t resRva = u32(d, dataDir + 2 * 8);
    const uint32_t resSize = u32(d, dataDir + 2 * 8 + 4);
    if (resRva == 0 || resSize == 0) return;
    const size_t resBase = rvaToOffset(d, nt, resRva);
    if (resBase == static_cast<size_t>(-1)) return;

    size_t dir = resBase;
    size_t dataEntry = static_cast<size_t>(-1);
    for (int level = 0; level < 3; ++level) {
        if (dir + 16 > d.size()) return;
        const uint16_t named = u16(d, dir + 12);
        const uint16_t ids = u16(d, dir + 14);
        const size_t count = static_cast<size_t>(named) + ids;
        if (count == 0) return;
        const size_t entries = dir + 16;
        if (entries + count * 8 > d.size()) return;

        size_t chosen = entries;
        if (level == 0) {
            bool foundVersion = false;
            for (size_t i = 0; i < count; ++i) {
                const size_t e = entries + i * 8;
                const uint32_t nameOrId = u32(d, e);
                const bool isNamed = (nameOrId & 0x80000000u) != 0;
                const uint32_t id = nameOrId & 0x7fffffffu;
                if (!isNamed && id == 16) {
                    chosen = e;
                    foundVersion = true;
                    break;
                }
            }
            if (!foundVersion) return;
        }
        const uint32_t offsetField = u32(d, chosen + 4);
        const bool isDir = (offsetField & 0x80000000u) != 0;
        const uint32_t rel = offsetField & 0x7fffffffu;
        if (level < 2) {
            if (!isDir) return;
            dir = resBase + rel;
        } else {
            if (isDir) return;
            dataEntry = resBase + rel;
        }
    }
    if (dataEntry == static_cast<size_t>(-1) || dataEntry + 16 > d.size()) return;
    const uint32_t dataRva = u32(d, dataEntry);
    const uint32_t dataSize = u32(d, dataEntry + 4);
    const size_t dataOff = rvaToOffset(d, nt, dataRva);
    if (dataOff == static_cast<size_t>(-1) || dataOff + dataSize > d.size()) return;

    const size_t end = dataOff + dataSize;
    if (dataOff + 6 > end) return;
    const uint16_t wLength = u16(d, dataOff);
    const uint16_t wValueLength = u16(d, dataOff + 2);
    const size_t blockEnd = std::min(end, dataOff + (wLength ? wLength : dataSize));
    std::string key;
    size_t keyConsumed = 0;
    if (!readWideString(d, dataOff + 6, blockEnd, key, keyConsumed)) return;
    if (key != "VS_VERSION_INFO") return;
    size_t pos = align4(dataOff + 6 + keyConsumed);
    if (wValueLength > 0) {
        parseFixedFileInfo(d, pos, blockEnd, info);
        pos += align4(wValueLength);
    }
    while (pos + 6 <= blockEnd) {
        const uint16_t len = u16(d, pos);
        if (len < 6 || pos + len > blockEnd) break;
        std::string blockName;
        size_t nameConsumed = 0;
        if (!readWideString(d, pos + 6, pos + len, blockName, nameConsumed)) break;
        if (blockName == "StringFileInfo") {
            parseStringFileInfo(d, pos, pos + len, info);
        }
        pos += align4(len);
    }
}

} // namespace

std::string archFromMachine(uint16_t machine) {
    switch (machine) {
        case 0x8664: return "x64";
        case 0x014c: return "x86";
        case 0xaa64: return "arm64";
        case 0x01c0: return "arm";
        case 0x0200: return "ia64";
        default: return "unknown";
    }
}

PeInfo inspectPe(const std::filesystem::path& path) {
    PeInfo info;
    auto text = fsutil::readFile(path);
    if (!text || text->size() < 64) return info;
    const std::vector<uint8_t> d(text->begin(), text->end());
    info.fileSize = d.size();
    if (d[0] != 'M' || d[1] != 'Z') return info;
    const uint32_t eLfanew = u32(d, 0x3c);
    if (static_cast<size_t>(eLfanew) + 24 > d.size()) return info;
    if (d[eLfanew] != 'P' || d[eLfanew + 1] != 'E' || d[eLfanew + 2] != 0 || d[eLfanew + 3] != 0) return info;
    const size_t nt = eLfanew;
    info.machine = u16(d, nt + 4);
    info.arch = archFromMachine(info.machine);
    info.valid = info.machine != 0;
    if (!info.valid) return info;
    readVersionResource(d, nt, info);
    return info;
}

} // namespace fgd
