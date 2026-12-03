#pragma once

#include "poker/PokerCommand.h"
#include "poker/PokerTypes.h"
#include "protocol/v2/Result.h"

namespace mpv2::poker {

[[nodiscard]] protocol::Result<TableState> CreateInitialTableState(
    const TableInit& init) noexcept;
[[nodiscard]] protocol::Result<void> Validate(
    const TableState& state,
    const PokerCommand& command,
    protocol::Height height) noexcept;
[[nodiscard]] protocol::Result<ApplyResult> Apply(
    const TableState& state,
    const PokerCommand& command,
    protocol::Height height) noexcept;

} // namespace mpv2::poker
