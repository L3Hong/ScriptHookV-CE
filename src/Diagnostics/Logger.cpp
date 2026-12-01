#include "Logger.h"
#include <windows.h>
#include <filesystem>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <sstream>
namespace {
std::mutex g_mtx;
HANDLE g_file = INVALID_HANDLE_VALUE;
void Open() {
    if (g_file != INVALID_HANDLE_VALUE)
        return;
    wchar_t path[MAX_PATH]{};
    const auto length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return;
    const auto file = std::filesystem::path(path).parent_path() / L"ScriptHookV-CE.log";
    g_file = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
}
} // namespace
namespace scripthookv_ce::log {
void Initialize() {
    std::lock_guard lock(g_mtx);
    Open();
}
void Write(Level level, std::string_view message) {
    std::lock_guard lock(g_mtx);
    Open();
    const char *names[]{"TRACE", "INFO", "WARN", "ERROR", "CRITICAL"};
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm time{};
    localtime_s(&time, &now);
    std::ostringstream stream;
    stream << std::put_time(&time, "%Y-%m-%d %H:%M:%S") << " [" << names[static_cast<unsigned>(level)] << "] "
           << message << '\n';
    const auto line = stream.str();
    if (g_file != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER end{};
        DWORD written{};
        if (SetFilePointerEx(g_file, end, nullptr, FILE_END) &&
            WriteFile(g_file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
            written == line.size())
            // Preserve immediate failure durability. Ordinary diagnostics remain
            // visible through WriteFile without forcing a disk barrier per line;
            // Shutdown flushes the complete stream once.
            if (level == Level::Error || level == Level::Critical)
                FlushFileBuffers(g_file);
    }
    OutputDebugStringA((std::string("[ScriptHookV CE] ") + std::string(message) + "\n").c_str());
}
void Flush() {
    std::lock_guard lock(g_mtx);
    if (g_file != INVALID_HANDLE_VALUE)
        FlushFileBuffers(g_file);
}
void Shutdown() {
    Flush();
}
} // namespace scripthookv_ce::log
