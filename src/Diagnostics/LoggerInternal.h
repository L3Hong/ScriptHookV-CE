#pragma once
#include <windows.h>
#include <filesystem>
#include <string>

namespace scripthookv_ce::log::detail {
struct OpenOutcome {
    HANDLE handle = INVALID_HANDLE_VALUE;
    bool usedFallback{};
    DWORD primaryError{};
    DWORD fallbackError{};
    std::wstring openedPath;
};

inline HANDLE OpenAppendShared(const std::filesystem::path &path) noexcept {
    // FILE_APPEND_DATA guarantees atomic EOF writes without separate SetFilePointerEx.
    // Include FILE_SHARE_DELETE so external scanners/log rotators using delete sharing do not conflict.
    return CreateFileW(path.c_str(), FILE_APPEND_DATA | SYNCHRONIZE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}

inline OpenOutcome OpenWithFallback(const std::filesystem::path &primary,
                                    const std::filesystem::path &fallback) noexcept {
    OpenOutcome out{};
    if (!primary.empty()) {
        out.handle = OpenAppendShared(primary);
        if (out.handle != INVALID_HANDLE_VALUE) {
            out.openedPath = primary.wstring();
            return out;
        }
        out.primaryError = GetLastError();
    }
    if (!fallback.empty()) {
        std::error_code ec;
        if (fallback.has_parent_path())
            std::filesystem::create_directories(fallback.parent_path(), ec);
        out.handle = OpenAppendShared(fallback);
        if (out.handle != INVALID_HANDLE_VALUE) {
            out.usedFallback = true;
            out.openedPath = fallback.wstring();
            return out;
        }
        out.fallbackError = GetLastError();
    }
    return out;
}

inline std::filesystem::path DefaultFallbackPath() noexcept {
    wchar_t localAppData[MAX_PATH]{};
    const auto len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (!len || len >= MAX_PATH)
        return {};
    return std::filesystem::path(localAppData) / L"ScriptHookV-CE" / L"ScriptHookV-CE.log";
}
} // namespace scripthookv_ce::log::detail
