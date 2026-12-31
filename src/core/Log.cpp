#include "fixedgpudlss/Log.hpp"

#include <cstdio>
#include <mutex>

// Unit: Log. See include/fixedgpudlss/Log.hpp for the contract.
namespace fgd {

namespace {

LogLevel gLevel = LogLevel::Info;
bool gColor = true;
std::mutex gLogMutex;

const char* levelName(LogLevel level) {
    switch (level) {
        case LogLevel::Error: return "error";
        case LogLevel::Warn: return "warn";
        case LogLevel::Info: return "info";
        case LogLevel::Debug: return "debug";
    }
    return "info";
}

const char* levelColor(LogLevel level) {
    switch (level) {
        case LogLevel::Error: return "\033[91m";
        case LogLevel::Warn: return "\033[93m";
        case LogLevel::Info: return "\033[96m";
        case LogLevel::Debug: return "\033[90m";
    }
    return "";
}

void writeLine(LogLevel level, std::string_view msg) {
    if (static_cast<int>(level) > static_cast<int>(gLevel)) return;
    std::lock_guard<std::mutex> lock(gLogMutex);
    if (gColor) {
        std::fprintf(stderr, "%s[%s]\033[0m %.*s\n", levelColor(level), levelName(level),
                     static_cast<int>(msg.size()), msg.data());
    } else {
        std::fprintf(stderr, "[%s] %.*s\n", levelName(level), static_cast<int>(msg.size()), msg.data());
    }
}

} // namespace

void setLogLevel(LogLevel level) { gLevel = level; }
void setLogColor(bool enabled) { gColor = enabled; }
void logError(std::string_view msg) { writeLine(LogLevel::Error, msg); }
void logWarn(std::string_view msg) { writeLine(LogLevel::Warn, msg); }
void logInfo(std::string_view msg) { writeLine(LogLevel::Info, msg); }
void logDebug(std::string_view msg) { writeLine(LogLevel::Debug, msg); }

} // namespace fgd
