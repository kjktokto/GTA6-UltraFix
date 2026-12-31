#include "fixedgpudlss/StringUtil.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

// Unit: StringUtil. See include/fixedgpudlss/StringUtil.hpp for the contract.
namespace fgd::str {

std::string ltrim(std::string_view s) {
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return std::string(s.substr(i));
}

std::string rtrim(std::string_view s) {
    size_t n = s.size();
    while (n > 0 && std::isspace(static_cast<unsigned char>(s[n - 1]))) --n;
    return std::string(s.substr(0, n));
}

std::string trim(std::string_view s) {
    size_t i = 0;
    size_t n = s.size();
    while (i < n && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    while (n > i && std::isspace(static_cast<unsigned char>(s[n - 1]))) --n;
    return std::string(s.substr(i, n - i));
}

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string upper(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

bool startsWith(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

bool endsWith(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool contains(std::string_view s, std::string_view needle) {
    return needle.empty() || s.find(needle) != std::string_view::npos;
}

bool startsWithCi(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

bool endsWithCi(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size()) return false;
    return startsWithCi(s.substr(s.size() - suffix.size()), suffix);
}

bool containsCi(std::string_view s, std::string_view needle) {
    if (needle.empty()) return true;
    if (needle.size() > s.size()) return false;
    for (size_t i = 0; i + needle.size() <= s.size(); ++i) {
        bool same = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(s[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                same = false;
                break;
            }
        }
        if (same) return true;
    }
    return false;
}

std::vector<std::string> split(std::string_view s, char delimiter, bool keepEmpty) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        const size_t pos = s.find(delimiter, start);
        const std::string_view part = pos == std::string_view::npos ? s.substr(start) : s.substr(start, pos - start);
        if (keepEmpty || !part.empty()) out.emplace_back(part);
        if (pos == std::string_view::npos) break;
        start = pos + 1;
    }
    return out;
}

std::string join(const std::vector<std::string>& parts, std::string_view separator) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out.append(separator);
        out.append(parts[i]);
    }
    return out;
}

std::string replaceAll(std::string s, std::string_view from, std::string_view to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::string replaceAllCi(std::string s, std::string_view from, std::string_view to) {
    if (from.empty() || from.size() > s.size()) return s;
    size_t pos = 0;
    while (pos + from.size() <= s.size()) {
        bool match = true;
        for (size_t i = 0; i < from.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(s[pos + i])) !=
                std::tolower(static_cast<unsigned char>(from[i]))) {
                match = false;
                break;
            }
        }
        if (match) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        } else {
            ++pos;
        }
    }
    return s;
}

std::string slugify(std::string_view s) {
    std::string out;
    bool lastDash = false;
    for (unsigned char c : s) {
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
            lastDash = false;
        } else if (!out.empty() && !lastDash) {
            out.push_back('-');
            lastDash = true;
        }
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    if (out.empty()) out = "item";
    return out;
}

std::string shellQuote(std::string_view s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

std::string padRight(std::string_view s, size_t width, char fill) {
    std::string out(s);
    if (out.size() < width) out.append(width - out.size(), fill);
    return out;
}

std::string formatBytes(uint64_t bytes) {
    static const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double value = static_cast<double>(bytes);
    size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < sizeof(units) / sizeof(units[0])) {
        value /= 1024.0;
        ++unit;
    }
    char buf[64];
    if (unit == 0) std::snprintf(buf, sizeof(buf), "%llu %s", static_cast<unsigned long long>(bytes), units[unit]);
    else std::snprintf(buf, sizeof(buf), "%.1f %s", value, units[unit]);
    return buf;
}

std::string hexEncode(const uint8_t* data, size_t len) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 0x0f]);
    }
    return out;
}

static void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string utf16LeToUtf8(const uint8_t* data, size_t byteLen) {
    std::string out;
    out.reserve(byteLen);
    for (size_t i = 0; i + 1 < byteLen; i += 2) {
        uint32_t cp = static_cast<uint32_t>(data[i]) | (static_cast<uint32_t>(data[i + 1]) << 8);
        if (cp == 0) break;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 3 < byteLen) {
            const uint32_t lo = static_cast<uint32_t>(data[i + 2]) | (static_cast<uint32_t>(data[i + 3]) << 8);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        appendUtf8(out, cp);
    }
    return out;
}

std::string ellipsize(std::string_view s, size_t maxLen) {
    if (s.size() <= maxLen) return std::string(s);
    if (maxLen <= 3) return std::string(s.substr(0, maxLen));
    return std::string(s.substr(0, maxLen - 3)) + "...";
}

} // namespace fgd::str
