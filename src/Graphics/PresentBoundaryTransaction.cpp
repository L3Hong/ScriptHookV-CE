#include "PresentBoundaryTransaction.h"
#include "../Engine/GameBuildProfile3889Graphics.h"
namespace scripthookv_ce::graphics {
namespace profile = game::legacy3889::graphics;
PresentBoundaryTransaction::PresentBoundaryTransaction(std::shared_ptr<BoundaryMutationBackend> backend,
                                                       std::uintptr_t base, PresentBoundaryPatch patch,
                                                       std::uintptr_t forwarder)
    : m_anchor(std::make_unique<Anchor>()), m_base(base), m_forwarder(forwarder), m_patch(patch) {
    m_anchor->backend = std::move(backend);
    const auto encoded = PresentBoundaryPatch::Encode(patch.site, patch.cell, patch.original);
    m_valid = m_anchor->backend && base && forwarder && base <= UINTPTR_MAX - profile::PresentBoundary &&
              patch.site == base + profile::PresentBoundary && encoded && encoded->resume == patch.resume &&
              encoded->installed == patch.installed && patch.cell <= UINTPTR_MAX - sizeof(std::uintptr_t) &&
              (patch.cell + sizeof(std::uintptr_t) <= patch.site || patch.resume <= patch.cell) &&
              !(forwarder >= patch.site && forwarder < patch.resume);
}
PresentBoundaryTransaction::~PresentBoundaryTransaction() {
    if (m_anchor->backend)
        m_anchor->backend->CloseAdmission();
    // Never unlock quarantined execution or retire a possibly fetched cell/
    // entry on destruction. The host and any held lease remain process-pinned.
    if (m_everTouched || m_anchor->lease)
        (void)m_anchor.release();
}
PresentBoundaryTransaction::Failure PresentBoundaryTransaction::Verify(
    const BoundaryMutationBackend::Snapshot &s) const noexcept {
    if (s.fingerprint != game::legacy3889::Fingerprint || s.version != game::legacy3889::FileVersion)
        return Failure::BuildMismatch;
    if (!s.imageMapping || s.imageBase != m_base || s.site != m_patch.site || !s.mappingEpoch || !s.mutationStamp ||
        (m_epoch && s.mappingEpoch != m_epoch))
        return Failure::MappingMismatch;
    if (s.normalizedBodySha256 != profile::NormalizedPresentBodySha256)
        return Failure::BodyMismatch;
    if (s.cell != m_patch.cell || s.cellTarget != m_forwarder || !s.readOnlyCell || !s.nonExecutableCell ||
        !s.cellPinned || !s.forwarderPinned)
        return Failure::CellMismatch;
    return Failure::None;
}
PresentBoundaryTransaction::Result PresentBoundaryTransaction::Finish(
    State state, Failure failure, std::unique_ptr<BoundaryMutationBackend::Lease> lease, bool retain, bool rollback,
    bool rolledBack) {
    if (retain) {
        m_anchor->lease = std::move(lease);
        m_retained.store(true, std::memory_order_release);
    } else
        m_retained.store(false, std::memory_order_release);
    m_state.store(state, std::memory_order_release);
    return {state, failure, rollback, rolledBack, retain}; // non-retained lease releases only after state publication
}
PresentBoundaryTransaction::Result PresentBoundaryTransaction::Rollback(
    std::unique_ptr<BoundaryMutationBackend::Lease> lease, const BoundaryMutationBackend::Receipt &receipt,
    const Bytes &previous, bool previouslyOwned, Failure primary) {
    auto &host = *m_anchor->backend;
    host.CloseAdmission();
    m_everTouched = m_everTouched || receipt.mayHaveChanged || receipt.ownsAfter;
    if (!receipt.ownsAfter || !receipt.stamp) {
        m_owns = false;
        return Finish(State::Failed, Failure::UnknownMutation, std::move(lease), true);
    }
    m_owns = true;
    m_after = receipt.after;
    m_stamp = receipt.stamp;
    const auto undo = host.CompareReplace(*lease, receipt.after, receipt.stamp, previous);
    if (undo.status == BoundaryMutationBackend::Write::Conflict) {
        m_owns = false;
        return Finish(State::Conflict, Failure::RollbackConflict, std::move(lease), true, true);
    }
    if (undo.ownsAfter && undo.stamp) {
        m_after = undo.after;
        m_stamp = undo.stamp;
        m_owns = true;
    } else if (undo.mayHaveChanged)
        m_owns = false;
    BoundaryMutationBackend::Snapshot check{};
    if (undo.status == BoundaryMutationBackend::Write::Applied && undo.ownsAfter && undo.stamp &&
        undo.after == previous && host.Read(*lease, check) && Verify(check) == Failure::None &&
        check.bytes == previous && check.mutationStamp == undo.stamp && host.Synchronize(*lease)) {
        m_owns = previouslyOwned;
        m_after = previous;
        return Finish(State::Failed, primary, std::move(lease), false, true, true);
    }
    return Finish(State::Failed, Failure::RollbackFailed, std::move(lease), true, true);
}
PresentBoundaryTransaction::Result PresentBoundaryTransaction::Install() {
    std::unique_lock operation(m_operation, std::try_to_lock);
    if (!operation.owns_lock())
        return {CurrentState(), Failure::Busy, false, false, ExclusionRetained()};
    if (CurrentState() != State::Uninstalled)
        return {CurrentState(), Failure::InvalidState, false, false, ExclusionRetained()};
    m_state = State::Installing;
    if (!m_valid)
        return Finish(State::Failed, Failure::InvalidPlan, {});
    auto &host = *m_anchor->backend;
    auto lease = host.Exclude();
    if (!lease)
        return Finish(State::Failed, Failure::NoExclusion, {});
    if (!lease->CurrentThreadOwns())
        return Finish(State::Failed, Failure::WrongThread, std::move(lease), true);
    BoundaryMutationBackend::Snapshot before{};
    if (!host.Read(*lease, before))
        return Finish(State::Failed, Failure::Unreadable, std::move(lease));
    if (const auto error = Verify(before); error != Failure::None)
        return Finish(State::Failed, error, std::move(lease));
    if (before.bytes != m_patch.original)
        return Finish(State::Conflict, Failure::BytesConflict, std::move(lease));
    m_epoch = before.mappingEpoch;
    const auto write = host.CompareReplace(*lease, m_patch.original, before.mutationStamp, m_patch.installed);
    m_everTouched = write.mayHaveChanged || write.ownsAfter;
    if (write.status == BoundaryMutationBackend::Write::Conflict && !write.mayHaveChanged && !write.ownsAfter)
        return Finish(State::Conflict, Failure::BytesConflict, std::move(lease));
    if (write.status == BoundaryMutationBackend::Write::Rejected && !write.mayHaveChanged && !write.ownsAfter)
        return Finish(State::Failed, Failure::WriteRejected, std::move(lease));
    if (write.status != BoundaryMutationBackend::Write::Applied || !write.ownsAfter || !write.stamp ||
        write.after != m_patch.installed)
        return Rollback(std::move(lease), write, m_patch.original, false, Failure::Interrupted);
    m_owns = true;
    m_after = write.after;
    m_stamp = write.stamp;
    BoundaryMutationBackend::Snapshot after{};
    if (!host.Read(*lease, after) || Verify(after) != Failure::None || after.bytes != m_patch.installed ||
        after.mutationStamp != write.stamp)
        return Rollback(std::move(lease), write, m_patch.original, false, Failure::VerificationFailed);
    if (!host.Synchronize(*lease))
        return Rollback(std::move(lease), write, m_patch.original, false, Failure::SynchronizationFailed);
    return Finish(State::Installed, Failure::None, std::move(lease));
}
PresentBoundaryTransaction::Result PresentBoundaryTransaction::Restore() {
    std::unique_lock operation(m_operation, std::try_to_lock);
    if (!operation.owns_lock())
        return {CurrentState(), Failure::Busy, false, false, ExclusionRetained()};
    if (CurrentState() == State::Uninstalled)
        return {State::Uninstalled, Failure::None};
    if (!m_valid)
        return Finish(State::Failed, Failure::InvalidPlan, {});
    auto &host = *m_anchor->backend;
    host.CloseAdmission();
    if (!host.DrainGraphics()) {
        m_state = State::Failed;
        return {State::Failed, Failure::RundownPending, false, false, ExclusionRetained()};
    }
    // A quarantined mutex/thread exclusion may only be recovered by its owner.
    if (m_anchor->lease && !m_anchor->lease->CurrentThreadOwns())
        return {CurrentState(), Failure::WrongThread, false, false, true};
    m_state = State::Restoring;
    const bool recovering = static_cast<bool>(m_anchor->lease);
    auto lease = recovering ? std::move(m_anchor->lease) : host.Exclude();
    if (!lease)
        return Finish(State::Failed, Failure::NoExclusion, {});
    if (!lease->CurrentThreadOwns())
        return Finish(State::Failed, Failure::WrongThread, std::move(lease), true);
    BoundaryMutationBackend::Snapshot before{};
    if (!host.Read(*lease, before))
        return Finish(State::Failed, Failure::Unreadable, std::move(lease), recovering);
    if (const auto error = Verify(before); error != Failure::None) {
        m_owns = false;
        return Finish(State::Conflict, error, std::move(lease), recovering);
    }
    if (before.bytes == m_patch.original) {
        if (!host.Synchronize(*lease))
            return Finish(State::Failed, Failure::SynchronizationFailed, std::move(lease), recovering);
        m_owns = false;
        return Finish(State::Uninstalled, Failure::None, std::move(lease));
    }
    if (!m_owns || before.bytes != m_after || before.mutationStamp != m_stamp) {
        m_owns = false;
        return Finish(State::Conflict, Failure::BytesConflict, std::move(lease), recovering);
    }
    const auto previous = m_after;
    const auto write = host.CompareReplace(*lease, previous, m_stamp, m_patch.original);
    if (write.status == BoundaryMutationBackend::Write::Conflict && !write.mayHaveChanged && !write.ownsAfter) {
        m_owns = false;
        return Finish(State::Conflict, Failure::BytesConflict, std::move(lease), recovering);
    }
    if (write.status == BoundaryMutationBackend::Write::Rejected && !write.mayHaveChanged && !write.ownsAfter)
        return Finish(State::Failed, Failure::WriteRejected, std::move(lease), recovering);
    if (write.status != BoundaryMutationBackend::Write::Applied || !write.ownsAfter || !write.stamp ||
        write.after != m_patch.original)
        return Rollback(std::move(lease), write, previous, true, Failure::Interrupted);
    BoundaryMutationBackend::Snapshot after{};
    if (!host.Read(*lease, after) || Verify(after) != Failure::None || after.bytes != m_patch.original ||
        after.mutationStamp != write.stamp)
        return Rollback(std::move(lease), write, previous, true, Failure::VerificationFailed);
    if (!host.Synchronize(*lease))
        return Rollback(std::move(lease), write, previous, true, Failure::SynchronizationFailed);
    m_owns = false;
    return Finish(State::Uninstalled, Failure::None, std::move(lease));
}
} // namespace scripthookv_ce::graphics
