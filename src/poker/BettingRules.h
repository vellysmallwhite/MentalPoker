#pragma once

#include "poker/PokerTypes.h"
#include "protocol/v2/PokerPayload.h"
#include "protocol/v2/Result.h"

#include <optional>

namespace mpv2::poker {

[[nodiscard]] SeatState* FindSeat(
    TableState& state,
    protocol::SeatId seat_id) noexcept;
[[nodiscard]] const SeatState* FindSeat(
    const TableState& state,
    protocol::SeatId seat_id) noexcept;
[[nodiscard]] std::optional<protocol::SeatId> FindNextActionableSeat(
    const TableState& state,
    protocol::SeatId after) noexcept;
[[nodiscard]] std::size_t CountUnfolded(const TableState& state) noexcept;
[[nodiscard]] std::size_t CountActionable(const TableState& state) noexcept;
[[nodiscard]] bool IsBettingRoundComplete(const TableState& state) noexcept;
[[nodiscard]] protocol::Result<void> ApplyPlayerAction(
    TableState& state,
    protocol::SeatId actor,
    const protocol::PlayerActionPayload& action) noexcept;
[[nodiscard]] protocol::Result<void> SelectNextActor(
    TableState& state,
    protocol::SeatId after,
    protocol::Height height) noexcept;
[[nodiscard]] protocol::Result<void> ResetForPostflopStreet(
    TableState& state,
    protocol::Height height) noexcept;
[[nodiscard]] protocol::Result<void> BeginPreflop(
    TableState& state,
    protocol::Height height) noexcept;

} // namespace mpv2::poker
