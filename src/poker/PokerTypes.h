#pragma once

#include "protocol/v2/PokerPayload.h"
#include "protocol/v2/Types.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace mpv2::poker {

enum class HandPhase : std::uint8_t {
    kBetweenHands = 0x00,
    kHandSetup = 0x01,
    kShuffling = 0x02,
    kPrivateDeal = 0x03,
    kPreflop = 0x04,
    kFlopReveal = 0x05,
    kFlop = 0x06,
    kTurnReveal = 0x07,
    kTurn = 0x08,
    kRiverReveal = 0x09,
    kRiver = 0x0A,
    kShowdown = 0x0B,
    kSettlement = 0x0C,
    kAborting = 0x0D,
};

enum class Street : std::uint8_t {
    kPreflop = 0x01,
    kFlop = 0x02,
    kTurn = 0x03,
    kRiver = 0x04,
};

enum class CardSuit : std::uint8_t {
    kHearts = 0x00,
    kDiamonds = 0x01,
    kClubs = 0x02,
    kSpades = 0x03,
};

enum class HandCategory : std::uint8_t {
    kHighCard = 0x00,
    kOnePair = 0x01,
    kTwoPair = 0x02,
    kThreeOfAKind = 0x03,
    kStraight = 0x04,
    kFlush = 0x05,
    kFullHouse = 0x06,
    kFourOfAKind = 0x07,
    kStraightFlush = 0x08,
};

enum class ShowdownStatus : std::uint8_t {
    kNone = 0x00,
    kChoicePending = 0x01,
    kRevealPending = 0x02,
    kRevealed = 0x03,
    kMucked = 0x04,
};

enum class HandResultKind : std::uint8_t {
    kSettlement = 0x01,
    kAbort = 0x02,
};

enum class FatalInvariantReason : std::uint8_t {
    kDuplicateDecodedCard = 0x01,
    kInvalidFinalizedDeck = 0x02,
    kInvalidCryptoArtifact = 0x03,
};

enum class PokerEventType : std::uint8_t {
    kHandStarted = 0x01,
    kPhaseChanged = 0x02,
    kBlindPosted = 0x03,
    kActionApplied = 0x04,
    kActorChanged = 0x05,
    kStreetClosed = 0x06,
    kUncalledRefunded = 0x07,
    kPotsRebuilt = 0x08,
    kCardsAssigned = 0x09,
    kCardsRevealed = 0x0A,
    kPlayerMucked = 0x0B,
    kPotAwarded = 0x0C,
    kHandSettled = 0x0D,
    kFatalInvariant = 0x0E,
    kHandAborted = 0x0F,
};

struct DecodedCard {
    CardSuit suit{CardSuit::kHearts};
    std::uint8_t legacy_rank{1U};
    std::uint8_t evaluation_rank{14U};

    bool operator==(const DecodedCard&) const = default;
};

struct HandValue {
    HandCategory category{HandCategory::kHighCard};
    std::array<std::uint8_t, 5U> tiebreak{};

    [[nodiscard]] constexpr bool operator==(const HandValue& other) const noexcept {
        return category == other.category && tiebreak == other.tiebreak;
    }
    [[nodiscard]] constexpr bool operator>(const HandValue& other) const noexcept {
        if (category != other.category) {
            return static_cast<std::uint8_t>(category) >
                   static_cast<std::uint8_t>(other.category);
        }
        for (std::size_t index = 0; index < tiebreak.size(); ++index) {
            if (tiebreak[index] != other.tiebreak[index]) {
                return tiebreak[index] > other.tiebreak[index];
            }
        }
        return false;
    }
};

struct RevealedCard {
    protocol::CardRef card_ref{};
    protocol::CardIndex card_index{};

    bool operator==(const RevealedCard&) const = default;
};

struct TableRules {
    protocol::ChipAmount small_blind{};
    protocol::ChipAmount big_blind{};
    protocol::SeatId genesis_button{};
    protocol::BlockCount action_timeout_blocks{};
    protocol::BlockCount shuffle_timeout_blocks{};
    protocol::BlockCount private_deal_timeout_blocks{};
    protocol::BlockCount public_reveal_timeout_blocks{};
    protocol::BlockCount showdown_choice_timeout_blocks{};
    protocol::BlockCount showdown_reveal_timeout_blocks{};

    bool operator==(const TableRules&) const = default;
};

struct InitialSeat {
    protocol::SeatId seat_id{};
    protocol::ValidatorId validator_id{};
    protocol::ChipAmount stack{};
    bool sitting_out{false};

    bool operator==(const InitialSeat&) const = default;
};

struct TableInit {
    protocol::ChainId chain_id{};
    protocol::EpochId epoch_id{};
    TableRules rules{};
    std::vector<InitialSeat> seats{};

    bool operator==(const TableInit&) const = default;
};

struct SeatState {
    protocol::SeatId seat_id{};
    protocol::ValidatorId validator_id{};
    protocol::ChipAmount stack{};
    bool sitting_out{false};
    bool participating{false};
    bool folded{false};
    bool all_in{false};
    bool mucked{false};
    protocol::ChipAmount street_contribution{};
    protocol::ChipAmount total_contribution{};
    bool acted_since_full_raise{false};
    bool raise_reopened{false};
    ShowdownStatus showdown_status{ShowdownStatus::kNone};
    std::array<std::optional<protocol::CardRef>, 2U> hole_card_refs{};
    std::array<std::optional<protocol::CardIndex>, 2U> showdown_cards{};

    bool operator==(const SeatState&) const = default;
};

struct Pot {
    protocol::ChipAmount amount{};
    std::vector<protocol::SeatId> eligible_seats{};

    bool operator==(const Pot&) const = default;
};

struct CryptoDeadlines {
    protocol::Height shuffle{};
    protocol::Height private_deal{};
    protocol::Height public_reveal{};
    protocol::Height showdown_choice{};
    protocol::Height showdown_reveal{};

    bool operator==(const CryptoDeadlines&) const = default;
};

struct FatalInvariant {
    FatalInvariantReason reason{FatalInvariantReason::kDuplicateDecodedCard};
    protocol::Hash256 artifact_hash{};

    bool operator==(const FatalInvariant&) const = default;
};

struct HandResult {
    HandResultKind kind{HandResultKind::kSettlement};
    protocol::HandId hand_id{};
    std::vector<protocol::Payout> payouts{};
    std::optional<protocol::AbortReason> abort_reason{};

    bool operator==(const HandResult&) const = default;
};

struct TableState {
    protocol::ProtocolVersion protocol_version{protocol::kProtocolVersion};
    protocol::ChainId chain_id{};
    protocol::EpochId epoch_id{};
    protocol::HandId hand_id{};
    HandPhase phase{HandPhase::kBetweenHands};
    TableRules rules{};
    std::vector<SeatState> seats{};
    protocol::SeatId dealer_button{};
    std::optional<protocol::SeatId> small_blind_seat{};
    std::optional<protocol::SeatId> big_blind_seat{};
    std::optional<protocol::SeatId> current_actor{};
    protocol::ChipAmount current_bet{};
    protocol::ChipAmount last_full_raise_size{};
    protocol::Height action_deadline_height{};
    std::optional<protocol::DeckId> deck_id{};
    protocol::DeckPosition deck_cursor{};
    std::vector<protocol::CardRef> deck_refs{};
    std::vector<protocol::CardRef> burn_refs{};
    std::vector<protocol::CardRef> board_refs{};
    std::vector<RevealedCard> revealed_board{};
    std::optional<protocol::Hash256> private_receipt_root{};
    std::vector<Pot> pots{};
    protocol::ChipAmount starting_total_chips{};
    std::optional<HandResult> last_result{};
    CryptoDeadlines crypto_deadlines{};
    std::optional<FatalInvariant> fatal_invariant{};

    bool operator==(const TableState&) const = default;
};

struct PokerEvent {
    PokerEventType type{PokerEventType::kPhaseChanged};
    HandPhase phase{HandPhase::kBetweenHands};
    std::optional<protocol::SeatId> seat_id{};
    protocol::ChipAmount amount{};

    bool operator==(const PokerEvent&) const = default;
};

struct ApplyResult {
    TableState next_state{};
    std::vector<PokerEvent> events{};
    protocol::Hash256 state_hash{};

    bool operator==(const ApplyResult&) const = default;
};

[[nodiscard]] constexpr bool IsKnownHandPhase(HandPhase phase) noexcept {
    return static_cast<std::uint8_t>(phase) <=
           static_cast<std::uint8_t>(HandPhase::kAborting);
}

[[nodiscard]] constexpr bool IsBettingPhase(HandPhase phase) noexcept {
    return phase == HandPhase::kPreflop || phase == HandPhase::kFlop ||
           phase == HandPhase::kTurn || phase == HandPhase::kRiver;
}

} // namespace mpv2::poker
