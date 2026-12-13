#include "Diagnostics/LoggerInternal.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace logd = scripthookv_ce::log::detail;

namespace {
void Check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

struct TempDir {
    std::filesystem::path path;
    TempDir() {
        path = std::filesystem::temp_directory_path() /
               ("scripthookv-ce-logger-test-" + std::to_string(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};
} // namespace

int main() {
    try {
        TempDir dir;
        const auto primary = dir.path / L"primary" / L"ScriptHookV-CE.log";
        const auto fallback = dir.path / L"fallback" / L"ScriptHookV-CE.log";
        std::filesystem::create_directories(primary.parent_path());

        // 1. Primary writable file succeeds directly with atomic append & shared read/write/delete.
        auto r1 = logd::OpenWithFallback(primary, fallback);
        Check(r1.handle != INVALID_HANDLE_VALUE && !r1.usedFallback && r1.primaryError == 0,
              "Primary writable log failed to open");
        const std::string line = "primary-write-ok\n";
        DWORD written{};
        Check(WriteFile(r1.handle, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
                  written == line.size(),
              "Primary write failed");
        Check(FlushFileBuffers(r1.handle) != FALSE, "Primary flush failed");
        CloseHandle(r1.handle);

        // 2. Reproduce exact live ERROR_SHARING_VIOLATION (32): hold primary open with FILE_SHARE_READ only.
        HANDLE blocker = CreateFileW(primary.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
        Check(blocker != INVALID_HANDLE_VALUE, "Failed to create sharing-violation blocker handle");
        auto r2 = logd::OpenWithFallback(primary, fallback);
        CloseHandle(blocker);
        Check(r2.handle != INVALID_HANDLE_VALUE && r2.usedFallback && r2.primaryError == ERROR_SHARING_VIOLATION,
              "Sharing violation did not fall back with ERROR_SHARING_VIOLATION (32)");
        const std::string fbLine = "fallback-write-ok\n";
        Check(WriteFile(r2.handle, fbLine.data(), static_cast<DWORD>(fbLine.size()), &written, nullptr) &&
                  written == fbLine.size(),
              "Fallback write failed");
        CloseHandle(r2.handle);
        {
            std::ifstream in(fallback);
            std::string content;
            std::getline(in, content);
            Check(content == "fallback-write-ok", "Fallback log content mismatch");
        }

        // 3. Missing/inaccessible primary parent directory falls back cleanly without crashing.
        const auto missingPrimary = dir.path / L"does-not-exist" / L"ScriptHookV-CE.log";
        const auto fallback2 = dir.path / L"fallback2" / L"ScriptHookV-CE.log";
        auto r3 = logd::OpenWithFallback(missingPrimary, fallback2);
        Check(r3.handle != INVALID_HANDLE_VALUE && r3.usedFallback && r3.primaryError != 0,
              "Missing primary directory did not fall back");
        CloseHandle(r3.handle);

        std::cout << "Logger tests: primary append, ERROR_SHARING_VIOLATION (32) fallback, and missing-dir fallback passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
