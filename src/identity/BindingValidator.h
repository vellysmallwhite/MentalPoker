#pragma once

#include "protocol/v2/Command.h"
#include "protocol/v2/EpochConfig.h"
#include "protocol/v2/Result.h"

namespace mpv2::identity {

struct CommandBinding {
    protocol::ChainId chain_id{};
    protocol::EpochId epoch_id{};
    protocol::HandId hand_id{};
    protocol::Height current_height{};
};

[[nodiscard]] protocol::Result<void> VerifyCommand(
    const protocol::SignedCommand& command,
    const protocol::EpochConfig& epoch_config,
    const CommandBinding& binding) noexcept;

} // namespace mpv2::identity
