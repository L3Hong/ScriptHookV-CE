#pragma once
#include <windows.h>
#include <cstdint>
namespace scripthookv_ce::graphics {
// Aligned image-data interception only. The caller pins every function and
// keeps immutable forwarding state alive after restoration for fetched entries.
class ImageDataSlot final {
  public:
    struct Api {
        decltype(&VirtualQuery) query = VirtualQuery;
        decltype(&VirtualProtect) protect = VirtualProtect;
    };
    void **address{};
    void *original{}, *replacement{};
    bool installed{};

  private:
    void *allocation_{};
    bool protectionPending_{};
    Api api_;
    bool Exchange(void *expected, void *value) noexcept {
        MEMORY_BASIC_INFORMATION page{};
        DWORD prior{}, ignored{};
        if (!api_.query(address, &page, sizeof page) || page.State != MEM_COMMIT || page.Type != MEM_IMAGE ||
            page.AllocationBase != allocation_ ||
            (page.Protect != PAGE_READONLY && !(protectionPending_ && page.Protect == PAGE_READWRITE)))
            return false;
        if (!api_.protect(address, 8, PAGE_READWRITE, &prior))
            return false;
        if (prior != PAGE_READONLY && !protectionPending_) {
            api_.protect(address, 8, prior, &ignored);
            return false;
        }
        const bool changed = InterlockedCompareExchangePointer(address, value, expected) == expected;
        if (!api_.protect(address, 8, PAGE_READONLY, &ignored)) {
            protectionPending_ = true;
            if (changed)
                InterlockedCompareExchangePointer(address, expected, value);
            if (api_.protect(address, 8, PAGE_READONLY, &ignored))
                protectionPending_ = false;
            return false;
        }
        protectionPending_ = false;
        return changed;
    }
    bool Read(void *&value) noexcept {
        SIZE_T done{};
        return ReadProcessMemory(GetCurrentProcess(), address, &value, 8, &done) && done == 8;
    }

  public:
    ImageDataSlot() : api_{} {}
    explicit ImageDataSlot(Api api) : api_(api) {}
    bool Install(void **at, void *wrapper) noexcept {
        if (installed || protectionPending_ || !at || reinterpret_cast<std::uintptr_t>(at) % 8 || !wrapper)
            return false;
        address = at;
        replacement = wrapper;
        MEMORY_BASIC_INFORMATION page{};
        if (!api_.query(address, &page, sizeof page) || page.State != MEM_COMMIT || page.Type != MEM_IMAGE ||
            page.Protect != PAGE_READONLY)
            return false;
        const auto begin = reinterpret_cast<std::uintptr_t>(page.BaseAddress),
                   point = reinterpret_cast<std::uintptr_t>(at);
        if (point < begin || point - begin > page.RegionSize || 8 > page.RegionSize - (point - begin))
            return false;
        allocation_ = page.AllocationBase;
        void *current{};
        if (!Read(current) || !current || current == replacement || (original && original != current))
            return false;
        if (!original)
            original = current;
        const bool success = Exchange(original, replacement);
        current = nullptr;
        installed = Read(current) && current == replacement;
        return success;
    }
    bool Restore() noexcept {
        if (!address || (!installed && !protectionPending_))
            return true;
        void *current{};
        if (!Read(current))
            return false;
        if (current == original) {
            if (protectionPending_) {
                DWORD ignored{};
                if (!api_.protect(address, 8, PAGE_READONLY, &ignored))
                    return false;
                protectionPending_ = false;
            }
            installed = false;
            return true;
        }
        if (current != replacement || !Exchange(replacement, original))
            return false;
        installed = false;
        return true;
    }
};
} // namespace scripthookv_ce::graphics
