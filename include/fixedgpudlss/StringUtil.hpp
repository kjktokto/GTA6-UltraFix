#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// StringUtil — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd::str {

std::string trim(std::string_view s);
std::string ltrim(std::string_view s);
std::string rtrim(std::string_view s);
std::string lower(std::string_view s);
std::string upper(std::string_view s);
bool startsWith(std::string_view s, std::string_view prefix);
bool endsWith(std::string_view s, std::string_view suffix);
bool contains(std::string_view s, std::string_view needle);
bool startsWithCi(std::string_view s, std::string_view prefix);
bool endsWithCi(std::string_view s, std::string_view suffix);
bool containsCi(std::string_view s, std::string_view needle);
std::vector<std::string> split(std::string_view s, char delimiter, bool keepEmpty = false);
std::string join(const std::vector<std::string>& parts, std::string_view separator);
std::string replaceAll(std::string s, std::string_view from, std::string_view to);
std::string replaceAllCi(std::string s, std::string_view from, std::string_view to);
std::string slugify(std::string_view s);
std::string shellQuote(std::string_view s);
std::string padRight(std::string_view s, size_t width, char fill = ' ');
std::string formatBytes(uint64_t bytes);
std::string hexEncode(const uint8_t* data, size_t len);
std::string utf16LeToUtf8(const uint8_t* data, size_t byteLen);
std::string ellipsize(std::string_view s, size_t maxLen);

} // namespace fgd::str
