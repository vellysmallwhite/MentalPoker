#include "poker/BettingRules.h"

#include <algorithm>

namespace mpv2::poker {
namespace {

bool IsActionable(const SeatState& seat) noexcept {
    return seat.participating && !seat.folded && !seat.all_in;
}

protocol::Result<void> InvestTo(
    SeatState& actor,
    protocol::ChipAmount target) noexcept {
    if (target.value() < actor.street_contribution.value()) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
    }
    const auto delta_value = target.value() - actor.street_contribution.value();
    if (delta_value > actor.stack.value()) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
    }
    auto total = protocol::CheckedAdd(
        actor.total_contribution, protocol::ChipAmount{delta_value});
    if (!total) return protocol::Result<void>::Failure(total.error());
    actor.stack = protocol::ChipAmount{actor.stack.value() - delta_value};
    actor.street_contribution = target;
    actor.total_contribution = total.value();
    actor.all_in = actor.stack.value() == 0U;
    return protocol::Result<void>::Success();
}

void MarkFullRaise(TableState& state, protocol::SeatId actor) noexcept {
    for (auto& seat : state.seats) {
        if (seat.seat_id != actor && IsActionable(seat)) {
            seat.acted_since_full_raise = false;
            seat.raise_reopened = true;
        }
    }
    auto* actor_state = FindSeat(state, actor);
    actor_state->acted_since_full_raise = true;
    actor_state->raise_reopened = false;
}

void MarkOrdinaryAction(SeatState& actor) noexcept {
    actor.acted_since_full_raise = true;
    actor.raise_reopened = false;
}

protocol::Result<void> ApplyBet(
    TableState& state,
    SeatState& actor,
    protocol::ChipAmount target,
    bool must_be_all_in) noexcept {
    if (state.current_bet.value() != 0U ||
        target.value() <= actor.street_contribution.value()) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidAction));
    }
    const auto max_target = actor.street_contribution.value() + actor.stack.value();
    if (target.value() > max_target ||
        (must_be_all_in && target.value() != max_target)) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
    }
    if (!must_be_all_in && target.value() == max_target) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidAction));
    }
    const bool full = target.value() >= state.rules.big_blind.value();
    if (!full && target.value() != max_target) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
    }
    auto invested = InvestTo(actor, target);
    if (!invested) return invested;
    state.current_bet = target;
    if (full) {
        state.last_full_raise_size = target;
        MarkFullRaise(state, actor.seat_id);
    } else {
        MarkOrdinaryAction(actor);
    }
    return protocol::Result<void>::Success();
}

protocol::Result<void> ApplyRaise(
    TableState& state,
    SeatState& actor,
    protocol::ChipAmount target,
    bool must_be_all_in) noexcept {
    if (state.current_bet.value() == 0U || target.value() <= state.current_bet.value()) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidAction));
    }
    if (!actor.raise_reopened) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmRaiseNotReopened));
    }
    const auto max_target = actor.street_contribution.value() + actor.stack.value();
    if (target.value() > max_target ||
        (must_be_all_in && target.value() != max_target)) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
    }
    if (!must_be_all_in && target.value() == max_target) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidAction));
    }
    const auto raise_size = target.value() - state.current_bet.value();
    const bool full = raise_size >= state.last_full_raise_size.value();
    if (!full && target.value() != max_target) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
    }
    auto invested = InvestTo(actor, target);
    if (!invested) return invested;
    state.current_bet = target;
    if (full) {
        state.last_full_raise_size = protocol::ChipAmount{raise_size};
        MarkFullRaise(state, actor.seat_id);
    } else {
        MarkOrdinaryAction(actor);
    }
    return protocol::Result<void>::Success();
}

} // namespace

SeatState* FindSeat(TableState& state, protocol::SeatId seat_id) noexcept {
    if (seat_id.value() >= state.seats.size()) return nullptr;
    auto& seat = state.seats[seat_id.value()];
    return seat.seat_id == seat_id ? &seat : nullptr;
}

const SeatState* FindSeat(
    const TableState& state,
    protocol::SeatId seat_id) noexcept {
    if (seat_id.value() >= state.seats.size()) return nullptr;
    const auto& seat = state.seats[seat_id.value()];
    return seat.seat_id == seat_id ? &seat : nullptr;
}

std::optional<protocol::SeatId> FindNextActionableSeat(
    const TableState& state,
    protocol::SeatId after) noexcept {
    if (state.seats.empty()) return std::nullopt;
    for (std::size_t offset = 1U; offset <= state.seats.size(); ++offset) {
        const auto index = (static_cast<std::size_t>(after.value()) + offset) %
                           state.seats.size();
        if (IsActionable(state.seats[index])) return state.seats[index].seat_id;
    }
    return std::nullopt;
}

std::size_t CountUnfolded(const TableState& state) noexcept {
    return static_cast<std::size_t>(std::count_if(
        state.seats.begin(), state.seats.end(),
        [](const SeatState& seat) {
            return seat.participating && !seat.folded;
        }));
}

std::size_t CountActionable(const TableState& state) noexcept {
    return static_cast<std::size_t>(std::count_if(
        state.seats.begin(), state.seats.end(), IsActionable));
}

bool IsBettingRoundComplete(const TableState& state) noexcept {
    if (CountUnfolded(state) <= 1U || CountActionable(state) == 0U) return true;
    return std::all_of(
        state.seats.begin(), state.seats.end(),
        [&state](const SeatState& seat) {
            return !IsActionable(seat) ||
                   (seat.acted_since_full_raise &&
                    seat.street_contribution == state.current_bet);
        });
}

protocol::Result<void> ApplyPlayerAction(
    TableState& state,
    protocol::SeatId actor_id,
    const protocol::PlayerActionPayload& action) noexcept {
    auto* actor = FindSeat(state, actor_id);
    if (actor == nullptr || !IsActionable(*actor)) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidSeat));
    }
    if (!protocol::IsKnownActionKind(action.kind)) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidAction));
    }
    if (actor->street_contribution.value() > state.current_bet.value()) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidState));
    }
    const auto call_needed =
        state.current_bet.value() - actor->street_contribution.value();
    const auto max_target = actor->street_contribution.value() + actor->stack.value();

    protocol::Result<void> result = protocol::Result<void>::Success();
    switch (action.kind) {
    case protocol::ActionKind::kFold:
        if (action.target_street_contribution != actor->street_contribution) {
            return protocol::Result<void>::Failure(
                protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
        }
        actor->folded = true;
        MarkOrdinaryAction(*actor);
        break;
    case protocol::ActionKind::kCheck:
        if (call_needed != 0U ||
            action.target_street_contribution != actor->street_contribution) {
            return protocol::Result<void>::Failure(
                protocol::MakeError(protocol::ErrorCode::kFsmInvalidAction));
        }
        MarkOrdinaryAction(*actor);
        break;
    case protocol::ActionKind::kCall: {
        if (call_needed == 0U) {
            return protocol::Result<void>::Failure(
                protocol::MakeError(protocol::ErrorCode::kFsmInvalidAction));
        }
        const auto expected = actor->street_contribution.value() +
                              std::min<std::uint64_t>(call_needed, actor->stack.value());
        if (action.target_street_contribution.value() != expected) {
            return protocol::Result<void>::Failure(
                protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
        }
        result = InvestTo(*actor, action.target_street_contribution);
        if (result) MarkOrdinaryAction(*actor);
        break;
    }
    case protocol::ActionKind::kBet:
        result = ApplyBet(
            state, *actor, action.target_street_contribution, false);
        break;
    case protocol::ActionKind::kRaise:
        result = ApplyRaise(
            state, *actor, action.target_street_contribution, false);
        break;
    case protocol::ActionKind::kAllIn:
        if (action.target_street_contribution.value() != max_target) {
            return protocol::Result<void>::Failure(
                protocol::MakeError(protocol::ErrorCode::kFsmInvalidTarget));
        }
        if (max_target <= state.current_bet.value()) {
            result = InvestTo(*actor, action.target_street_contribution);
            if (result) MarkOrdinaryAction(*actor);
        } else if (state.current_bet.value() == 0U) {
            result = ApplyBet(
                state, *actor, action.target_street_contribution, true);
        } else {
            result = ApplyRaise(
                state, *actor, action.target_street_contribution, true);
        }
        break;
    }
    if (!result) return result;
    state.current_actor.reset();
    state.action_deadline_height = protocol::Height{};
    return protocol::Result<void>::Success();
}

protocol::Result<void> SelectNextActor(
    TableState& state,
    protocol::SeatId after,
    protocol::Height height) noexcept {
    const auto next = FindNextActionableSeat(state, after);
    if (!next.has_value()) {
        state.current_actor.reset();
        state.action_deadline_height = protocol::Height{};
        return protocol::Result<void>::Success();
    }
    auto deadline = protocol::CheckedAdd(height, state.rules.action_timeout_blocks);
    if (!deadline) return protocol::Result<void>::Failure(deadline.error());
    state.current_actor = next;
    state.action_deadline_height = deadline.value();
    return protocol::Result<void>::Success();
}

protocol::Result<void> ResetForPostflopStreet(
    TableState& state,
    protocol::Height height) noexcept {
    for (auto& seat : state.seats) {
        seat.street_contribution = protocol::ChipAmount{};
        seat.acted_since_full_raise = false;
        seat.raise_reopened = IsActionable(seat);
    }
    state.current_bet = protocol::ChipAmount{};
    state.last_full_raise_size = state.rules.big_blind;
    return SelectNextActor(state, state.dealer_button, height);
}

protocol::Result<void> BeginPreflop(
    TableState& state,
    protocol::Height height) noexcept {
    for (auto& seat : state.seats) {
        seat.acted_since_full_raise = false;
        seat.raise_reopened = IsActionable(seat);
    }
    if (!state.big_blind_seat.has_value()) {
        return protocol::Result<void>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvalidState));
    }
    protocol::SeatId after = state.big_blind_seat.value();
    if (CountUnfolded(state) == 2U) after = state.big_blind_seat.value();
    return SelectNextActor(state, after, height);
}

} // namespace mpv2::poker
