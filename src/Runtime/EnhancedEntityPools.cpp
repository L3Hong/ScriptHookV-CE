#include "EnhancedEntityPools.h"
#include "NativeFaultBoundary.h"
#include "../Engine/WindowsImageSnapshot.h"
#include "../Engine/GameBuildContextWin.h"
#include "../Engine/BoundedMemoryQuery.h"
#include "../Engine/MemoryValidation.h"
#include "scripthookv_ce/runtime.h"
#include <bcrypt.h>
#include <new>
#include <algorithm>

namespace scripthookv_ce::runtime::enhanced_pools {
namespace {
class WindowsAccess final : public Access {
    const std::uintptr_t base_;
    const Validator validator_;
    bool codeVerified_{};
    std::uint64_t codeRevision_{};
    bool Range(std::uintptr_t address, std::size_t size, bool code, bool output = false) noexcept {
        if (address < 0x10000 || !size || size > UINTPTR_MAX - address)
            return false;
        return game::BoundedMemoryQuery::Range(address, size, [&](const auto &page) noexcept {
            if (code)
                return page.type == MEM_IMAGE && page.allocation == base_ &&
                       memory::IsReadableExecutable(page.protection);
            if (output)
                return page.allocation != base_ && memory::IsDataWritable(page.protection);
            return page.type == MEM_PRIVATE && memory::IsPrivateDataReadable(page.protection);
        });
    }

  public:
    WindowsAccess(std::uintptr_t base, Validator validator) : base_(base), validator_(validator) {}
    bool Current() noexcept override {
        return validator_ && validator_();
    }
    bool Code() noexcept override {
        const auto revision = poolCodeRevision.load(std::memory_order_acquire);
        if (revision != codeRevision_) {
            codeVerified_ = VerifyCode();
            codeRevision_ = revision;
        }
        return codeVerified_;
    }
    bool VerifyCode() noexcept {
        if (!game::enhanced1158::Matches(Build()))
            return false;
        constexpr char hex[] = "0123456789abcdef";
        const auto *context = game::GetGameBuildContext();
        if (!context || context->base != base_) return false;
        std::array<game::BoundedMemoryQuery::Span, profile::Code.size()> spans{};
        for (std::size_t i = 0; i < spans.size(); ++i) {
            const auto &probe = profile::Code[i];
            if (!probe.size || probe.size > UINTPTR_MAX - base_ - probe.rva ||
                !context->ContainsCode(base_ + probe.rva) || !context->ContainsCode(base_ + probe.rva + probe.size - 1))
                return false;
            spans[i] = {base_ + probe.rva, probe.size};
        }
        if (!game::BoundedMemoryQuery::Spans(spans, base_, MEM_IMAGE, [](const auto &page) noexcept {
            return memory::IsReadableExecutable(page.protection);
        })) return false;
        for (const auto &probe : profile::Code) {
            std::array<unsigned char, 512> bytes{};
            std::array<unsigned char, 32> digest{};
            if (probe.size > bytes.size() || probe.sha256.size() != 64 ||
                !Read(base_ + probe.rva, bytes.data(), probe.size) ||
                BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, bytes.data(), static_cast<ULONG>(probe.size),
                           digest.data(), 32) < 0)
                return false;
            for (unsigned i = 0; i < 32; ++i)
                if (probe.sha256[i * 2] != hex[digest[i] >> 4] || probe.sha256[i * 2 + 1] != hex[digest[i] & 15])
                    return false;
        }
        return true;
    }
    bool Read(std::uintptr_t at, void *out, std::size_t size) noexcept override {
        return game::LocalRead(nullptr, at, out, size);
    }
    bool Heap(std::uintptr_t at, std::size_t size) noexcept override {
        return Range(at, size, false);
    }
    bool ImageCode(std::uintptr_t at, std::size_t size) noexcept override {
        const auto *context = game::GetGameBuildContext();
        return context && context->base == base_ && size && size <= UINTPTR_MAX - at && context->ContainsCode(at) &&
               context->ContainsCode(at + size - 1) && Range(at, size, true);
    }
    bool Writable(int *out, std::size_t size) noexcept override {
        return Range(reinterpret_cast<std::uintptr_t>(out), size, false, true);
    }
    bool Write(int *out, int value) noexcept override {
        SIZE_T copied{};
        return WriteProcessMemory(GetCurrentProcess(), out, &value, sizeof value, &copied) && copied == sizeof value;
    }
    bool Create(std::uintptr_t entity, int &handle) noexcept override {
        using Function = int(__fastcall *)(std::uintptr_t);
        struct Call {
            Function function;
            std::uintptr_t entity;
            int handle;
        };
        Call call{reinterpret_cast<Function>(base_ + profile::ToHandle), entity, 0};
        if (!Current() || !Code())
            return false;
        const auto result = InvokeNativeContained(
            [](void *raw) {
                auto &c = *static_cast<Call *>(raw);
                c.handle = c.function(c.entity);
            },
            &call);
        if (result)
            return false;
        handle = call.handle;
        return true;
    }
    void Fault() noexcept override {
        NativeRuntimeStop();
    }
    static void NativeRuntimeStop() noexcept;
};
struct Binding {
    WindowsAccess access;
    Backend backend;
    std::uintptr_t base;
    Validator validator;
    Binding(std::uintptr_t address, Validator proof)
        : access(address, proof), backend(access, address), base(address), validator(proof) {}
};
thread_local Binding *binding{};
} // namespace
// Kept outside the backend's allocation/validation code to preserve the same
// production fault policy used by a failed mutating native.
void WindowsAccess::NativeRuntimeStop() noexcept {
    RequestShutdown();
}
bool Configure(std::uintptr_t base, Validator validator) noexcept {
    if (!base || base > UINTPTR_MAX - game::enhanced1158::ImageSize || !validator ||
        !game::enhanced1158::Matches(Build()))
        return false;
    if (binding)
        return binding->base == base && binding->validator == validator;
    auto *candidate = new (std::nothrow) Binding(base, validator);
    if (!candidate)
        return false;
    if (!candidate->access.Code()) {
        delete candidate;
        return false;
    }
    binding = candidate;
    return true;
}
int Enumerate(Kind kind, int *out, int maximum) noexcept {
    return binding ? binding->backend.Enumerate(kind, out, maximum) : 0;
}
std::uintptr_t Address(int handle) noexcept {
    return binding ? binding->backend.Address(handle) : 0;
}
} // namespace scripthookv_ce::runtime::enhanced_pools
