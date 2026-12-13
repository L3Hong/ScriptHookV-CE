#pragma once
#include <windows.h>
#include <span>
#include <string_view>
#include <algorithm>
#include <type_traits>
namespace scripthookv_ce::loader {
// No allocation and no fallback search path. A truncated Win32 result is never
// interpreted as a complete executable or system-directory path.
inline bool DllPath(std::span<wchar_t> buffer, DWORD length, std::wstring_view name, bool sibling) noexcept {
    if (!length || length >= buffer.size() || buffer[length] != L'\0' || name.empty() ||
        name.find_first_of(L"\\/:") != name.npos || name.find(L'\0') != name.npos)
        return false;
    std::size_t prefix = length;
    if (sibling) {
        while (prefix && buffer[prefix - 1] != L'\\' && buffer[prefix - 1] != L'/')
            --prefix;
        if (!prefix)
            return false;
    } else if (buffer[prefix - 1] != L'\\' && buffer[prefix - 1] != L'/') {
        if (prefix + 1 >= buffer.size())
            return false;
        buffer[prefix++] = L'\\';
    }
    if (name.size() >= buffer.size() - prefix)
        return false;
    std::copy(name.begin(), name.end(), buffer.begin() + prefix);
    buffer[prefix + name.size()] = L'\0';
    return true;
}
template <class Action, class Failure> DWORD StartupContained(Action action, Failure failure) noexcept {
    static_assert(std::is_nothrow_invocable_v<Failure>);
    try {
        return action();
    } catch (...) {
        failure();
        return ERROR_UNHANDLED_EXCEPTION;
    }
}
} // namespace scripthookv_ce::loader
