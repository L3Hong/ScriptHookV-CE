#pragma once
#include <string_view>
namespace scripthookv_ce::log {
enum class Level {
    Trace,
    Info,
    Warning,
    Error,
    Critical
};
void Initialize();
void Write(Level level, std::string_view message);
void Flush();
void Shutdown();
} // namespace scripthookv_ce::log
