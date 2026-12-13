#pragma once
#include "scripthookv_ce/common.h"
#include <windows.h>
#include <string>

namespace scripthookv_ce::engine {
BuildInfo DetectBuild(HMODULE module);
BuildInfo InspectExecutable(const std::wstring &path);
bool FileSha256(const wchar_t *path, std::array<std::uint8_t, 32> &digest) noexcept;
bool IsStoryModeProcess();
std::string Sha256Hex(const std::array<std::uint8_t, 32> &digest);
std::wstring FileVersionString(const std::wstring &path);
} // namespace scripthookv_ce::engine
