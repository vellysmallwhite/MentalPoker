#pragma once

#include "poker/PokerTypes.h"
#include "protocol/v2/Result.h"

#include <span>

namespace mpv2::poker {

[[nodiscard]] protocol::Result<void> ValidateTableState(
    const TableState& state) noexcept;
[[nodiscard]] protocol::Result<protocol::CanonicalBytes> EncodeTableState(
    const TableState& state) noexcept;
[[nodiscard]] protocol::Result<TableState> DecodeTableState(
    std::span<const std::uint8_t> bytes) noexcept;
[[nodiscard]] protocol::Result<protocol::Hash256> ComputeStateHash(
    const TableState& state) noexcept;

} // namespace mpv2::poker
