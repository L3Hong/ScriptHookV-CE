#pragma once
#include <windows.h>
#include "NativeValidationEpoch.h"
namespace scripthookv_ce::runtime {
// Coordinates ScriptHookVCE-owned checked code writes only. Other software's writes
// are outside the candidate trust boundary; this is not an OS mapping lease.
inline SRWLOCK poolCodeGate = SRWLOCK_INIT;
inline thread_local unsigned poolCodeReaders{};
inline std::atomic<std::uint64_t> poolCodeRevision{1};
class PoolCodeReadLease {
    bool held{};

  public:
    PoolCodeReadLease() = default;
    PoolCodeReadLease(const PoolCodeReadLease &) = delete;
    bool Acquire() noexcept {
        if (held || (!poolCodeReaders && !TryAcquireSRWLockShared(&poolCodeGate)))
            return false;
        ++poolCodeReaders;
        held = true;
        return true;
    }
    void Release() noexcept {
        if (held) {
            held = false;
            if (!--poolCodeReaders)
                ReleaseSRWLockShared(&poolCodeGate);
        }
    }
    ~PoolCodeReadLease() {
        Release();
    }
};
class PoolCodeWriteLease {
    bool held{};

  public:
    PoolCodeWriteLease() noexcept {
        if (!poolCodeReaders)
            held = TryAcquireSRWLockExclusive(&poolCodeGate) != FALSE;
        if (held) {
            poolCodeRevision.fetch_add(1, std::memory_order_acq_rel);
            InvalidateNativeValidation();
        }
    }
    PoolCodeWriteLease(const PoolCodeWriteLease &) = delete;
    explicit operator bool() const noexcept {
        return held;
    }
    ~PoolCodeWriteLease() {
        if (held) {
            poolCodeRevision.fetch_add(1, std::memory_order_acq_rel);
            InvalidateNativeValidation();
            ReleaseSRWLockExclusive(&poolCodeGate);
        }
    }
};
} // namespace scripthookv_ce::runtime
