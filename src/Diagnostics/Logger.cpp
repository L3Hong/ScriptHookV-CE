#include "Logger.h"
#include "LoggerInternal.h"
#include <windows.h>
#include <filesystem>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <sstream>
namespace {
std::mutex g_mtx;
HANDLE g_file = INVALID_HANDLE_VALUE;
bool g_openAttempted{};

void WriteLineRaw(HANDLE handle, const std::string &line, bool flush) noexcept {
    if (handle == INVALID_HANDLE_VALUE)
        return;
    DWORD written{};
    if (WriteFile(handle, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
        written == line.size() && flush)
        FlushFileBuffers(handle);
}

std::string FormatLine(const char *levelName, std::string_view message) {
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm time{};
    localtime_s(&time, &now);
    std::ostringstream stream;
    stream << std::put_time(&time, "%Y-%m-%d %H:%M:%S") << " [" << levelName << "] " << message << '\n';
    return stream.str();
}

void OpenOnce() {
    if (g_openAttempted)
        return;
    g_openAttempted = true;
    wchar_t path[MAX_PATH]{};
    const auto length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    const auto primary =
        (length && length < MAX_PATH) ? (std::filesystem::path(path).parent_path() / L"ScriptHookV-CE.log")
                                      : std::filesystem::path{};
    const auto fallback = scripthookv_ce::log::detail::DefaultFallbackPath();
    const auto outcome = scripthookv_ce::log::detail::OpenWithFallback(primary, fallback);
    g_file = outcome.handle;
    std::ostringstream header;
    header << "Logger.Opened mode=" << (g_file == INVALID_HANDLE_VALUE ? "unavailable"
                                        : outcome.usedFallback         ? "fallback"
                                                                       : "primary")
           << " pid=" << GetCurrentProcessId() << " primaryError=" << outcome.primaryError
           << " fallbackError=" << outcome.fallbackError;
    const auto msg = header.str();
    if (g_file != INVALID_HANDLE_VALUE)
        WriteLineRaw(g_file, FormatLine("INFO", msg), true);
    OutputDebugStringA((std::string("[ScriptHookV CE] ") + msg + "\n").c_str());
}
} // namespace
namespace scripthookv_ce::log {
void Initialize() {
    std::lock_guard lock(g_mtx);
    OpenOnce();
}
void Write(Level level, std::string_view message) {
    std::lock_guard lock(g_mtx);
    OpenOnce();
    const char *names[]{"TRACE", "INFO", "WARN", "ERROR", "CRITICAL"};
    const auto line = FormatLine(names[static_cast<unsigned>(level)], message);
    // Preserve immediate durability for Error/Critical; ordinary Info lines remain
    // visible via atomic FILE_APPEND_DATA WriteFile without forcing a disk barrier.
    WriteLineRaw(g_file, line, level == Level::Error || level == Level::Critical);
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
