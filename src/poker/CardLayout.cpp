#include "poker/CardLayout.h"

#include "protocol/v2/Limits.h"

#include <algorithm>
#include <new>

namespace mpv2::poker {
namespace {

std::vector<protocol::SeatId> ClockwiseAfter(
    const std::vector<protocol::SeatId>& seats,
    protocol::SeatId button) {
    std::vector<protocol::SeatId> result;
    result.reserve(seats.size());
    const auto after = std::find_if(
        seats.begin(), seats.end(),
        [button](protocol::SeatId seat) { return seat.value() > button.value(); });
    result.insert(result.end(), after, seats.end());
    result.insert(result.end(), seats.begin(), after);
    return result;
}

} // namespace

protocol::Result<DecodedCard> DecodeCardIndex(protocol::CardIndex index) noexcept {
    if (index.value() >= protocol::limits::kDeckCards) {
        return protocol::Result<DecodedCard>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidPayload));
    }
    const auto suit = static_cast<CardSuit>(index.value() / 13U);
    const auto legacy_rank = static_cast<std::uint8_t>(index.value() % 13U + 1U);
    const auto evaluation_rank =
        static_cast<std::uint8_t>(legacy_rank == 1U ? 14U : legacy_rank);
    return protocol::Result<DecodedCard>::Success(
        DecodedCard{suit, legacy_rank, evaluation_rank});
}

protocol::Result<protocol::CardIndex> EncodeCardIndex(
    CardSuit suit,
    std::uint8_t legacy_rank) noexcept {
    const auto suit_value = static_cast<std::uint8_t>(suit);
    if (suit_value > static_cast<std::uint8_t>(CardSuit::kSpades) ||
        legacy_rank == 0U || legacy_rank > 13U) {
        return protocol::Result<protocol::CardIndex>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidPayload));
    }
    return protocol::Result<protocol::CardIndex>::Success(protocol::CardIndex{
        static_cast<std::uint8_t>(suit_value * 13U + legacy_rank - 1U)});
}

protocol::Result<void> ValidateFinalizedDeck(
    const protocol::DeckId& deck_id,
    const std::vector<protocol::CardRef>& ordered_refs) noexcept {
    if (ordered_refs.size() != protocol::limits::kDeckCards) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmCardLayoutMismatch));
    }
    for (std::size_t index = 0; index < ordered_refs.size(); ++index) {
        const auto& ref = ordered_refs[index];
        if (ref.deck_id != deck_id || ref.deck_position.value() != index) {
            return protocol::Result<void>::Failure(
                protocol::MakeError(protocol::ErrorCode::kFsmCardLayoutMismatch));
        }
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (ref == ordered_refs[prior] ||
                ref.ciphertext_hash == ordered_refs[prior].ciphertext_hash) {
                return protocol::Result<void>::Failure(
                    protocol::MakeError(protocol::ErrorCode::kFsmDuplicateCardRef));
            }
        }
    }
    return protocol::Result<void>::Success();
}

protocol::Result<DealLayout> BuildDealLayout(
    const std::vector<protocol::CardRef>& ordered_refs,
    const std::vector<protocol::SeatId>& participating_seats,
    protocol::SeatId dealer_button) noexcept {
    if (participating_seats.size() < 2U ||
        participating_seats.size() > protocol::limits::kMaxValidators ||
        ordered_refs.size() != protocol::limits::kDeckCards ||
        !std::is_sorted(participating_seats.begin(), participating_seats.end())) {
        return protocol::Result<DealLayout>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmCardLayoutMismatch));
    }
    try {
        DealLayout layout{};
        const auto order = ClockwiseAfter(participating_seats, dealer_button);
        layout.hole_cards.reserve(order.size());
        for (const auto seat : order) {
            layout.hole_cards.push_back(HoleCardAssignment{seat, {}});
        }
        std::size_t cursor = 0U;
        for (std::size_t round = 0; round < 2U; ++round) {
            for (auto& assignment : layout.hole_cards) {
                assignment.cards[round] = ordered_refs[cursor++];
            }
        }
        layout.burn_cards[0] = ordered_refs[cursor++];
        layout.board_cards[0] = ordered_refs[cursor++];
        layout.board_cards[1] = ordered_refs[cursor++];
        layout.board_cards[2] = ordered_refs[cursor++];
        layout.burn_cards[1] = ordered_refs[cursor++];
        layout.board_cards[3] = ordered_refs[cursor++];
        layout.burn_cards[2] = ordered_refs[cursor++];
        layout.board_cards[4] = ordered_refs[cursor++];
        layout.next_position = protocol::DeckPosition{
            static_cast<std::uint8_t>(cursor)};
        return protocol::Result<DealLayout>::Success(std::move(layout));
    } catch (const std::bad_alloc&) {
        return protocol::Result<DealLayout>::Failure(
            protocol::MakeError(protocol::ErrorCode::kAllocationFailure));
    } catch (...) {
        return protocol::Result<DealLayout>::Failure(
            protocol::MakeError(protocol::ErrorCode::kAllocationFailure));
    }
}

} // namespace mpv2::poker
