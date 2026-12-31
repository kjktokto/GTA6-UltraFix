#pragma once

#include <string>
#include <string_view>

// Log — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

enum class LogLevel {
    Error,
    Warn,
    Info,
    Debug,
};

void setLogLevel(LogLevel level);
void setLogColor(bool enabled);
void logError(std::string_view msg);
void logWarn(std::string_view msg);
void logInfo(std::string_view msg);
void logDebug(std::string_view msg);

} // namespace fgd
