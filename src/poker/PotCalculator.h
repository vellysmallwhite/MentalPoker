#pragma once

#include "poker/PokerTypes.h"
#include "protocol/v2/Result.h"

#include <vector>

namespace mpv2::poker {

struct UncalledRefund {
    std::optional<protocol::SeatId> seat_id{};
    protocol::ChipAmount amount{};

    bool operator==(const UncalledRefund&) const = default;
};

[[nodiscard]] protocol::Result<UncalledRefund> RefundUncalledBet(
    TableState& state) noexcept;
[[nodiscard]] protocol::Result<std::vector<Pot>> BuildSidePots(
    const TableState& state) noexcept;
[[nodiscard]] protocol::Result<std::vector<protocol::Payout>> ComputePayouts(
    const TableState& state) noexcept;

} // namespace mpv2::poker
