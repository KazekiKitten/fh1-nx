// FH1-nx replay NRO: ReXGlue's logging macros (rex/logging.h) without its runtime: each line is formatted with fmt
// and appended to the replay's log file (fh1::replay::LogLine, tools/switch/replay/source/log.cpp).

#pragma once

#include <fmt/format.h>

#include <string>

namespace fh1::replay {
void LogLine(char level, const std::string& line);
}

#define REXLOG_DEBUG(...) ((void)0)
#define REXLOG_INFO(...) ::fh1::replay::LogLine('I', ::fmt::format(__VA_ARGS__))
#define REXLOG_WARN(...) ::fh1::replay::LogLine('W', ::fmt::format(__VA_ARGS__))
#define REXLOG_ERROR(...) ::fh1::replay::LogLine('E', ::fmt::format(__VA_ARGS__))
#define REXLOG_CRITICAL(...) ::fh1::replay::LogLine('C', ::fmt::format(__VA_ARGS__))
#define REXGPU_INFO REXLOG_INFO
#define REXGPU_WARN REXLOG_WARN
#define REXGPU_ERROR REXLOG_ERROR
