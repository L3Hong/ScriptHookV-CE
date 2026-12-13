#include "Graphics/ImageDataSlot.h"
#include <stdexcept>
#include <iostream>
namespace {
int Original() {
    return 1;
}
int Replacement() {
    return 2;
}
int Foreign() {
    return 3;
}
#pragma section(".slot", read)
__declspec(allocate(".slot")) void *table[]{reinterpret_cast<void *>(Original), reinterpret_cast<void *>(Original)};
unsigned calls{}, failFirst{}, failLast{};
BOOL WINAPI Protect(LPVOID address, SIZE_T size, DWORD protection, PDWORD prior) {
    ++calls;
    if (calls >= failFirst && calls <= failLast) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return VirtualProtect(address, size, protection, prior);
}
void Check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
void *Read() {
    void *value{};
    SIZE_T size{};
    Check(ReadProcessMemory(GetCurrentProcess(), table, &value, 8, &size) && size == 8, "Read test slot");
    return value;
}
void Set(void *value) {
    DWORD prior{}, ignored{};
    Check(VirtualProtect(table, 8, PAGE_READWRITE, &prior) != 0, "Protect test slot");
    InterlockedExchangePointer(table, value);
    Check(VirtualProtect(table, 8, prior, &ignored) != 0, "Restore test page");
}
void ReadOnly() {
    MEMORY_BASIC_INFORMATION page{};
    Check(VirtualQuery(table, &page, sizeof page) && page.Protect == PAGE_READONLY, "Image data protection changed");
}
} // namespace
int main() {
    try {
        using Slot = scripthookv_ce::graphics::ImageDataSlot;
        auto original = reinterpret_cast<void *>(Original), replacement = reinterpret_cast<void *>(Replacement),
             foreign = reinterpret_cast<void *>(Foreign);
        Slot normal;
        Check(normal.Install(table, replacement) && Read() == replacement, "Image slot install failed");
        ReadOnly();
        Check(normal.Restore() && Read() == original, "Image slot restore failed");
        ReadOnly();
        Slot stale;
        stale.original = original;
        Set(foreign);
        Check(!stale.Install(table, replacement) && Read() == foreign && stale.original == original,
              "Forwarder changed after publication preparation");
        Set(original);
        Slot conflict;
        Check(conflict.Install(table, replacement), "Install before conflict");
        Set(foreign);
        Check(!conflict.Restore() && Read() == foreign, "Restore overwrote a foreign owner");
        Set(replacement);
        Check(conflict.Restore(), "Retry after conflict");
        for (auto failures : {std::pair{1u, 1u}, std::pair{2u, 2u}, std::pair{2u, 3u}}) {
            calls = 0;
            failFirst = failures.first;
            failLast = failures.second;
            Slot::Api api{};
            api.protect = Protect;
            Slot guarded(api);
            Check(!guarded.Install(table, replacement) && Read() == original,
                  "Protection failure did not roll back the pointer");
            failFirst = failLast = 0;
            Check(guarded.Restore(), "Deferred protection repair failed");
            ReadOnly();
        }
        std::cout
            << "Image-data slots: protection, immutable forwarders, rollback, conflict and deferred repair passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
