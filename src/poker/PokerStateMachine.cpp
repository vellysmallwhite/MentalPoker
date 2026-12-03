#include "poker/PokerStateMachine.h"

#include "poker/BettingRules.h"
#include "poker/CardLayout.h"
#include "poker/PotCalculator.h"
#include "poker/StateCodec.h"
#include "protocol/v2/Limits.h"

#include <algorithm>
#include <limits>
#include <new>
#include <type_traits>

namespace mpv2::poker {
namespace {

using protocol::ErrorCode;
using protocol::MakeError;
using protocol::Result;

struct TransitionResult {
    TableState state{};
    std::vector<PokerEvent> events{};
};

void Emit(
    std::vector<PokerEvent>& events,
    PokerEventType type,
    HandPhase phase,
    std::optional<protocol::SeatId> seat = std::nullopt,
    protocol::ChipAmount amount = {}) {
    events.push_back(PokerEvent{type, phase, seat, amount});
}

Result<void> SetPhase(
    TableState& state,
    HandPhase phase,
    std::vector<PokerEvent>& events) noexcept {
    state.phase = phase;
    try {
        Emit(events, PokerEventType::kPhaseChanged, phase);
        return Result<void>::Success();
    } catch (const std::bad_alloc&) {
        return Result<void>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
}

const SeatState* FindValidatorSeat(
    const TableState& state,
    const protocol::ValidatorId& validator) noexcept {
    const auto found = std::find_if(
        state.seats.begin(), state.seats.end(),
        [&validator](const SeatState& seat) {
            return seat.validator_id == validator;
        });
    return found == state.seats.end() ? nullptr : &*found;
}

std::vector<protocol::SeatId> EligibleSeats(const TableState& state) {
    std::vector<protocol::SeatId> seats;
    seats.reserve(state.seats.size());
    for (const auto& seat : state.seats) {
        if (!seat.sitting_out && seat.stack.value() != 0U) {
            seats.push_back(seat.seat_id);
        }
    }
    return seats;
}

std::optional<protocol::SeatId> NextSeatFromList(
    const std::vector<protocol::SeatId>& seats,
    protocol::SeatId after) noexcept {
    if (seats.empty()) return std::nullopt;
    const auto found = std::find_if(
        seats.begin(), seats.end(),
        [after](protocol::SeatId seat) { return seat.value() > after.value(); });
    return found == seats.end() ? std::optional<protocol::SeatId>{seats.front()}
                                : std::optional<protocol::SeatId>{*found};
}

Result<void> PostBlind(
    TableState& state,
    protocol::SeatId seat_id,
    protocol::ChipAmount blind,
    std::vector<PokerEvent>& events) noexcept {
    auto* seat = FindSeat(state, seat_id);
    if (seat == nullptr || !seat->participating) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidSeat));
    }
    const auto posted = std::min(seat->stack.value(), blind.value());
    auto total = protocol::CheckedAdd(
        seat->total_contribution, protocol::ChipAmount{posted});
    if (!total) return Result<void>::Failure(total.error());
    seat->stack = protocol::ChipAmount{seat->stack.value() - posted};
    seat->street_contribution = protocol::ChipAmount{posted};
    seat->total_contribution = total.value();
    seat->all_in = seat->stack.value() == 0U;
    try {
        Emit(
            events, PokerEventType::kBlindPosted, state.phase, seat_id,
            protocol::ChipAmount{posted});
    } catch (const std::bad_alloc&) {
        return Result<void>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
    return Result<void>::Success();
}

Result<void> HandleStartHand(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    const protocol::StartHandPayload& payload,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kBetweenHands) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    if (FindValidatorSeat(state, command.signer_id) == nullptr) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmUnauthorized));
    }
    if (state.hand_id.value() == std::numeric_limits<std::uint64_t>::max() ||
        command.hand_id.value() != state.hand_id.value() + 1U) {
        return Result<void>::Failure(MakeError(ErrorCode::kHandMismatch));
    }
    const auto eligible = EligibleSeats(state);
    if (eligible.size() < 2U) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInsufficientPlayers));
    }
    std::vector<protocol::StartingSeat> expected;
    expected.reserve(eligible.size());
    for (const auto seat_id : eligible) {
        expected.push_back(protocol::StartingSeat{
            seat_id, state.seats[seat_id.value()].stack});
    }
    if (payload.participants != expected || payload.dealer_button != state.dealer_button ||
        std::find(eligible.begin(), eligible.end(), state.dealer_button) == eligible.end()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidPayload));
    }

    state.hand_id = command.hand_id;
    state.phase = HandPhase::kHandSetup;
    state.last_result.reset();
    state.fatal_invariant.reset();
    state.small_blind_seat.reset();
    state.big_blind_seat.reset();
    state.current_actor.reset();
    state.action_deadline_height = protocol::Height{};
    state.current_bet = state.rules.big_blind;
    state.last_full_raise_size = state.rules.big_blind;
    state.deck_id.reset();
    state.deck_cursor = protocol::DeckPosition{};
    state.deck_refs.clear();
    state.burn_refs.clear();
    state.board_refs.clear();
    state.revealed_board.clear();
    state.private_receipt_root.reset();
    state.pots.clear();
    state.crypto_deadlines = CryptoDeadlines{};
    for (auto& seat : state.seats) {
        seat.participating = std::find(
            eligible.begin(), eligible.end(), seat.seat_id) != eligible.end();
        seat.folded = false;
        seat.all_in = false;
        seat.mucked = false;
        seat.street_contribution = protocol::ChipAmount{};
        seat.total_contribution = protocol::ChipAmount{};
        seat.acted_since_full_raise = false;
        seat.raise_reopened = false;
        seat.showdown_status = ShowdownStatus::kNone;
        seat.hole_card_refs = {};
        seat.showdown_cards = {};
    }

    protocol::SeatId small_blind{};
    protocol::SeatId big_blind{};
    if (eligible.size() == 2U) {
        small_blind = state.dealer_button;
        big_blind = NextSeatFromList(eligible, small_blind).value();
    } else {
        small_blind = NextSeatFromList(eligible, state.dealer_button).value();
        big_blind = NextSeatFromList(eligible, small_blind).value();
    }
    state.small_blind_seat = small_blind;
    state.big_blind_seat = big_blind;
    auto post_small = PostBlind(state, small_blind, state.rules.small_blind, events);
    if (!post_small) return post_small;
    auto post_big = PostBlind(state, big_blind, state.rules.big_blind, events);
    if (!post_big) return post_big;
    auto shuffle_deadline = protocol::CheckedAdd(
        height, state.rules.shuffle_timeout_blocks);
    if (!shuffle_deadline) return Result<void>::Failure(shuffle_deadline.error());
    state.crypto_deadlines.shuffle = shuffle_deadline.value();
    auto phase = SetPhase(state, HandPhase::kShuffling, events);
    if (!phase) return phase;
    Emit(events, PokerEventType::kHandStarted, state.phase);
    return Result<void>::Success();
}

Result<void> RefreshPots(
    TableState& state,
    std::vector<PokerEvent>& events) {
    auto refund = RefundUncalledBet(state);
    if (!refund) return Result<void>::Failure(refund.error());
    if (refund.value().seat_id.has_value()) {
        Emit(
            events, PokerEventType::kUncalledRefunded, state.phase,
            refund.value().seat_id, refund.value().amount);
    }
    auto pots = BuildSidePots(state);
    if (!pots) return Result<void>::Failure(pots.error());
    state.pots = std::move(pots.value());
    Emit(events, PokerEventType::kPotsRebuilt, state.phase);
    return Result<void>::Success();
}

std::optional<protocol::SeatId> NextShowdownChoice(
    const TableState& state,
    protocol::SeatId after) noexcept {
    for (std::size_t offset = 1U; offset <= state.seats.size(); ++offset) {
        const auto index = (static_cast<std::size_t>(after.value()) + offset) %
                           state.seats.size();
        if (state.seats[index].showdown_status == ShowdownStatus::kChoicePending) {
            return state.seats[index].seat_id;
        }
    }
    return std::nullopt;
}

std::size_t CountPotEligibleSeats(const TableState& state) noexcept {
    return static_cast<std::size_t>(std::count_if(
        state.seats.begin(), state.seats.end(),
        [](const SeatState& seat) {
            return seat.participating && !seat.folded && !seat.mucked;
        }));
}

Result<void> EnterShowdown(
    TableState& state,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    auto phase = SetPhase(state, HandPhase::kShowdown, events);
    if (!phase) return phase;
    for (auto& seat : state.seats) {
        seat.street_contribution = protocol::ChipAmount{};
        seat.acted_since_full_raise = false;
        seat.raise_reopened = false;
        seat.showdown_status =
            seat.participating && !seat.folded && !seat.mucked
                ? ShowdownStatus::kChoicePending
                : ShowdownStatus::kNone;
    }
    state.current_bet = protocol::ChipAmount{};
    state.last_full_raise_size = state.rules.big_blind;
    if (CountPotEligibleSeats(state) <= 1U) {
        state.current_actor.reset();
        state.action_deadline_height = protocol::Height{};
        return SetPhase(state, HandPhase::kSettlement, events);
    }
    const auto actor = NextShowdownChoice(state, state.dealer_button);
    if (!actor.has_value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvariantViolation));
    }
    auto deadline = protocol::CheckedAdd(
        height, state.rules.showdown_choice_timeout_blocks);
    if (!deadline) return Result<void>::Failure(deadline.error());
    state.current_actor = actor;
    state.action_deadline_height = deadline.value();
    state.crypto_deadlines.showdown_choice = deadline.value();
    Emit(events, PokerEventType::kActorChanged, state.phase, actor);
    return Result<void>::Success();
}

Result<void> EnterPublicReveal(
    TableState& state,
    HandPhase phase,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    state.current_actor.reset();
    state.action_deadline_height = protocol::Height{};
    auto deadline = protocol::CheckedAdd(
        height, state.rules.public_reveal_timeout_blocks);
    if (!deadline) return Result<void>::Failure(deadline.error());
    state.crypto_deadlines.public_reveal = deadline.value();
    return SetPhase(state, phase, events);
}

Result<void> CloseBettingStreet(
    TableState& state,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    auto pots = RefreshPots(state, events);
    if (!pots) return pots;
    Emit(events, PokerEventType::kStreetClosed, state.phase);
    state.current_actor.reset();
    state.action_deadline_height = protocol::Height{};
    if (CountUnfolded(state) <= 1U) {
        return SetPhase(state, HandPhase::kSettlement, events);
    }
    switch (state.phase) {
    case HandPhase::kPreflop:
        return EnterPublicReveal(state, HandPhase::kFlopReveal, height, events);
    case HandPhase::kFlop:
        return EnterPublicReveal(state, HandPhase::kTurnReveal, height, events);
    case HandPhase::kTurn:
        return EnterPublicReveal(state, HandPhase::kRiverReveal, height, events);
    case HandPhase::kRiver:
        return EnterShowdown(state, height, events);
    default:
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
}

Result<void> HandlePlayerAction(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    const protocol::PlayerActionPayload& payload,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (!IsBettingPhase(state.phase)) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    const auto* signer = FindValidatorSeat(state, command.signer_id);
    if (signer == nullptr || !state.current_actor.has_value() ||
        signer->seat_id != state.current_actor.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmNotCurrentActor));
    }
    if (height.value() > state.action_deadline_height.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmActionExpired));
    }
    const auto actor = signer->seat_id;
    auto applied = ApplyPlayerAction(state, actor, payload);
    if (!applied) return applied;
    Emit(events, PokerEventType::kActionApplied, state.phase, actor);
    if (IsBettingRoundComplete(state)) {
        return CloseBettingStreet(state, height, events);
    }
    auto next = SelectNextActor(state, actor, height);
    if (!next) return next;
    Emit(events, PokerEventType::kActorChanged, state.phase, state.current_actor);
    return Result<void>::Success();
}

Result<void> AdvanceShowdownChoice(
    TableState& state,
    protocol::SeatId after,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (CountPotEligibleSeats(state) <= 1U) {
        state.current_actor.reset();
        state.action_deadline_height = protocol::Height{};
        state.crypto_deadlines.showdown_choice = protocol::Height{};
        return SetPhase(state, HandPhase::kSettlement, events);
    }
    const auto next = NextShowdownChoice(state, after);
    if (next.has_value()) {
        auto deadline = protocol::CheckedAdd(
            height, state.rules.showdown_choice_timeout_blocks);
        if (!deadline) return Result<void>::Failure(deadline.error());
        state.current_actor = next;
        state.action_deadline_height = deadline.value();
        state.crypto_deadlines.showdown_choice = deadline.value();
        Emit(events, PokerEventType::kActorChanged, state.phase, next);
        return Result<void>::Success();
    }
    state.current_actor.reset();
    state.action_deadline_height = protocol::Height{};
    state.crypto_deadlines.showdown_choice = protocol::Height{};
    const bool pending_reveal = std::any_of(
        state.seats.begin(), state.seats.end(),
        [](const SeatState& seat) {
            return seat.showdown_status == ShowdownStatus::kRevealPending;
        });
    if (!pending_reveal) {
        return SetPhase(state, HandPhase::kSettlement, events);
    }
    auto deadline = protocol::CheckedAdd(
        height, state.rules.showdown_reveal_timeout_blocks);
    if (!deadline) return Result<void>::Failure(deadline.error());
    state.crypto_deadlines.showdown_reveal = deadline.value();
    return Result<void>::Success();
}

Result<void> HandleShowdownRevealChoice(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    const protocol::ShowdownRevealPayload& payload,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kShowdown || !state.current_actor.has_value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    if (height.value() > state.action_deadline_height.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmActionExpired));
    }
    const auto* signer = FindValidatorSeat(state, command.signer_id);
    if (signer == nullptr || signer->seat_id != state.current_actor.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmNotCurrentActor));
    }
    auto* seat = FindSeat(state, signer->seat_id);
    if (seat == nullptr || seat->showdown_status != ShowdownStatus::kChoicePending ||
        !seat->hole_card_refs[0].has_value() || !seat->hole_card_refs[1].has_value() ||
        payload.first != seat->hole_card_refs[0].value() ||
        payload.second != seat->hole_card_refs[1].value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmRevealUnauthorized));
    }
    seat->showdown_status = ShowdownStatus::kRevealPending;
    return AdvanceShowdownChoice(state, seat->seat_id, height, events);
}

Result<void> HandleMuck(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kShowdown || !state.current_actor.has_value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    if (height.value() > state.action_deadline_height.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmActionExpired));
    }
    const auto* signer = FindValidatorSeat(state, command.signer_id);
    if (signer == nullptr || signer->seat_id != state.current_actor.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmNotCurrentActor));
    }
    auto* seat = FindSeat(state, signer->seat_id);
    if (seat == nullptr || seat->showdown_status != ShowdownStatus::kChoicePending) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidAction));
    }
    seat->mucked = true;
    seat->showdown_status = ShowdownStatus::kMucked;
    auto pots = BuildSidePots(state);
    if (!pots) return Result<void>::Failure(pots.error());
    state.pots = std::move(pots.value());
    Emit(events, PokerEventType::kPlayerMucked, state.phase, seat->seat_id);
    return AdvanceShowdownChoice(state, seat->seat_id, height, events);
}

Result<void> HandleTimeout(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    const protocol::TimeoutActionPayload& payload,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (FindValidatorSeat(state, command.signer_id) == nullptr) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmUnauthorized));
    }
    if (!state.current_actor.has_value() ||
        payload.expected_actor != state.current_actor.value() ||
        payload.expected_deadline != state.action_deadline_height) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidPayload));
    }
    if (height.value() <= state.action_deadline_height.value()) {
        return Result<void>::Failure(
            MakeError(ErrorCode::kFsmTimeoutNotReached, true));
    }
    if (IsBettingPhase(state.phase)) {
        const auto* actor = FindSeat(state, state.current_actor.value());
        if (actor == nullptr) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        const auto call_needed =
            state.current_bet.value() - actor->street_contribution.value();
        protocol::PlayerActionPayload derived{
            call_needed == 0U ? protocol::ActionKind::kCheck
                              : protocol::ActionKind::kFold,
            actor->street_contribution,
        };
        const auto actor_id = actor->seat_id;
        auto applied = ApplyPlayerAction(state, actor_id, derived);
        if (!applied) return applied;
        Emit(events, PokerEventType::kActionApplied, state.phase, actor_id);
        if (IsBettingRoundComplete(state)) {
            return CloseBettingStreet(state, height, events);
        }
        auto next = SelectNextActor(state, actor_id, height);
        if (!next) return next;
        Emit(events, PokerEventType::kActorChanged, state.phase, state.current_actor);
        return Result<void>::Success();
    }
    if (state.phase == HandPhase::kShowdown) {
        auto* actor = FindSeat(state, state.current_actor.value());
        if (actor == nullptr || actor->showdown_status != ShowdownStatus::kChoicePending) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidState));
        }
        actor->mucked = true;
        actor->showdown_status = ShowdownStatus::kMucked;
        auto pots = BuildSidePots(state);
        if (!pots) return Result<void>::Failure(pots.error());
        state.pots = std::move(pots.value());
        Emit(events, PokerEventType::kPlayerMucked, state.phase, actor->seat_id);
        return AdvanceShowdownChoice(state, actor->seat_id, height, events);
    }
    return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
}

bool HasDecodedCard(const TableState& state, protocol::CardIndex card) noexcept {
    for (const auto& board : state.revealed_board) {
        if (board.card_index == card) return true;
    }
    for (const auto& seat : state.seats) {
        for (const auto& hole : seat.showdown_cards) {
            if (hole.has_value() && hole.value() == card) return true;
        }
    }
    return false;
}

Result<void> MarkFatalInvariant(
    TableState& state,
    FatalInvariantReason reason,
    const protocol::Hash256& artifact,
    std::vector<PokerEvent>& events) {
    state.fatal_invariant = FatalInvariant{reason, artifact};
    state.current_actor.reset();
    state.action_deadline_height = protocol::Height{};
    auto phase = SetPhase(state, HandPhase::kAborting, events);
    if (!phase) return phase;
    Emit(events, PokerEventType::kFatalInvariant, state.phase);
    return Result<void>::Success();
}

Result<void> HandleDeckFinalized(
    TableState& state,
    const DeckFinalized& event,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kShuffling || state.deck_id.has_value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    auto valid = ValidateFinalizedDeck(event.deck_id, event.ordered_refs);
    if (!valid) return valid;
    state.deck_id = event.deck_id;
    state.deck_refs = event.ordered_refs;
    state.crypto_deadlines.shuffle = protocol::Height{};
    Emit(events, PokerEventType::kCardsAssigned, state.phase);
    return Result<void>::Success();
}

Result<void> HandleDealCommitted(
    TableState& state,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kShuffling || !state.deck_id.has_value() ||
        !state.board_refs.empty()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    std::vector<protocol::SeatId> participants;
    for (const auto& seat : state.seats) {
        if (seat.participating) participants.push_back(seat.seat_id);
    }
    auto layout = BuildDealLayout(
        state.deck_refs, participants, state.dealer_button);
    if (!layout) return Result<void>::Failure(layout.error());
    for (const auto& assignment : layout.value().hole_cards) {
        auto* seat = FindSeat(state, assignment.seat_id);
        if (seat == nullptr) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidSeat));
        }
        seat->hole_card_refs[0] = assignment.cards[0];
        seat->hole_card_refs[1] = assignment.cards[1];
    }
    state.burn_refs.assign(
        layout.value().burn_cards.begin(), layout.value().burn_cards.end());
    state.board_refs.assign(
        layout.value().board_cards.begin(), layout.value().board_cards.end());
    state.deck_cursor = layout.value().next_position;
    auto deadline = protocol::CheckedAdd(
        height, state.rules.private_deal_timeout_blocks);
    if (!deadline) return Result<void>::Failure(deadline.error());
    state.crypto_deadlines.private_deal = deadline.value();
    auto phase = SetPhase(state, HandPhase::kPrivateDeal, events);
    if (!phase) return phase;
    Emit(events, PokerEventType::kCardsAssigned, state.phase);
    return Result<void>::Success();
}

Result<void> HandlePrivateDealReady(
    TableState& state,
    const PrivateDealReady& event,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kPrivateDeal || state.board_refs.size() != 5U) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    state.private_receipt_root = event.receipt_root;
    state.crypto_deadlines.private_deal = protocol::Height{};
    auto phase = SetPhase(state, HandPhase::kPreflop, events);
    if (!phase) return phase;
    auto begin = BeginPreflop(state, height);
    if (!begin) return begin;
    if (IsBettingRoundComplete(state)) {
        return CloseBettingStreet(state, height, events);
    }
    Emit(events, PokerEventType::kActorChanged, state.phase, state.current_actor);
    return Result<void>::Success();
}

Result<void> HandlePublicCardsRecovered(
    TableState& state,
    const PublicCardsRecovered& event,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    std::size_t offset = 0U;
    std::size_t count = 0U;
    HandPhase betting_phase = HandPhase::kFlop;
    switch (state.phase) {
    case HandPhase::kFlopReveal:
        offset = 0U;
        count = 3U;
        betting_phase = HandPhase::kFlop;
        break;
    case HandPhase::kTurnReveal:
        offset = 3U;
        count = 1U;
        betting_phase = HandPhase::kTurn;
        break;
    case HandPhase::kRiverReveal:
        offset = 4U;
        count = 1U;
        betting_phase = HandPhase::kRiver;
        break;
    default:
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    if (event.cards.size() != count || state.board_refs.size() != 5U) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
    }
    for (std::size_t index = 0; index < count; ++index) {
        if (event.cards[index].card_ref != state.board_refs[offset + index]) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmCardLayoutMismatch));
        }
        if (event.cards[index].card_index.value() >= protocol::limits::kDeckCards) {
            return MarkFatalInvariant(
                state, FatalInvariantReason::kInvalidCryptoArtifact,
                event.artifact_hash, events);
        }
        if (HasDecodedCard(state, event.cards[index].card_index)) {
            return MarkFatalInvariant(
                state, FatalInvariantReason::kDuplicateDecodedCard,
                event.artifact_hash, events);
        }
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (event.cards[index].card_index == event.cards[prior].card_index) {
                return MarkFatalInvariant(
                    state, FatalInvariantReason::kDuplicateDecodedCard,
                    event.artifact_hash, events);
            }
        }
    }
    state.revealed_board.insert(
        state.revealed_board.end(), event.cards.begin(), event.cards.end());
    state.crypto_deadlines.public_reveal = protocol::Height{};
    Emit(events, PokerEventType::kCardsRevealed, state.phase);
    if (betting_phase == HandPhase::kRiver && CountActionable(state) <= 1U) {
        return EnterShowdown(state, height, events);
    }
    if (CountActionable(state) <= 1U) {
        const auto next_reveal = betting_phase == HandPhase::kFlop
                                     ? HandPhase::kTurnReveal
                                     : HandPhase::kRiverReveal;
        return EnterPublicReveal(state, next_reveal, height, events);
    }
    auto phase = SetPhase(state, betting_phase, events);
    if (!phase) return phase;
    auto reset = ResetForPostflopStreet(state, height);
    if (!reset) return reset;
    Emit(events, PokerEventType::kActorChanged, state.phase, state.current_actor);
    return Result<void>::Success();
}

Result<void> HandleShowdownCardsRecovered(
    TableState& state,
    const ShowdownCardsRecovered& event,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kShowdown) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    auto* seat = FindSeat(state, event.seat_id);
    if (seat == nullptr || seat->showdown_status != ShowdownStatus::kRevealPending ||
        !seat->hole_card_refs[0].has_value() || !seat->hole_card_refs[1].has_value() ||
        event.cards[0].card_ref != seat->hole_card_refs[0].value() ||
        event.cards[1].card_ref != seat->hole_card_refs[1].value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmRevealUnauthorized));
    }
    if (event.cards[0].card_index.value() >= protocol::limits::kDeckCards ||
        event.cards[1].card_index.value() >= protocol::limits::kDeckCards) {
        return MarkFatalInvariant(
            state, FatalInvariantReason::kInvalidCryptoArtifact,
            event.artifact_hash, events);
    }
    if (event.cards[0].card_index == event.cards[1].card_index ||
        HasDecodedCard(state, event.cards[0].card_index) ||
        HasDecodedCard(state, event.cards[1].card_index)) {
        return MarkFatalInvariant(
            state, FatalInvariantReason::kDuplicateDecodedCard,
            event.artifact_hash, events);
    }
    seat->showdown_cards[0] = event.cards[0].card_index;
    seat->showdown_cards[1] = event.cards[1].card_index;
    seat->showdown_status = ShowdownStatus::kRevealed;
    Emit(events, PokerEventType::kCardsRevealed, state.phase, seat->seat_id);
    const bool pending = std::any_of(
        state.seats.begin(), state.seats.end(),
        [](const SeatState& candidate) {
            return candidate.showdown_status == ShowdownStatus::kChoicePending ||
                   candidate.showdown_status == ShowdownStatus::kRevealPending;
        });
    if (!pending) {
        state.crypto_deadlines.showdown_reveal = protocol::Height{};
        return SetPhase(state, HandPhase::kSettlement, events);
    }
    return Result<void>::Success();
}

protocol::Height AbortDeadline(
    const TableState& state,
    protocol::AbortReason reason) noexcept {
    switch (reason) {
    case protocol::AbortReason::kShuffleTimeout:
        return state.phase == HandPhase::kShuffling
                   ? state.crypto_deadlines.shuffle : protocol::Height{};
    case protocol::AbortReason::kPrivateDealTimeout:
        return state.phase == HandPhase::kPrivateDeal
                   ? state.crypto_deadlines.private_deal : protocol::Height{};
    case protocol::AbortReason::kFlopRevealTimeout:
        return state.phase == HandPhase::kFlopReveal
                   ? state.crypto_deadlines.public_reveal : protocol::Height{};
    case protocol::AbortReason::kTurnRevealTimeout:
        return state.phase == HandPhase::kTurnReveal
                   ? state.crypto_deadlines.public_reveal : protocol::Height{};
    case protocol::AbortReason::kRiverRevealTimeout:
        return state.phase == HandPhase::kRiverReveal
                   ? state.crypto_deadlines.public_reveal : protocol::Height{};
    case protocol::AbortReason::kShowdownRevealTimeout:
        return state.phase == HandPhase::kShowdown
                   ? state.crypto_deadlines.showdown_reveal : protocol::Height{};
    case protocol::AbortReason::kFatalInvariant:
        return protocol::Height{};
    }
    return protocol::Height{};
}

void ResetCompletedHandFields(TableState& state) noexcept {
    const auto eligible = EligibleSeats(state);
    const auto next_button = NextSeatFromList(eligible, state.dealer_button);
    if (next_button.has_value()) state.dealer_button = next_button.value();
    state.phase = HandPhase::kBetweenHands;
    state.small_blind_seat.reset();
    state.big_blind_seat.reset();
    state.current_actor.reset();
    state.current_bet = protocol::ChipAmount{};
    state.last_full_raise_size = state.rules.big_blind;
    state.action_deadline_height = protocol::Height{};
    state.deck_id.reset();
    state.deck_cursor = protocol::DeckPosition{};
    state.deck_refs.clear();
    state.burn_refs.clear();
    state.board_refs.clear();
    state.revealed_board.clear();
    state.private_receipt_root.reset();
    state.pots.clear();
    state.crypto_deadlines = CryptoDeadlines{};
    state.fatal_invariant.reset();
    for (auto& seat : state.seats) {
        seat.participating = false;
        seat.folded = false;
        seat.all_in = false;
        seat.mucked = false;
        seat.street_contribution = protocol::ChipAmount{};
        seat.total_contribution = protocol::ChipAmount{};
        seat.acted_since_full_raise = false;
        seat.raise_reopened = false;
        seat.showdown_status = ShowdownStatus::kNone;
        seat.hole_card_refs = {};
        seat.showdown_cards = {};
    }
}

Result<void> HandleSettlement(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    const protocol::SettlementPayload& payload,
    std::vector<PokerEvent>& events) {
    if (state.phase != HandPhase::kSettlement) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
    }
    if (FindValidatorSeat(state, command.signer_id) == nullptr) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmUnauthorized));
    }
    auto payouts = ComputePayouts(state);
    if (!payouts) return Result<void>::Failure(payouts.error());
    if (payload.payouts != payouts.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmSettlementMismatch));
    }
    for (const auto& payout : payouts.value()) {
        auto* seat = FindSeat(state, payout.seat_id);
        if (seat == nullptr) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidSeat));
        }
        auto stack = protocol::CheckedAdd(seat->stack, payout.amount);
        if (!stack) return Result<void>::Failure(stack.error());
        seat->stack = stack.value();
        if (payout.amount.value() != 0U) {
            Emit(
                events, PokerEventType::kPotAwarded, state.phase,
                payout.seat_id, payout.amount);
        }
    }
    state.last_result = HandResult{
        HandResultKind::kSettlement, state.hand_id, payouts.value(), std::nullopt};
    ResetCompletedHandFields(state);
    Emit(events, PokerEventType::kHandSettled, state.phase);
    return Result<void>::Success();
}

Result<void> HandleAbort(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    const protocol::AbortHandPayload& payload,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (FindValidatorSeat(state, command.signer_id) == nullptr) {
        return Result<void>::Failure(MakeError(ErrorCode::kFsmUnauthorized));
    }
    const bool fatal = payload.reason == protocol::AbortReason::kFatalInvariant;
    if (fatal) {
        if (state.phase != HandPhase::kAborting ||
            !state.fatal_invariant.has_value() ||
            payload.expected_deadline.value() != 0U) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmAbortNotAllowed));
        }
    } else {
        const auto deadline = AbortDeadline(state, payload.reason);
        if (deadline.value() == 0U || deadline != payload.expected_deadline ||
            height.value() <= deadline.value()) {
            return Result<void>::Failure(MakeError(ErrorCode::kFsmAbortNotAllowed));
        }
    }
    std::vector<protocol::Payout> refunds;
    refunds.reserve(state.seats.size());
    for (auto& seat : state.seats) {
        const auto refund = seat.total_contribution;
        auto stack = protocol::CheckedAdd(seat.stack, refund);
        if (!stack) return Result<void>::Failure(stack.error());
        seat.stack = stack.value();
        refunds.push_back(protocol::Payout{seat.seat_id, refund});
    }
    state.last_result = HandResult{
        HandResultKind::kAbort, state.hand_id, std::move(refunds), payload.reason};
    ResetCompletedHandFields(state);
    Emit(events, PokerEventType::kHandAborted, state.phase);
    return Result<void>::Success();
}

Result<void> HandleSignedCommand(
    TableState& state,
    const DecodedSignedPokerCommand& command,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    const bool start = std::holds_alternative<protocol::StartHandPayload>(
        command.payload);
    if (!start && command.hand_id != state.hand_id) {
        return Result<void>::Failure(MakeError(ErrorCode::kHandMismatch));
    }
    return std::visit(
        [&](const auto& payload) -> Result<void> {
            using T = std::decay_t<decltype(payload)>;
            if constexpr (std::is_same_v<T, protocol::StartHandPayload>) {
                return HandleStartHand(state, command, payload, height, events);
            } else if constexpr (std::is_same_v<T, protocol::PlayerActionPayload>) {
                return HandlePlayerAction(state, command, payload, height, events);
            } else if constexpr (std::is_same_v<T, protocol::TimeoutActionPayload>) {
                return HandleTimeout(state, command, payload, height, events);
            } else if constexpr (std::is_same_v<T, protocol::ShowdownRevealPayload>) {
                return HandleShowdownRevealChoice(
                    state, command, payload, height, events);
            } else if constexpr (std::is_same_v<T, protocol::MuckPayload>) {
                return HandleMuck(state, command, height, events);
            } else if constexpr (std::is_same_v<T, protocol::SettlementPayload>) {
                return HandleSettlement(state, command, payload, events);
            } else if constexpr (std::is_same_v<T, protocol::AbortHandPayload>) {
                return HandleAbort(state, command, payload, height, events);
            }
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidPayload));
        },
        command.payload);
}

Result<void> HandleVerifiedEvent(
    TableState& state,
    const VerifiedPokerEvent& event,
    protocol::Height height,
    std::vector<PokerEvent>& events) {
    if (event.hand_id != state.hand_id || event.hand_id.value() == 0U) {
        return Result<void>::Failure(MakeError(ErrorCode::kHandMismatch));
    }
    return std::visit(
        [&](const auto& body) -> Result<void> {
            using T = std::decay_t<decltype(body)>;
            if constexpr (std::is_same_v<T, DeckFinalized>) {
                return HandleDeckFinalized(state, body, events);
            } else if constexpr (std::is_same_v<T, DealCommitted>) {
                return HandleDealCommitted(state, height, events);
            } else if constexpr (std::is_same_v<T, PrivateDealReady>) {
                return HandlePrivateDealReady(state, body, height, events);
            } else if constexpr (std::is_same_v<T, PublicCardsRecovered>) {
                return HandlePublicCardsRecovered(state, body, height, events);
            } else if constexpr (std::is_same_v<T, ShowdownCardsRecovered>) {
                return HandleShowdownCardsRecovered(state, body, events);
            } else if constexpr (std::is_same_v<T, FatalCryptoInvariant>) {
                if (state.phase == HandPhase::kBetweenHands ||
                    state.phase == HandPhase::kSettlement) {
                    return Result<void>::Failure(MakeError(ErrorCode::kFsmWrongPhase));
                }
                return MarkFatalInvariant(
                    state, body.reason, body.artifact_hash, events);
            }
            return Result<void>::Failure(MakeError(ErrorCode::kFsmInvalidPayload));
        },
        event.body);
}

Result<TransitionResult> EvaluateTransition(
    const TableState& input,
    const PokerCommand& command,
    protocol::Height height) noexcept {
    auto valid = ValidateTableState(input);
    if (!valid) return Result<TransitionResult>::Failure(valid.error());
    try {
        TransitionResult transition{input, {}};
        auto applied = std::visit(
            [&](const auto& value) -> Result<void> {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, DecodedSignedPokerCommand>) {
                    return HandleSignedCommand(
                        transition.state, value, height, transition.events);
                } else {
                    return HandleVerifiedEvent(
                        transition.state, value, height, transition.events);
                }
            },
            command);
        if (!applied) return Result<TransitionResult>::Failure(applied.error());
        auto next_valid = ValidateTableState(transition.state);
        if (!next_valid) {
            return Result<TransitionResult>::Failure(next_valid.error());
        }
        return Result<TransitionResult>::Success(std::move(transition));
    } catch (const std::bad_alloc&) {
        return Result<TransitionResult>::Failure(
            MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<TransitionResult>::Failure(
            MakeError(ErrorCode::kAllocationFailure));
    }
}

} // namespace

Result<TableState> CreateInitialTableState(const TableInit& init) noexcept {
    if (init.epoch_id.value() == 0U ||
        init.seats.size() < protocol::limits::kMinValidators ||
        init.seats.size() > protocol::limits::kMaxValidators ||
        init.rules.small_blind.value() == 0U ||
        init.rules.small_blind.value() >= init.rules.big_blind.value() ||
        init.rules.genesis_button.value() >= init.seats.size() ||
        init.rules.action_timeout_blocks.value() == 0U ||
        init.rules.shuffle_timeout_blocks.value() == 0U ||
        init.rules.private_deal_timeout_blocks.value() == 0U ||
        init.rules.public_reveal_timeout_blocks.value() == 0U ||
        init.rules.showdown_choice_timeout_blocks.value() == 0U ||
        init.rules.showdown_reveal_timeout_blocks.value() == 0U) {
        return Result<TableState>::Failure(MakeError(ErrorCode::kFsmInvalidRules));
    }
    try {
        TableState state{};
        state.chain_id = init.chain_id;
        state.epoch_id = init.epoch_id;
        state.rules = init.rules;
        state.dealer_button = init.rules.genesis_button;
        state.last_full_raise_size = init.rules.big_blind;
        state.seats.reserve(init.seats.size());
        protocol::ChipAmount total{};
        for (std::size_t index = 0; index < init.seats.size(); ++index) {
            const auto& input = init.seats[index];
            if (input.seat_id.value() != index) {
                return Result<TableState>::Failure(MakeError(ErrorCode::kFsmInvalidSeat));
            }
            for (std::size_t prior = 0; prior < index; ++prior) {
                if (input.validator_id == init.seats[prior].validator_id) {
                    return Result<TableState>::Failure(
                        MakeError(ErrorCode::kDuplicateValidator));
                }
            }
            auto next_total = protocol::CheckedAdd(total, input.stack);
            if (!next_total) return Result<TableState>::Failure(next_total.error());
            total = next_total.value();
            SeatState seat{};
            seat.seat_id = input.seat_id;
            seat.validator_id = input.validator_id;
            seat.stack = input.stack;
            seat.sitting_out = input.sitting_out;
            state.seats.push_back(std::move(seat));
        }
        const auto& button = state.seats[state.dealer_button.value()];
        if (button.sitting_out || button.stack.value() == 0U) {
            return Result<TableState>::Failure(MakeError(ErrorCode::kFsmInvalidRules));
        }
        state.starting_total_chips = total;
        auto valid = ValidateTableState(state);
        if (!valid) return Result<TableState>::Failure(valid.error());
        return Result<TableState>::Success(std::move(state));
    } catch (const std::bad_alloc&) {
        return Result<TableState>::Failure(MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<TableState>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
}

Result<void> Validate(
    const TableState& state,
    const PokerCommand& command,
    protocol::Height height) noexcept {
    auto transition = EvaluateTransition(state, command, height);
    if (!transition) return Result<void>::Failure(transition.error());
    return Result<void>::Success();
}

Result<ApplyResult> Apply(
    const TableState& state,
    const PokerCommand& command,
    protocol::Height height) noexcept {
    auto transition = EvaluateTransition(state, command, height);
    if (!transition) return Result<ApplyResult>::Failure(transition.error());
    auto hash = ComputeStateHash(transition.value().state);
    if (!hash) return Result<ApplyResult>::Failure(hash.error());
    return Result<ApplyResult>::Success(ApplyResult{
        std::move(transition.value().state),
        std::move(transition.value().events),
        hash.value(),
    });
}

} // namespace mpv2::poker
