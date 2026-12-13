#pragma once
#include <windows.h>

namespace scripthookv_ce::memory {

inline constexpr bool IsAccessible(DWORD protect) noexcept {
    return (protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0;
}

inline constexpr bool IsExecutable(DWORD protect) noexcept {
    if (!IsAccessible(protect))
        return false;
    const DWORD access = protect & 0xffu;
    return access == PAGE_EXECUTE || access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE ||
           access == PAGE_EXECUTE_WRITECOPY;
}

inline constexpr bool IsReadableExecutable(DWORD protect) noexcept {
    if (!IsAccessible(protect))
        return false;
    const DWORD access = protect & 0xffu;
    return access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
}

inline constexpr bool IsImageDataReadable(DWORD protect) noexcept {
    if (!IsAccessible(protect))
        return false;
    const DWORD access = protect & 0xffu;
    return access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_WRITECOPY ||
           access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
}

inline constexpr bool IsWritable(DWORD protect) noexcept {
    if (!IsAccessible(protect))
        return false;
    const DWORD access = protect & 0xffu;
    return access == PAGE_READWRITE || access == PAGE_WRITECOPY || access == PAGE_EXECUTE_READWRITE ||
           access == PAGE_EXECUTE_WRITECOPY;
}

inline constexpr bool IsDataWritable(DWORD protect) noexcept {
    if (!IsAccessible(protect))
        return false;
    const DWORD access = protect & 0xffu;
    return access == PAGE_READWRITE || access == PAGE_WRITECOPY;
}

inline constexpr bool IsPrivateDataReadable(DWORD protect) noexcept {
    if (!IsAccessible(protect))
        return false;
    const DWORD access = protect & 0xffu;
    return access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_WRITECOPY;
}

inline bool PinModuleAtAddress(const void *address, HMODULE *outModule = nullptr) noexcept {
    if (!address)
        return false;
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(address), &module))
        return false;
    if (outModule)
        *outModule = module;
    return true;
}

inline bool IsExecutableCodePage(const void *address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    return address && VirtualQuery(address, &info, sizeof info) == sizeof info && info.State == MEM_COMMIT &&
           IsExecutable(info.Protect);
}

inline bool IsExecutableImageCode(const void *address, HMODULE expectedModule = nullptr,
                                  bool requireReadable = false) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!address || VirtualQuery(address, &info, sizeof info) != sizeof info || info.State != MEM_COMMIT ||
        info.Type != MEM_IMAGE)
        return false;
    if (!(requireReadable ? IsReadableExecutable(info.Protect) : IsExecutable(info.Protect)))
        return false;
    return !expectedModule || info.AllocationBase == expectedModule;
}

inline bool IsPinnedExecutableImageCode(const void *address, HMODULE *outModule = nullptr,
                                        bool requireReadable = true) noexcept {
    return IsExecutableImageCode(address, nullptr, requireReadable) && PinModuleAtAddress(address, outModule);
}

} // namespace scripthookv_ce::memory
