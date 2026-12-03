#pragma once

#include "protocol/v2/Command.h"
#include "protocol/v2/Result.h"

#include <map>

namespace mpv2::identity {

enum class ReplayStatus {
    kAccepted,
    kDuplicate,
};

class ReplayProtector {
public:
    [[nodiscard]] protocol::Result<ReplayStatus> Check(
        const protocol::SignedCommand& command) const noexcept;
    [[nodiscard]] protocol::Result<ReplayStatus> RecordCommitted(
        const protocol::SignedCommand& command) noexcept;

    [[nodiscard]] std::size_t tracked_sequences() const noexcept {
        return committed_.size();
    }

private:
    struct Key {
        protocol::EpochId epoch_id{};
        protocol::ValidatorId signer_id{};
        [[nodiscard]] bool operator<(const Key& other) const noexcept {
            if (epoch_id != other.epoch_id) return epoch_id < other.epoch_id;
            return signer_id < other.signer_id;
        }
    };
    struct State {
        protocol::Sequence last_sequence{};
        protocol::Hash256 command_hash{};
    };

    std::map<Key, State> committed_{};
};

} // namespace mpv2::identity
