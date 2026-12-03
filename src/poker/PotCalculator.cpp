#include "poker/PotCalculator.h"

#include "poker/HandEvaluator.h"
#include "protocol/v2/Limits.h"

#include <algorithm>
#include <array>
#include <new>

namespace mpv2::poker {
namespace {

protocol::Result<std::array<protocol::CardIndex, 7U>> CardsForSeat(
    const TableState& state,
    protocol::SeatId seat_id) noexcept {
    if (state.revealed_board.size() != protocol::limits::kBoardCards ||
        seat_id.value() >= state.seats.size()) {
        return protocol::Result<std::array<protocol::CardIndex, 7U>>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmRevealUnauthorized));
    }
    const auto& seat = state.seats[seat_id.value()];
    if (seat.showdown_status != ShowdownStatus::kRevealed ||
        !seat.showdown_cards[0].has_value() ||
        !seat.showdown_cards[1].has_value()) {
        return protocol::Result<std::array<protocol::CardIndex, 7U>>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmRevealUnauthorized));
    }
    std::array<protocol::CardIndex, 7U> cards{};
    cards[0] = seat.showdown_cards[0].value();
    cards[1] = seat.showdown_cards[1].value();
    for (std::size_t index = 0; index < state.revealed_board.size(); ++index) {
        cards[index + 2U] = state.revealed_board[index].card_index;
    }
    return protocol::Result<std::array<protocol::CardIndex, 7U>>::Success(cards);
}

std::vector<protocol::SeatId> WinnersClockwiseAfterButton(
    const std::vector<protocol::SeatId>& winners,
    protocol::SeatId button,
    std::size_t seat_count) {
    auto ordered = winners;
    std::sort(
        ordered.begin(), ordered.end(),
        [button, seat_count](protocol::SeatId left, protocol::SeatId right) {
            auto left_distance =
                (seat_count + left.value() - button.value()) % seat_count;
            auto right_distance =
                (seat_count + right.value() - button.value()) % seat_count;
            if (left_distance == 0U) left_distance = seat_count;
            if (right_distance == 0U) right_distance = seat_count;
            return left_distance < right_distance;
        });
    return ordered;
}

} // namespace

protocol::Result<UncalledRefund> RefundUncalledBet(TableState& state) noexcept {
    std::uint64_t highest = 0U;
    std::uint64_t second = 0U;
    std::size_t highest_count = 0U;
    SeatState* highest_seat = nullptr;
    for (auto& seat : state.seats) {
        const auto contribution = seat.total_contribution.value();
        if (contribution > highest) {
            second = highest;
            highest = contribution;
            highest_count = 1U;
            highest_seat = &seat;
        } else if (contribution == highest && contribution != 0U) {
            ++highest_count;
        } else if (contribution > second) {
            second = contribution;
        }
    }
    if (highest == 0U || highest_count != 1U || highest_seat == nullptr ||
        highest == second) {
        return protocol::Result<UncalledRefund>::Success(UncalledRefund{});
    }
    const auto refund = highest - second;
    if (refund > highest_seat->street_contribution.value()) {
        return protocol::Result<UncalledRefund>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvariantViolation));
    }
    auto stack = protocol::CheckedAdd(
        highest_seat->stack, protocol::ChipAmount{refund});
    if (!stack) return protocol::Result<UncalledRefund>::Failure(stack.error());
    highest_seat->stack = stack.value();
    highest_seat->street_contribution = protocol::ChipAmount{
        highest_seat->street_contribution.value() - refund};
    highest_seat->total_contribution = protocol::ChipAmount{second};
    return protocol::Result<UncalledRefund>::Success(UncalledRefund{
        highest_seat->seat_id, protocol::ChipAmount{refund}});
}

protocol::Result<std::vector<Pot>> BuildSidePots(
    const TableState& state) noexcept {
    try {
        std::vector<std::uint64_t> levels;
        levels.reserve(state.seats.size());
        for (const auto& seat : state.seats) {
            if (seat.total_contribution.value() != 0U) {
                levels.push_back(seat.total_contribution.value());
            }
        }
        std::sort(levels.begin(), levels.end());
        levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
        std::vector<Pot> pots;
        pots.reserve(levels.size());
        std::uint64_t previous = 0U;
        for (const auto level : levels) {
            std::uint64_t contributing = 0U;
            std::vector<protocol::SeatId> eligible;
            for (const auto& seat : state.seats) {
                if (seat.total_contribution.value() >= level) {
                    ++contributing;
                    if (!seat.folded && !seat.mucked) {
                        eligible.push_back(seat.seat_id);
                    }
                }
            }
            auto amount = protocol::CheckedMultiply(
                protocol::ChipAmount{level - previous}, contributing);
            if (!amount) {
                return protocol::Result<std::vector<Pot>>::Failure(amount.error());
            }
            if (amount.value().value() != 0U) {
                if (eligible.empty()) {
                    return protocol::Result<std::vector<Pot>>::Failure(
                        protocol::MakeError(protocol::ErrorCode::kFsmNoEligiblePot));
                }
                pots.push_back(Pot{amount.value(), std::move(eligible)});
            }
            previous = level;
        }
        if (pots.size() > protocol::limits::kMaxPots) {
            return protocol::Result<std::vector<Pot>>::Failure(
                protocol::MakeError(protocol::ErrorCode::kResourceLimit));
        }
        return protocol::Result<std::vector<Pot>>::Success(std::move(pots));
    } catch (const std::bad_alloc&) {
        return protocol::Result<std::vector<Pot>>::Failure(
            protocol::MakeError(protocol::ErrorCode::kAllocationFailure));
    } catch (...) {
        return protocol::Result<std::vector<Pot>>::Failure(
            protocol::MakeError(protocol::ErrorCode::kAllocationFailure));
    }
}

protocol::Result<std::vector<protocol::Payout>> ComputePayouts(
    const TableState& state) noexcept {
    try {
        auto pots = BuildSidePots(state);
        if (!pots) {
            return protocol::Result<std::vector<protocol::Payout>>::Failure(pots.error());
        }
        std::vector<protocol::Payout> payouts;
        payouts.reserve(state.seats.size());
        for (const auto& seat : state.seats) {
            payouts.push_back(protocol::Payout{seat.seat_id, protocol::ChipAmount{}});
        }
        for (const auto& pot : pots.value()) {
            std::vector<protocol::SeatId> winners;
            if (pot.eligible_seats.size() == 1U) {
                winners = pot.eligible_seats;
            } else {
                HandValue best{};
                bool have_best = false;
                for (const auto seat_id : pot.eligible_seats) {
                    auto cards = CardsForSeat(state, seat_id);
                    if (!cards) {
                        return protocol::Result<std::vector<protocol::Payout>>::Failure(
                            cards.error());
                    }
                    auto value = EvaluateSevenCards(cards.value());
                    if (!value) {
                        return protocol::Result<std::vector<protocol::Payout>>::Failure(
                            value.error());
                    }
                    if (!have_best || value.value() > best) {
                        best = value.value();
                        winners.clear();
                        winners.push_back(seat_id);
                        have_best = true;
                    } else if (value.value() == best) {
                        winners.push_back(seat_id);
                    }
                }
            }
            if (winners.empty()) {
                return protocol::Result<std::vector<protocol::Payout>>::Failure(
                    protocol::MakeError(protocol::ErrorCode::kFsmNoEligiblePot));
            }
            const auto share = pot.amount.value() / winners.size();
            auto remainder = pot.amount.value() % winners.size();
            for (const auto winner : winners) {
                auto amount = protocol::CheckedAdd(
                    payouts[winner.value()].amount, protocol::ChipAmount{share});
                if (!amount) {
                    return protocol::Result<std::vector<protocol::Payout>>::Failure(
                        amount.error());
                }
                payouts[winner.value()].amount = amount.value();
            }
            const auto odd_order = WinnersClockwiseAfterButton(
                winners, state.dealer_button, state.seats.size());
            for (std::size_t index = 0; index < remainder; ++index) {
                auto& payout = payouts[odd_order[index].value()];
                auto amount = protocol::CheckedAdd(
                    payout.amount, protocol::ChipAmount{1U});
                if (!amount) {
                    return protocol::Result<std::vector<protocol::Payout>>::Failure(
                        amount.error());
                }
                payout.amount = amount.value();
            }
        }
        return protocol::Result<std::vector<protocol::Payout>>::Success(
            std::move(payouts));
    } catch (const std::bad_alloc&) {
        return protocol::Result<std::vector<protocol::Payout>>::Failure(
            protocol::MakeError(protocol::ErrorCode::kAllocationFailure));
    } catch (...) {
        return protocol::Result<std::vector<protocol::Payout>>::Failure(
            protocol::MakeError(protocol::ErrorCode::kAllocationFailure));
    }
}

} // namespace mpv2::poker
