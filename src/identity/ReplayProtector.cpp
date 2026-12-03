#include "identity/ReplayProtector.h"

#include "protocol/v2/DomainHash.h"

#include <limits>

namespace mpv2::identity {

protocol::Result<ReplayStatus> ReplayProtector::Check(
    const protocol::SignedCommand& command) const noexcept {
    using protocol::ErrorCode;
    using protocol::MakeError;
    using protocol::Result;

    auto hash = protocol::CommandHash(command);
    if (!hash) return Result<ReplayStatus>::Failure(hash.error());
    const Key key{command.epoch_id, command.signer_id};
    const auto found = committed_.find(key);
    if (found == committed_.end()) {
        if (command.signer_sequence.value() != 1U) {
            return Result<ReplayStatus>::Failure(
                MakeError(ErrorCode::kSequenceMustStartAtOne));
        }
        return Result<ReplayStatus>::Success(ReplayStatus::kAccepted);
    }
    const auto last = found->second.last_sequence.value();
    const auto current = command.signer_sequence.value();
    if (current == last) {
        if (hash.value() == found->second.command_hash) {
            return Result<ReplayStatus>::Success(ReplayStatus::kDuplicate);
        }
        return Result<ReplayStatus>::Failure(MakeError(ErrorCode::kSequenceConflict));
    }
    if (current < last) {
        return Result<ReplayStatus>::Failure(MakeError(ErrorCode::kSequenceStale));
    }
    if (last == std::numeric_limits<std::uint64_t>::max()) {
        return Result<ReplayStatus>::Failure(MakeError(ErrorCode::kSequenceOverflow));
    }
    if (current != last + 1U) {
        return Result<ReplayStatus>::Failure(MakeError(ErrorCode::kSequenceGap));
    }
    return Result<ReplayStatus>::Success(ReplayStatus::kAccepted);
}

protocol::Result<ReplayStatus> ReplayProtector::RecordCommitted(
    const protocol::SignedCommand& command) noexcept {
    using protocol::ErrorCode;
    using protocol::MakeError;
    using protocol::Result;

    const auto status = Check(command);
    if (!status) return status;
    if (status.value() == ReplayStatus::kDuplicate) return status;
    auto hash = protocol::CommandHash(command);
    if (!hash) return Result<ReplayStatus>::Failure(hash.error());
    try {
        committed_.insert_or_assign(
            Key{command.epoch_id, command.signer_id},
            State{command.signer_sequence, hash.value()});
    } catch (...) {
        return Result<ReplayStatus>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
    return status;
}

} // namespace mpv2::identity
