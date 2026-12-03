#include "poker/StateCodec.h"

#include "poker/BettingRules.h"
#include "poker/CardLayout.h"
#include "protocol/v2/CanonicalDecoder.h"
#include "protocol/v2/CanonicalEncoder.h"
#include "protocol/v2/DomainHash.h"
#include "protocol/v2/Limits.h"

#include <algorithm>
#include <new>

namespace mpv2::poker {
namespace {

using protocol::CanonicalDecoder;
using protocol::CanonicalEncoder;
using protocol::ErrorCode;
using protocol::MakeError;
using protocol::Result;

bool AppendBool(CanonicalEncoder& encoder, bool value) noexcept {
    return encoder.AppendU8(value ? 1U : 0U);
}

bool AppendOptionalSeat(
    CanonicalEncoder& encoder,
    const std::optional<protocol::SeatId>& seat) noexcept {
    return encoder.AppendU8(seat.has_value() ? 1U : 0U) &&
           (!seat.has_value() || encoder.AppendU8(seat->value()));
}

bool AppendCardRef(CanonicalEncoder& encoder, const protocol::CardRef& ref) noexcept {
    return encoder.AppendFixed(ref.deck_id.bytes) &&
           encoder.AppendU8(ref.deck_position.value()) &&
           encoder.AppendFixed(ref.ciphertext_hash.bytes);
}

bool AppendOptionalCardRef(
    CanonicalEncoder& encoder,
    const std::optional<protocol::CardRef>& ref) noexcept {
    return encoder.AppendU8(ref.has_value() ? 1U : 0U) &&
           (!ref.has_value() || AppendCardRef(encoder, ref.value()));
}

bool AppendOptionalCardIndex(
    CanonicalEncoder& encoder,
    const std::optional<protocol::CardIndex>& card) noexcept {
    return encoder.AppendU8(card.has_value() ? 1U : 0U) &&
           (!card.has_value() || encoder.AppendU8(card->value()));
}

bool AppendOptionalHash(
    CanonicalEncoder& encoder,
    const std::optional<protocol::Hash256>& hash) noexcept {
    return encoder.AppendU8(hash.has_value() ? 1U : 0U) &&
           (!hash.has_value() || encoder.AppendFixed(hash->bytes));
}

Result<bool> ReadBool(CanonicalDecoder& decoder) noexcept {
    auto value = decoder.ReadU8();
    if (!value) return Result<bool>::Failure(value.error());
    if (value.value() > 1U) {
        return Result<bool>::Failure(MakeError(ErrorCode::kNonCanonical));
    }
    return Result<bool>::Success(value.value() != 0U);
}

Result<std::optional<protocol::SeatId>> ReadOptionalSeat(
    CanonicalDecoder& decoder) noexcept {
    auto present = ReadBool(decoder);
    if (!present) {
        return Result<std::optional<protocol::SeatId>>::Failure(present.error());
    }
    if (!present.value()) {
        return Result<std::optional<protocol::SeatId>>::Success(std::nullopt);
    }
    auto seat = decoder.ReadU8();
    if (!seat) {
        return Result<std::optional<protocol::SeatId>>::Failure(seat.error());
    }
    return Result<std::optional<protocol::SeatId>>::Success(
        protocol::SeatId{seat.value()});
}

Result<protocol::CardRef> ReadCardRef(CanonicalDecoder& decoder) noexcept {
    auto deck = decoder.ReadFixed(32U);
    if (!deck) return Result<protocol::CardRef>::Failure(deck.error());
    auto position = decoder.ReadU8();
    if (!position) return Result<protocol::CardRef>::Failure(position.error());
    auto hash = decoder.ReadFixed(32U);
    if (!hash) return Result<protocol::CardRef>::Failure(hash.error());
    protocol::CardRef ref{};
    std::copy(deck.value().begin(), deck.value().end(), ref.deck_id.bytes.begin());
    ref.deck_position = protocol::DeckPosition{position.value()};
    std::copy(hash.value().begin(), hash.value().end(), ref.ciphertext_hash.bytes.begin());
    return Result<protocol::CardRef>::Success(ref);
}

Result<std::optional<protocol::CardRef>> ReadOptionalCardRef(
    CanonicalDecoder& decoder) noexcept {
    auto present = ReadBool(decoder);
    if (!present) {
        return Result<std::optional<protocol::CardRef>>::Failure(present.error());
    }
    if (!present.value()) {
        return Result<std::optional<protocol::CardRef>>::Success(std::nullopt);
    }
    auto ref = ReadCardRef(decoder);
    if (!ref) return Result<std::optional<protocol::CardRef>>::Failure(ref.error());
    return Result<std::optional<protocol::CardRef>>::Success(ref.value());
}

Result<std::optional<protocol::CardIndex>> ReadOptionalCardIndex(
    CanonicalDecoder& decoder) noexcept {
    auto present = ReadBool(decoder);
    if (!present) {
        return Result<std::optional<protocol::CardIndex>>::Failure(present.error());
    }
    if (!present.value()) {
        return Result<std::optional<protocol::CardIndex>>::Success(std::nullopt);
    }
    auto value = decoder.ReadU8();
    if (!value) {
        return Result<std::optional<protocol::CardIndex>>::Failure(value.error());
    }
    return Result<std::optional<protocol::CardIndex>>::Success(
        protocol::CardIndex{value.value()});
}

Result<std::optional<protocol::Hash256>> ReadOptionalHash(
    CanonicalDecoder& decoder) noexcept {
    auto present = ReadBool(decoder);
    if (!present) {
        return Result<std::optional<protocol::Hash256>>::Failure(present.error());
    }
    if (!present.value()) {
        return Result<std::optional<protocol::Hash256>>::Success(std::nullopt);
    }
    auto value = decoder.ReadFixed(32U);
    if (!value) {
        return Result<std::optional<protocol::Hash256>>::Failure(value.error());
    }
    protocol::Hash256 hash{};
    std::copy(value.value().begin(), value.value().end(), hash.bytes.begin());
    return Result<std::optional<protocol::Hash256>>::Success(hash);
}

bool KnownShowdownStatus(ShowdownStatus status) noexcept {
    return static_cast<std::uint8_t>(status) <=
           static_cast<std::uint8_t>(ShowdownStatus::kMucked);
}

bool KnownFatalReason(FatalInvariantReason reason) noexcept {
    switch (reason) {
    case FatalInvariantReason::kDuplicateDecodedCard:
    case FatalInvariantReason::kInvalidFinalizedDeck:
    case FatalInvariantReason::kInvalidCryptoArtifact:
        return true;
    }
    return false;
}

Result<std::uint32_t> ReadCount(
    CanonicalDecoder& decoder,
    std::size_t maximum) noexcept {
    auto count = decoder.ReadU32();
    if (!count) return count;
    if (count.value() > maximum) {
        return Result<std::uint32_t>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    return count;
}

template <typename Fixed>
Result<Fixed> ReadFixedBytes(CanonicalDecoder& decoder) noexcept {
    Fixed value{};
    auto bytes = decoder.ReadFixed(value.bytes.size());
    if (!bytes) return Result<Fixed>::Failure(bytes.error());
    std::copy(bytes.value().begin(), bytes.value().end(), value.bytes.begin());
    return Result<Fixed>::Success(value);
}

} // namespace

Result<void> ValidateTableState(const TableState& state) noexcept {
    if (state.protocol_version != protocol::kProtocolVersion ||
        state.epoch_id.value() == 0U || !IsKnownHandPhase(state.phase) ||
        state.seats.size() < protocol::limits::kMinValidators ||
        state.seats.size() > protocol::limits::kMaxValidators ||
        state.rules.small_blind.value() == 0U ||
        state.rules.small_blind.value() >= state.rules.big_blind.value() ||
        state.rules.genesis_button.value() >= state.seats.size() ||
        state.dealer_button.value() >= state.seats.size() ||
        state.rules.action_timeout_blocks.value() == 0U ||
        state.rules.shuffle_timeout_blocks.value() == 0U ||
        state.rules.private_deal_timeout_blocks.value() == 0U ||
        state.rules.public_reveal_timeout_blocks.value() == 0U ||
        state.rules.showdown_choice_timeout_blocks.value() == 0U ||
        state.rules.showdown_reveal_timeout_blocks.value() == 0U) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
    }
    protocol::ChipAmount total{};
    for (std::size_t index = 0; index < state.seats.size(); ++index) {
        const auto& seat = state.seats[index];
        if (seat.seat_id.value() != index ||
            seat.street_contribution.value() > seat.total_contribution.value() ||
            !KnownShowdownStatus(seat.showdown_status)) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (seat.validator_id == state.seats[prior].validator_id) {
                return Result<void>::Failure(MakeError(ErrorCode::kDuplicateValidator));
            }
        }
        auto with_stack = protocol::CheckedAdd(total, seat.stack);
        if (!with_stack) return Result<void>::Failure(with_stack.error());
        auto with_contribution = protocol::CheckedAdd(
            with_stack.value(), seat.total_contribution);
        if (!with_contribution) {
            return Result<void>::Failure(with_contribution.error());
        }
        total = with_contribution.value();
        if (seat.participating && seat.stack.value() == 0U && !seat.all_in &&
            state.phase != HandPhase::kBetweenHands) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
    }
    if (total != state.starting_total_chips) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvariantViolation));
    }
    if (state.phase == HandPhase::kBetweenHands) {
        if (state.small_blind_seat.has_value() || state.big_blind_seat.has_value() ||
            state.current_actor.has_value() || state.current_bet.value() != 0U ||
            state.action_deadline_height.value() != 0U || state.deck_id.has_value() ||
            !state.deck_refs.empty() || !state.burn_refs.empty() ||
            !state.board_refs.empty() || !state.revealed_board.empty() ||
            state.private_receipt_root.has_value() || !state.pots.empty() ||
            state.fatal_invariant.has_value() ||
            state.crypto_deadlines != CryptoDeadlines{}) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        for (const auto& seat : state.seats) {
            if (seat.participating || seat.folded || seat.all_in || seat.mucked ||
                seat.street_contribution.value() != 0U ||
                seat.total_contribution.value() != 0U ||
                seat.showdown_status != ShowdownStatus::kNone) {
                return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
            }
        }
    } else if (state.hand_id.value() == 0U) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
    }
    const auto valid_optional_seat = [&state](const auto& seat) {
        return !seat.has_value() || seat->value() < state.seats.size();
    };
    if (!valid_optional_seat(state.small_blind_seat) ||
        !valid_optional_seat(state.big_blind_seat) ||
        !valid_optional_seat(state.current_actor)) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidSeat));
    }
    if (IsBettingPhase(state.phase) && !state.current_actor.has_value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
    }
    if (state.current_actor.has_value()) {
        const auto* actor = FindSeat(state, state.current_actor.value());
        if (actor == nullptr || !actor->participating || actor->folded ||
            (actor->all_in && state.phase != HandPhase::kShowdown) ||
            state.action_deadline_height.value() == 0U) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
    } else if (state.action_deadline_height.value() != 0U) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
    }
    if (state.deck_refs.empty() != !state.deck_id.has_value() ||
        (!state.deck_refs.empty() &&
         state.deck_refs.size() != protocol::limits::kDeckCards) ||
        state.burn_refs.size() > protocol::limits::kBurnCards ||
        state.board_refs.size() > protocol::limits::kBoardCards ||
        state.revealed_board.size() > protocol::limits::kBoardCards ||
        state.pots.size() > protocol::limits::kMaxPots) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
    }
    if (state.deck_cursor.value() > protocol::limits::kDeckCards) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
    }
    for (std::size_t index = 0; index < state.deck_refs.size(); ++index) {
        const auto& ref = state.deck_refs[index];
        if (ref.deck_id != state.deck_id.value() ||
            ref.deck_position.value() != index) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
        }
    }
    if (state.deck_id.has_value()) {
        auto deck_valid = ValidateFinalizedDeck(
            state.deck_id.value(), state.deck_refs);
        if (!deck_valid) return Result<void>::Failure(deck_valid.error());
    }
    const bool has_layout = !state.burn_refs.empty() || !state.board_refs.empty() ||
                            std::any_of(
                                state.seats.begin(), state.seats.end(),
                                [](const SeatState& seat) {
                                    return seat.hole_card_refs[0].has_value() ||
                                           seat.hole_card_refs[1].has_value();
                                });
    if (has_layout) {
        if (!state.deck_id.has_value() ||
            state.burn_refs.size() != protocol::limits::kBurnCards ||
            state.board_refs.size() != protocol::limits::kBoardCards) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
        }
        std::array<bool, protocol::limits::kDeckCards> used_positions{};
        const auto check_ref = [&state, &used_positions](const protocol::CardRef& ref) {
            const auto position = ref.deck_position.value();
            if (position >= state.deck_refs.size() || used_positions[position] ||
                ref != state.deck_refs[position]) {
                return false;
            }
            used_positions[position] = true;
            return true;
        };
        std::size_t participating = 0U;
        for (const auto& seat : state.seats) {
            if (seat.participating) {
                ++participating;
                if (!seat.hole_card_refs[0].has_value() ||
                    !seat.hole_card_refs[1].has_value() ||
                    !check_ref(seat.hole_card_refs[0].value()) ||
                    !check_ref(seat.hole_card_refs[1].value())) {
                    return Result<void>::Failure(
                        MakeError(ErrorCode::kFsmCardLayoutMismatch));
                }
            } else if (seat.hole_card_refs[0].has_value() ||
                       seat.hole_card_refs[1].has_value()) {
                return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
            }
        }
        for (const auto& ref : state.burn_refs) {
            if (!check_ref(ref)) {
                return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
            }
        }
        for (const auto& ref : state.board_refs) {
            if (!check_ref(ref)) {
                return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
            }
        }
        const auto expected_cursor = participating * protocol::limits::kHoleCardsPerSeat +
                                     protocol::limits::kBurnCards +
                                     protocol::limits::kBoardCards;
        if (state.deck_cursor.value() != expected_cursor) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
        }
    } else {
        if (state.deck_cursor.value() != 0U || !state.revealed_board.empty()) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
        }
    }
    std::array<bool, protocol::limits::kDeckCards> decoded_cards{};
    for (std::size_t index = 0; index < state.revealed_board.size(); ++index) {
        const auto& card = state.revealed_board[index];
        if (card.card_index.value() >= protocol::limits::kDeckCards ||
            index >= state.board_refs.size() ||
            card.card_ref != state.board_refs[index] ||
            decoded_cards[card.card_index.value()]) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmDuplicateCard));
        }
        decoded_cards[card.card_index.value()] = true;
    }
    for (const auto& seat : state.seats) {
        const bool has_first = seat.showdown_cards[0].has_value();
        const bool has_second = seat.showdown_cards[1].has_value();
        if (has_first != has_second ||
            (seat.showdown_status == ShowdownStatus::kRevealed) != has_first ||
            seat.mucked != (seat.showdown_status == ShowdownStatus::kMucked)) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        if (has_first) {
            for (const auto& card : seat.showdown_cards) {
                if (card->value() >= protocol::limits::kDeckCards ||
                    decoded_cards[card->value()]) {
                    return Result<void>::Failure(MakeError(ErrorCode::kFsmDuplicateCard));
                }
                decoded_cards[card->value()] = true;
            }
        }
        if ((seat.showdown_status == ShowdownStatus::kChoicePending ||
             seat.showdown_status == ShowdownStatus::kRevealPending ||
             seat.showdown_status == ShowdownStatus::kRevealed) &&
            (!seat.hole_card_refs[0].has_value() ||
             !seat.hole_card_refs[1].has_value())) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
    }
    for (const auto& pot : state.pots) {
        for (std::size_t index = 0; index < pot.eligible_seats.size(); ++index) {
            const auto seat_id = pot.eligible_seats[index];
            if (seat_id.value() >= state.seats.size() ||
                (index != 0U &&
                 seat_id.value() <= pot.eligible_seats[index - 1U].value())) {
                return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
            }
        }
    }
    for (const auto& pot : state.pots) {
        if (pot.amount.value() == 0U || pot.eligible_seats.empty() ||
            !std::is_sorted(pot.eligible_seats.begin(), pot.eligible_seats.end())) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
    }
    if (state.last_result.has_value()) {
        const auto& result = state.last_result.value();
        if (result.hand_id.value() == 0U ||
            result.payouts.size() != state.seats.size()) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        for (std::size_t index = 0; index < result.payouts.size(); ++index) {
            if (result.payouts[index].seat_id.value() != index) {
                return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
            }
        }
        if (result.kind != HandResultKind::kSettlement &&
            result.kind != HandResultKind::kAbort) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        const bool abort = result.kind == HandResultKind::kAbort;
        if (abort != result.abort_reason.has_value()) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        if (result.abort_reason.has_value() &&
            !protocol::IsKnownAbortReason(result.abort_reason.value())) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
    }
    if (state.fatal_invariant.has_value() &&
        !KnownFatalReason(state.fatal_invariant->reason)) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
    }
    if ((state.phase == HandPhase::kAborting) != state.fatal_invariant.has_value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
    }
    return Result<void>::Success();
}

Result<protocol::CanonicalBytes> EncodeTableState(const TableState& state) noexcept {
    auto valid = ValidateTableState(state);
    if (!valid) return Result<protocol::CanonicalBytes>::Failure(valid.error());
    CanonicalEncoder encoder{protocol::limits::kMaxTableStateBytes};
    bool ok = encoder.AppendU16(state.protocol_version.value()) &&
              encoder.AppendFixed(state.chain_id.bytes) &&
              encoder.AppendU64(state.epoch_id.value()) &&
              encoder.AppendU64(state.hand_id.value()) &&
              encoder.AppendU8(static_cast<std::uint8_t>(state.phase)) &&
              encoder.AppendU64(state.rules.small_blind.value()) &&
              encoder.AppendU64(state.rules.big_blind.value()) &&
              encoder.AppendU8(state.rules.genesis_button.value()) &&
              encoder.AppendU64(state.rules.action_timeout_blocks.value()) &&
              encoder.AppendU64(state.rules.shuffle_timeout_blocks.value()) &&
              encoder.AppendU64(state.rules.private_deal_timeout_blocks.value()) &&
              encoder.AppendU64(state.rules.public_reveal_timeout_blocks.value()) &&
              encoder.AppendU64(state.rules.showdown_choice_timeout_blocks.value()) &&
              encoder.AppendU64(state.rules.showdown_reveal_timeout_blocks.value()) &&
              encoder.AppendU32(static_cast<std::uint32_t>(state.seats.size()));
    for (const auto& seat : state.seats) {
        ok = ok && encoder.AppendU8(seat.seat_id.value()) &&
             encoder.AppendFixed(seat.validator_id.bytes) &&
             encoder.AppendU64(seat.stack.value()) &&
             AppendBool(encoder, seat.sitting_out) &&
             AppendBool(encoder, seat.participating) &&
             AppendBool(encoder, seat.folded) &&
             AppendBool(encoder, seat.all_in) &&
             AppendBool(encoder, seat.mucked) &&
             encoder.AppendU64(seat.street_contribution.value()) &&
             encoder.AppendU64(seat.total_contribution.value()) &&
             AppendBool(encoder, seat.acted_since_full_raise) &&
             AppendBool(encoder, seat.raise_reopened) &&
             encoder.AppendU8(static_cast<std::uint8_t>(seat.showdown_status));
        for (const auto& ref : seat.hole_card_refs) {
            ok = ok && AppendOptionalCardRef(encoder, ref);
        }
        for (const auto& card : seat.showdown_cards) {
            ok = ok && AppendOptionalCardIndex(encoder, card);
        }
    }
    ok = ok && encoder.AppendU8(state.dealer_button.value()) &&
         AppendOptionalSeat(encoder, state.small_blind_seat) &&
         AppendOptionalSeat(encoder, state.big_blind_seat) &&
         AppendOptionalSeat(encoder, state.current_actor) &&
         encoder.AppendU64(state.current_bet.value()) &&
         encoder.AppendU64(state.last_full_raise_size.value()) &&
         encoder.AppendU64(state.action_deadline_height.value()) &&
         encoder.AppendU8(state.deck_id.has_value() ? 1U : 0U);
    if (state.deck_id.has_value()) ok = ok && encoder.AppendFixed(state.deck_id->bytes);
    ok = ok && encoder.AppendU8(state.deck_cursor.value()) &&
         encoder.AppendU32(static_cast<std::uint32_t>(state.deck_refs.size()));
    for (const auto& ref : state.deck_refs) ok = ok && AppendCardRef(encoder, ref);
    ok = ok && encoder.AppendU32(static_cast<std::uint32_t>(state.burn_refs.size()));
    for (const auto& ref : state.burn_refs) ok = ok && AppendCardRef(encoder, ref);
    ok = ok && encoder.AppendU32(static_cast<std::uint32_t>(state.board_refs.size()));
    for (const auto& ref : state.board_refs) ok = ok && AppendCardRef(encoder, ref);
    ok = ok && encoder.AppendU32(static_cast<std::uint32_t>(state.revealed_board.size()));
    for (const auto& card : state.revealed_board) {
        ok = ok && AppendCardRef(encoder, card.card_ref) &&
             encoder.AppendU8(card.card_index.value());
    }
    ok = ok && AppendOptionalHash(encoder, state.private_receipt_root) &&
         encoder.AppendU32(static_cast<std::uint32_t>(state.pots.size()));
    for (const auto& pot : state.pots) {
        ok = ok && encoder.AppendU64(pot.amount.value()) &&
             encoder.AppendU32(static_cast<std::uint32_t>(pot.eligible_seats.size()));
        for (const auto seat : pot.eligible_seats) {
            ok = ok && encoder.AppendU8(seat.value());
        }
    }
    ok = ok && encoder.AppendU64(state.starting_total_chips.value()) &&
         encoder.AppendU8(state.last_result.has_value() ? 1U : 0U);
    if (state.last_result.has_value()) {
        const auto& result = state.last_result.value();
        ok = ok && encoder.AppendU8(static_cast<std::uint8_t>(result.kind)) &&
             encoder.AppendU64(result.hand_id.value()) &&
             encoder.AppendU32(static_cast<std::uint32_t>(result.payouts.size()));
        for (const auto& payout : result.payouts) {
            ok = ok && encoder.AppendU8(payout.seat_id.value()) &&
                 encoder.AppendU64(payout.amount.value());
        }
        ok = ok && encoder.AppendU8(result.abort_reason.has_value() ? 1U : 0U);
        if (result.abort_reason.has_value()) {
            ok = ok && encoder.AppendU8(
                static_cast<std::uint8_t>(result.abort_reason.value()));
        }
    }
    ok = ok && encoder.AppendU64(state.crypto_deadlines.shuffle.value()) &&
         encoder.AppendU64(state.crypto_deadlines.private_deal.value()) &&
         encoder.AppendU64(state.crypto_deadlines.public_reveal.value()) &&
         encoder.AppendU64(state.crypto_deadlines.showdown_choice.value()) &&
         encoder.AppendU64(state.crypto_deadlines.showdown_reveal.value()) &&
         encoder.AppendU8(state.fatal_invariant.has_value() ? 1U : 0U);
    if (state.fatal_invariant.has_value()) {
        ok = ok && encoder.AppendU8(
            static_cast<std::uint8_t>(state.fatal_invariant->reason)) &&
             encoder.AppendFixed(state.fatal_invariant->artifact_hash.bytes);
    }
    if (!ok || !encoder.ok()) {
        return Result<protocol::CanonicalBytes>::Failure(
            encoder.ok() ? MakeError(ErrorCode::kFsmInvalidState) : encoder.error());
    }
    return Result<protocol::CanonicalBytes>::Success(encoder.Take());
}

Result<TableState> DecodeTableState(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() > protocol::limits::kMaxTableStateBytes) {
        return Result<TableState>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    CanonicalDecoder decoder{bytes};
    try {
        TableState state{};
        auto version = decoder.ReadU16();
        auto chain = ReadFixedBytes<protocol::ChainId>(decoder);
        auto epoch = decoder.ReadU64();
        auto hand = decoder.ReadU64();
        auto phase = decoder.ReadU8();
        if (!version) return Result<TableState>::Failure(version.error());
        if (!chain) return Result<TableState>::Failure(chain.error());
        if (!epoch) return Result<TableState>::Failure(epoch.error());
        if (!hand) return Result<TableState>::Failure(hand.error());
        if (!phase) return Result<TableState>::Failure(phase.error());
        state.protocol_version = protocol::ProtocolVersion{version.value()};
        state.chain_id = chain.value();
        state.epoch_id = protocol::EpochId{epoch.value()};
        state.hand_id = protocol::HandId{hand.value()};
        state.phase = static_cast<HandPhase>(phase.value());

        auto small = decoder.ReadU64();
        auto big = decoder.ReadU64();
        auto genesis_button = decoder.ReadU8();
        auto action_timeout = decoder.ReadU64();
        auto shuffle_timeout = decoder.ReadU64();
        auto private_timeout = decoder.ReadU64();
        auto public_timeout = decoder.ReadU64();
        auto choice_timeout = decoder.ReadU64();
        auto showdown_timeout = decoder.ReadU64();
        if (!small) return Result<TableState>::Failure(small.error());
        if (!big) return Result<TableState>::Failure(big.error());
        if (!genesis_button) return Result<TableState>::Failure(genesis_button.error());
        if (!action_timeout) return Result<TableState>::Failure(action_timeout.error());
        if (!shuffle_timeout) return Result<TableState>::Failure(shuffle_timeout.error());
        if (!private_timeout) return Result<TableState>::Failure(private_timeout.error());
        if (!public_timeout) return Result<TableState>::Failure(public_timeout.error());
        if (!choice_timeout) return Result<TableState>::Failure(choice_timeout.error());
        if (!showdown_timeout) return Result<TableState>::Failure(showdown_timeout.error());
        state.rules = TableRules{
            protocol::ChipAmount{small.value()},
            protocol::ChipAmount{big.value()},
            protocol::SeatId{genesis_button.value()},
            protocol::BlockCount{action_timeout.value()},
            protocol::BlockCount{shuffle_timeout.value()},
            protocol::BlockCount{private_timeout.value()},
            protocol::BlockCount{public_timeout.value()},
            protocol::BlockCount{choice_timeout.value()},
            protocol::BlockCount{showdown_timeout.value()},
        };

        auto seat_count = ReadCount(decoder, protocol::limits::kMaxValidators);
        if (!seat_count) return Result<TableState>::Failure(seat_count.error());
        if (seat_count.value() < protocol::limits::kMinValidators) {
            return Result<TableState>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        state.seats.reserve(seat_count.value());
        for (std::uint32_t index = 0; index < seat_count.value(); ++index) {
            SeatState seat{};
            auto seat_id = decoder.ReadU8();
            auto validator = ReadFixedBytes<protocol::ValidatorId>(decoder);
            auto stack = decoder.ReadU64();
            auto sitting_out = ReadBool(decoder);
            auto participating = ReadBool(decoder);
            auto folded = ReadBool(decoder);
            auto all_in = ReadBool(decoder);
            auto mucked = ReadBool(decoder);
            auto street = decoder.ReadU64();
            auto total = decoder.ReadU64();
            auto acted = ReadBool(decoder);
            auto reopened = ReadBool(decoder);
            auto showdown = decoder.ReadU8();
            if (!seat_id) return Result<TableState>::Failure(seat_id.error());
            if (!validator) return Result<TableState>::Failure(validator.error());
            if (!stack) return Result<TableState>::Failure(stack.error());
            if (!sitting_out) return Result<TableState>::Failure(sitting_out.error());
            if (!participating) return Result<TableState>::Failure(participating.error());
            if (!folded) return Result<TableState>::Failure(folded.error());
            if (!all_in) return Result<TableState>::Failure(all_in.error());
            if (!mucked) return Result<TableState>::Failure(mucked.error());
            if (!street) return Result<TableState>::Failure(street.error());
            if (!total) return Result<TableState>::Failure(total.error());
            if (!acted) return Result<TableState>::Failure(acted.error());
            if (!reopened) return Result<TableState>::Failure(reopened.error());
            if (!showdown) return Result<TableState>::Failure(showdown.error());
            seat.seat_id = protocol::SeatId{seat_id.value()};
            seat.validator_id = validator.value();
            seat.stack = protocol::ChipAmount{stack.value()};
            seat.sitting_out = sitting_out.value();
            seat.participating = participating.value();
            seat.folded = folded.value();
            seat.all_in = all_in.value();
            seat.mucked = mucked.value();
            seat.street_contribution = protocol::ChipAmount{street.value()};
            seat.total_contribution = protocol::ChipAmount{total.value()};
            seat.acted_since_full_raise = acted.value();
            seat.raise_reopened = reopened.value();
            seat.showdown_status = static_cast<ShowdownStatus>(showdown.value());
            for (auto& ref : seat.hole_card_refs) {
                auto parsed = ReadOptionalCardRef(decoder);
                if (!parsed) return Result<TableState>::Failure(parsed.error());
                ref = parsed.value();
            }
            for (auto& card : seat.showdown_cards) {
                auto parsed = ReadOptionalCardIndex(decoder);
                if (!parsed) return Result<TableState>::Failure(parsed.error());
                card = parsed.value();
            }
            state.seats.push_back(std::move(seat));
        }

        auto dealer = decoder.ReadU8();
        auto small_seat = ReadOptionalSeat(decoder);
        auto big_seat = ReadOptionalSeat(decoder);
        auto actor = ReadOptionalSeat(decoder);
        auto current_bet = decoder.ReadU64();
        auto last_raise = decoder.ReadU64();
        auto action_deadline = decoder.ReadU64();
        auto has_deck = ReadBool(decoder);
        if (!dealer) return Result<TableState>::Failure(dealer.error());
        if (!small_seat) return Result<TableState>::Failure(small_seat.error());
        if (!big_seat) return Result<TableState>::Failure(big_seat.error());
        if (!actor) return Result<TableState>::Failure(actor.error());
        if (!current_bet) return Result<TableState>::Failure(current_bet.error());
        if (!last_raise) return Result<TableState>::Failure(last_raise.error());
        if (!action_deadline) return Result<TableState>::Failure(action_deadline.error());
        if (!has_deck) return Result<TableState>::Failure(has_deck.error());
        state.dealer_button = protocol::SeatId{dealer.value()};
        state.small_blind_seat = small_seat.value();
        state.big_blind_seat = big_seat.value();
        state.current_actor = actor.value();
        state.current_bet = protocol::ChipAmount{current_bet.value()};
        state.last_full_raise_size = protocol::ChipAmount{last_raise.value()};
        state.action_deadline_height = protocol::Height{action_deadline.value()};
        if (has_deck.value()) {
            auto deck = ReadFixedBytes<protocol::DeckId>(decoder);
            if (!deck) return Result<TableState>::Failure(deck.error());
            state.deck_id = deck.value();
        }
        auto cursor = decoder.ReadU8();
        if (!cursor) return Result<TableState>::Failure(cursor.error());
        state.deck_cursor = protocol::DeckPosition{cursor.value()};

        const auto read_refs = [&decoder](std::size_t maximum)
            -> Result<std::vector<protocol::CardRef>> {
            auto count = ReadCount(decoder, maximum);
            if (!count) return Result<std::vector<protocol::CardRef>>::Failure(count.error());
            std::vector<protocol::CardRef> refs;
            refs.reserve(count.value());
            for (std::uint32_t index = 0; index < count.value(); ++index) {
                auto ref = ReadCardRef(decoder);
                if (!ref) return Result<std::vector<protocol::CardRef>>::Failure(ref.error());
                refs.push_back(ref.value());
            }
            return Result<std::vector<protocol::CardRef>>::Success(std::move(refs));
        };
        auto deck_refs = read_refs(protocol::limits::kDeckCards);
        auto burn_refs = read_refs(protocol::limits::kBurnCards);
        auto board_refs = read_refs(protocol::limits::kBoardCards);
        if (!deck_refs) return Result<TableState>::Failure(deck_refs.error());
        if (!burn_refs) return Result<TableState>::Failure(burn_refs.error());
        if (!board_refs) return Result<TableState>::Failure(board_refs.error());
        state.deck_refs = std::move(deck_refs.value());
        state.burn_refs = std::move(burn_refs.value());
        state.board_refs = std::move(board_refs.value());

        auto revealed_count = ReadCount(decoder, protocol::limits::kBoardCards);
        if (!revealed_count) return Result<TableState>::Failure(revealed_count.error());
        state.revealed_board.reserve(revealed_count.value());
        for (std::uint32_t index = 0; index < revealed_count.value(); ++index) {
            auto ref = ReadCardRef(decoder);
            auto card = decoder.ReadU8();
            if (!ref) return Result<TableState>::Failure(ref.error());
            if (!card) return Result<TableState>::Failure(card.error());
            state.revealed_board.push_back(
                RevealedCard{ref.value(), protocol::CardIndex{card.value()}});
        }
        auto receipt = ReadOptionalHash(decoder);
        if (!receipt) return Result<TableState>::Failure(receipt.error());
        state.private_receipt_root = receipt.value();

        auto pot_count = ReadCount(decoder, protocol::limits::kMaxPots);
        if (!pot_count) return Result<TableState>::Failure(pot_count.error());
        state.pots.reserve(pot_count.value());
        for (std::uint32_t index = 0; index < pot_count.value(); ++index) {
            auto amount = decoder.ReadU64();
            auto eligible_count = ReadCount(decoder, protocol::limits::kMaxValidators);
            if (!amount) return Result<TableState>::Failure(amount.error());
            if (!eligible_count) return Result<TableState>::Failure(eligible_count.error());
            Pot pot{};
            pot.amount = protocol::ChipAmount{amount.value()};
            pot.eligible_seats.reserve(eligible_count.value());
            for (std::uint32_t seat_index = 0;
                 seat_index < eligible_count.value(); ++seat_index) {
                auto seat = decoder.ReadU8();
                if (!seat) return Result<TableState>::Failure(seat.error());
                pot.eligible_seats.push_back(protocol::SeatId{seat.value()});
            }
            state.pots.push_back(std::move(pot));
        }
        auto starting_total = decoder.ReadU64();
        auto has_result = ReadBool(decoder);
        if (!starting_total) return Result<TableState>::Failure(starting_total.error());
        if (!has_result) return Result<TableState>::Failure(has_result.error());
        state.starting_total_chips = protocol::ChipAmount{starting_total.value()};
        if (has_result.value()) {
            HandResult result{};
            auto kind = decoder.ReadU8();
            auto result_hand = decoder.ReadU64();
            auto payout_count = ReadCount(decoder, protocol::limits::kMaxValidators);
            if (!kind) return Result<TableState>::Failure(kind.error());
            if (!result_hand) return Result<TableState>::Failure(result_hand.error());
            if (!payout_count) return Result<TableState>::Failure(payout_count.error());
            result.kind = static_cast<HandResultKind>(kind.value());
            result.hand_id = protocol::HandId{result_hand.value()};
            result.payouts.reserve(payout_count.value());
            for (std::uint32_t index = 0; index < payout_count.value(); ++index) {
                auto seat = decoder.ReadU8();
                auto amount = decoder.ReadU64();
                if (!seat) return Result<TableState>::Failure(seat.error());
                if (!amount) return Result<TableState>::Failure(amount.error());
                result.payouts.push_back(protocol::Payout{
                    protocol::SeatId{seat.value()}, protocol::ChipAmount{amount.value()}});
            }
            auto has_abort = ReadBool(decoder);
            if (!has_abort) return Result<TableState>::Failure(has_abort.error());
            if (has_abort.value()) {
                auto reason = decoder.ReadU8();
                if (!reason) return Result<TableState>::Failure(reason.error());
                result.abort_reason = static_cast<protocol::AbortReason>(reason.value());
            }
            state.last_result = std::move(result);
        }
        auto shuffle_deadline = decoder.ReadU64();
        auto private_deadline = decoder.ReadU64();
        auto public_deadline = decoder.ReadU64();
        auto choice_deadline = decoder.ReadU64();
        auto reveal_deadline = decoder.ReadU64();
        auto has_fatal = ReadBool(decoder);
        if (!shuffle_deadline) return Result<TableState>::Failure(shuffle_deadline.error());
        if (!private_deadline) return Result<TableState>::Failure(private_deadline.error());
        if (!public_deadline) return Result<TableState>::Failure(public_deadline.error());
        if (!choice_deadline) return Result<TableState>::Failure(choice_deadline.error());
        if (!reveal_deadline) return Result<TableState>::Failure(reveal_deadline.error());
        if (!has_fatal) return Result<TableState>::Failure(has_fatal.error());
        state.crypto_deadlines = CryptoDeadlines{
            protocol::Height{shuffle_deadline.value()},
            protocol::Height{private_deadline.value()},
            protocol::Height{public_deadline.value()},
            protocol::Height{choice_deadline.value()},
            protocol::Height{reveal_deadline.value()},
        };
        if (has_fatal.value()) {
            auto reason = decoder.ReadU8();
            auto artifact = ReadFixedBytes<protocol::Hash256>(decoder);
            if (!reason) return Result<TableState>::Failure(reason.error());
            if (!artifact) return Result<TableState>::Failure(artifact.error());
            state.fatal_invariant = FatalInvariant{
                static_cast<FatalInvariantReason>(reason.value()), artifact.value()};
        }
        auto end = decoder.RequireEnd();
        if (!end) return Result<TableState>::Failure(end.error());
        auto valid = ValidateTableState(state);
        if (!valid) return Result<TableState>::Failure(valid.error());
        return Result<TableState>::Success(std::move(state));
    } catch (const std::bad_alloc&) {
        return Result<TableState>::Failure(MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<TableState>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
}

Result<protocol::Hash256> ComputeStateHash(const TableState& state) noexcept {
    auto encoded = EncodeTableState(state);
    if (!encoded) return Result<protocol::Hash256>::Failure(encoded.error());
    return protocol::DomainSeparatedHash(protocol::kStateDomain, encoded.value());
}

} // namespace mpv2::poker
