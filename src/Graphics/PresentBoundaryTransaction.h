#pragma once
#include "PresentBoundaryPatch.h"
#include <atomic>
#include <memory>
#include <mutex>
namespace scripthookv_ce::graphics {
// Mutation protocol, NOT another acquisition strategy. No executable-memory
// backend is supplied. A lease must pin the mapping and exclude ALL instruction
// entry/fetch (including new threads) until synchronization and release. It
// must also permit linearizable compare-and-mutate against competing writers.
class BoundaryMutationBackend {
  public:
    using Bytes = std::array<unsigned char, 6>;
    struct Lease {
        virtual ~Lease() = default;
        virtual bool CurrentThreadOwns() const noexcept = 0;
    };
    struct Snapshot {
        std::array<std::uint8_t, 32> fingerprint{}, normalizedBodySha256{};
        std::array<std::uint16_t, 4> version{};
        std::uintptr_t imageBase{}, site{}, cell{}, cellTarget{};
        std::uint64_t mappingEpoch{}, mutationStamp{};
        Bytes bytes{};
        bool imageMapping{}, readOnlyCell{}, nonExecutableCell{}, cellPinned{}, forwarderPinned{};
        // Body normalization replaces ONLY the six bytes with the authenticated
        // original; the controller checks their live values separately.
    };
    // Rejected/Conflict with neither ownership nor change means NO mutation by
    // this call. Interrupted receipts must identify an owned postimage/stamp,
    // or the controller quarantines the execution lease.
    enum class Write {
        Applied,
        Rejected,
        Conflict,
        Interrupted
    };
    struct Receipt {
        Write status = Write::Rejected;
        Bytes after{};
        std::uint64_t stamp{};
        bool ownsAfter{}, mayHaveChanged{};
    };
    virtual ~BoundaryMutationBackend() = default;
    virtual std::unique_ptr<Lease> Exclude() noexcept = 0;
    virtual bool Read(Lease &, Snapshot &) noexcept = 0;
    // Stamps must cover EVERY competing edit, including identical-byte writes;
    // an uncoordinated runtime writer invalidates this backend contract.
    virtual Receipt CompareReplace(Lease &, const Bytes &expected, std::uint64_t expectedStamp,
                                   const Bytes &replacement) noexcept = 0;
    virtual bool Synchronize(Lease &) noexcept = 0;
    virtual void CloseAdmission() noexcept = 0; // must not wait for an executing callback
    // Called BEFORE acquiring native execution exclusion. Must refuse self-
    // waits and prove all previously admitted graphics callbacks have left.
    virtual bool DrainGraphics() noexcept = 0;
};
class PresentBoundaryTransaction final {
  public:
    enum class State {
        Uninstalled,
        Installing,
        Installed,
        Restoring,
        Conflict,
        Failed
    };
    enum class Failure {
        None,
        Busy,
        InvalidState,
        InvalidPlan,
        NoExclusion,
        WrongThread,
        Unreadable,
        BuildMismatch,
        MappingMismatch,
        BodyMismatch,
        CellMismatch,
        BytesConflict,
        WriteRejected,
        Interrupted,
        VerificationFailed,
        SynchronizationFailed,
        RollbackFailed,
        RollbackConflict,
        UnknownMutation,
        RundownPending
    };
    struct Result {
        State state;
        Failure failure;
        bool rollbackAttempted{}, rollbackSucceeded{}, exclusionRetained{};
    };
    PresentBoundaryTransaction(std::shared_ptr<BoundaryMutationBackend>, std::uintptr_t imageBase, PresentBoundaryPatch,
                               std::uintptr_t pinnedForwarder);
    ~PresentBoundaryTransaction();
    PresentBoundaryTransaction(const PresentBoundaryTransaction &) = delete;
    PresentBoundaryTransaction &operator=(const PresentBoundaryTransaction &) = delete;
    Result Install();
    Result Restore(); // explicit recovery; never an automatic retry
    State CurrentState() const noexcept {
        return m_state.load(std::memory_order_acquire);
    }
    bool ExclusionRetained() const noexcept {
        return m_retained.load(std::memory_order_acquire);
    }

  private:
    using Bytes = BoundaryMutationBackend::Bytes;
    struct Anchor {
        std::shared_ptr<BoundaryMutationBackend> backend;
        std::unique_ptr<BoundaryMutationBackend::Lease> lease;
    };
    std::unique_ptr<Anchor> m_anchor;
    std::uintptr_t m_base{}, m_forwarder{};
    PresentBoundaryPatch m_patch;
    std::atomic<State> m_state{State::Uninstalled};
    std::atomic<bool> m_retained{};
    std::mutex m_operation;
    std::uint64_t m_epoch{}, m_stamp{};
    Bytes m_after{};
    bool m_owns{}, m_everTouched{}, m_valid{};
    Failure Verify(const BoundaryMutationBackend::Snapshot &) const noexcept;
    Result Finish(State, Failure, std::unique_ptr<BoundaryMutationBackend::Lease>, bool retain = false,
                  bool rollback = false, bool rolledBack = false);
    Result Rollback(std::unique_ptr<BoundaryMutationBackend::Lease>, const BoundaryMutationBackend::Receipt &,
                    const Bytes &previous, bool previouslyOwned, Failure);
};
} // namespace scripthookv_ce::graphics
