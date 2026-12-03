#pragma once

#include "poker/PokerTypes.h"
#include "protocol/v2/Result.h"

#include <array>
#include <vector>

namespace mpv2::poker {

struct HoleCardAssignment {
    protocol::SeatId seat_id{};
    std::array<protocol::CardRef, 2U> cards{};

    bool operator==(const HoleCardAssignment&) const = default;
};

struct DealLayout {
    std::vector<HoleCardAssignment> hole_cards{};
    std::array<protocol::CardRef, 3U> burn_cards{};
    std::array<protocol::CardRef, 5U> board_cards{};
    protocol::DeckPosition next_position{};

    bool operator==(const DealLayout&) const = default;
};

[[nodiscard]] protocol::Result<DecodedCard> DecodeCardIndex(
    protocol::CardIndex index) noexcept;
[[nodiscard]] protocol::Result<protocol::CardIndex> EncodeCardIndex(
    CardSuit suit,
    std::uint8_t legacy_rank) noexcept;
[[nodiscard]] protocol::Result<void> ValidateFinalizedDeck(
    const protocol::DeckId& deck_id,
    const std::vector<protocol::CardRef>& ordered_refs) noexcept;
[[nodiscard]] protocol::Result<DealLayout> BuildDealLayout(
    const std::vector<protocol::CardRef>& ordered_refs,
    const std::vector<protocol::SeatId>& participating_seats,
    protocol::SeatId dealer_button) noexcept;

} // namespace mpv2::poker
