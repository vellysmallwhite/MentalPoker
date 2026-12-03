#pragma once

#include "protocol/v2/Command.h"
#include "protocol/v2/Result.h"
#include "protocol/v2/Types.h"

#include <cstdint>
#include <span>
#include <variant>
#include <vector>

namespace mpv2::protocol {

enum class ActionKind : std::uint8_t {
    kFold = 0x01,
    kCheck = 0x02,
    kCall = 0x03,
    kBet = 0x04,
    kRaise = 0x05,
    kAllIn = 0x06,
};

enum class AbortReason : std::uint8_t {
    kShuffleTimeout = 0x01,
    kPrivateDealTimeout = 0x02,
    kFlopRevealTimeout = 0x03,
    kTurnRevealTimeout = 0x04,
    kRiverRevealTimeout = 0x05,
    kShowdownRevealTimeout = 0x06,
    kFatalInvariant = 0x07,
};

struct CardRef {
    DeckId deck_id{};
    DeckPosition deck_position{};
    Hash256 ciphertext_hash{};

    bool operator==(const CardRef&) const = default;
};

struct StartingSeat {
    SeatId seat_id{};
    ChipAmount starting_stack{};

    bool operator==(const StartingSeat&) const = default;
};

struct Payout {
    SeatId seat_id{};
    ChipAmount amount{};

    bool operator==(const Payout&) const = default;
};

struct StartHandPayload {
    std::vector<StartingSeat> participants{};
    SeatId dealer_button{};

    bool operator==(const StartHandPayload&) const = default;
};

struct PlayerActionPayload {
    ActionKind kind{ActionKind::kFold};
    ChipAmount target_street_contribution{};

    bool operator==(const PlayerActionPayload&) const = default;
};

struct TimeoutActionPayload {
    SeatId expected_actor{};
    Height expected_deadline{};

    bool operator==(const TimeoutActionPayload&) const = default;
};

struct ShowdownRevealPayload {
    CardRef first{};
    CardRef second{};

    bool operator==(const ShowdownRevealPayload&) const = default;
};

struct MuckPayload {
    bool operator==(const MuckPayload&) const = default;
};

struct SettlementPayload {
    std::vector<Payout> payouts{};

    bool operator==(const SettlementPayload&) const = default;
};

struct AbortHandPayload {
    AbortReason reason{AbortReason::kShuffleTimeout};
    Height expected_deadline{};

    bool operator==(const AbortHandPayload&) const = default;
};

using DecodedPokerPayload = std::variant<
    StartHandPayload,
    PlayerActionPayload,
    TimeoutActionPayload,
    ShowdownRevealPayload,
    MuckPayload,
    SettlementPayload,
    AbortHandPayload>;

[[nodiscard]] constexpr bool IsKnownActionKind(ActionKind kind) noexcept {
    switch (kind) {
    case ActionKind::kFold:
    case ActionKind::kCheck:
    case ActionKind::kCall:
    case ActionKind::kBet:
    case ActionKind::kRaise:
    case ActionKind::kAllIn:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr bool IsKnownAbortReason(AbortReason reason) noexcept {
    switch (reason) {
    case AbortReason::kShuffleTimeout:
    case AbortReason::kPrivateDealTimeout:
    case AbortReason::kFlopRevealTimeout:
    case AbortReason::kTurnRevealTimeout:
    case AbortReason::kRiverRevealTimeout:
    case AbortReason::kShowdownRevealTimeout:
    case AbortReason::kFatalInvariant:
        return true;
    }
    return false;
}

[[nodiscard]] Result<CanonicalBytes> EncodePokerPayload(
    const DecodedPokerPayload& payload) noexcept;
[[nodiscard]] Result<DecodedPokerPayload> DecodePokerPayload(
    CommandType type,
    std::span<const std::uint8_t> bytes) noexcept;

} // namespace mpv2::protocol
