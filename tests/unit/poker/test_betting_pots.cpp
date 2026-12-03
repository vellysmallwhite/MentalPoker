#include "PokerTestSupport.h"

#include "poker/BettingRules.h"
#include "poker/CardLayout.h"
#include "poker/PotCalculator.h"

#include <catch2/catch_test_macros.hpp>

namespace mpv2::poker::test {
namespace {

protocol::CardIndex Card(CardSuit suit, std::uint8_t rank) {
    auto value = EncodeCardIndex(suit, rank);
    REQUIRE(value);
    return value.value();
}

} // namespace

TEST_CASE("short all in raises do not reopen action but a full raise does") {
    auto state_result = CreateInitialTableState(MakeTableInit());
    REQUIRE(state_result);
    auto state = state_result.value();
    state.phase = HandPhase::kPreflop;
    state.current_bet = protocol::ChipAmount{100U};
    state.last_full_raise_size = protocol::ChipAmount{100U};
    for (auto& seat : state.seats) {
        seat.participating = true;
        seat.street_contribution = protocol::ChipAmount{100U};
        seat.total_contribution = protocol::ChipAmount{100U};
        seat.stack = protocol::ChipAmount{900U};
        seat.raise_reopened = true;
    }
    state.seats[0].acted_since_full_raise = true;
    state.seats[0].raise_reopened = false;
    state.seats[2].stack = protocol::ChipAmount{50U};

    auto short_raise = ApplyPlayerAction(
        state,
        protocol::SeatId{2U},
        {protocol::ActionKind::kAllIn, protocol::ChipAmount{150U}});
    REQUIRE(short_raise);
    REQUIRE(state.current_bet == protocol::ChipAmount{150U});
    REQUIRE(state.last_full_raise_size == protocol::ChipAmount{100U});
    REQUIRE(state.seats[0].acted_since_full_raise);
    REQUIRE_FALSE(state.seats[0].raise_reopened);
    REQUIRE(state.seats[1].raise_reopened);

    auto forbidden_reraise = ApplyPlayerAction(
        state,
        protocol::SeatId{0U},
        {protocol::ActionKind::kAllIn, protocol::ChipAmount{1000U}});
    REQUIRE_FALSE(forbidden_reraise);
    REQUIRE(forbidden_reraise.error().code ==
            protocol::ErrorCode::kFsmRaiseNotReopened);

    auto full_raise = ApplyPlayerAction(
        state,
        protocol::SeatId{1U},
        {protocol::ActionKind::kRaise, protocol::ChipAmount{250U}});
    REQUIRE(full_raise);
    REQUIRE(state.current_bet == protocol::ChipAmount{250U});
    REQUIRE(state.last_full_raise_size == protocol::ChipAmount{100U});
    REQUIRE_FALSE(state.seats[0].acted_since_full_raise);
    REQUIRE(state.seats[0].raise_reopened);
}

TEST_CASE("uncalled refunds precede canonical side pot construction") {
    auto state_result = CreateInitialTableState(MakeTableInit());
    REQUIRE(state_result);
    auto state = state_result.value();
    const std::array contributions{100U, 200U, 300U, 250U};
    for (std::size_t index = 0; index < state.seats.size(); ++index) {
        auto& seat = state.seats[index];
        seat.participating = true;
        seat.stack = protocol::ChipAmount{1000U - contributions[index]};
        seat.street_contribution = protocol::ChipAmount{contributions[index]};
        seat.total_contribution = protocol::ChipAmount{contributions[index]};
    }
    state.seats[1].folded = true;

    auto refund = RefundUncalledBet(state);
    REQUIRE(refund);
    REQUIRE(refund.value().seat_id == protocol::SeatId{2U});
    REQUIRE(refund.value().amount == protocol::ChipAmount{50U});
    REQUIRE(state.seats[2].total_contribution == protocol::ChipAmount{250U});

    auto pots = BuildSidePots(state);
    REQUIRE(pots);
    REQUIRE(pots.value().size() == 3U);
    CHECK(pots.value()[0].amount == protocol::ChipAmount{400U});
    CHECK(pots.value()[1].amount == protocol::ChipAmount{300U});
    CHECK(pots.value()[2].amount == protocol::ChipAmount{100U});
    CHECK(pots.value()[0].eligible_seats ==
          std::vector<protocol::SeatId>{
              protocol::SeatId{0U}, protocol::SeatId{2U}, protocol::SeatId{3U}});
    CHECK(pots.value()[1].eligible_seats ==
          std::vector<protocol::SeatId>{
              protocol::SeatId{2U}, protocol::SeatId{3U}});
}

TEST_CASE("each split pot gives odd chips clockwise after the button") {
    using enum CardSuit;
    auto state_result = CreateInitialTableState(MakeTableInit());
    REQUIRE(state_result);
    auto state = state_result.value();
    state.dealer_button = protocol::SeatId{0U};
    for (auto& seat : state.seats) {
        seat.participating = true;
        seat.folded = true;
    }
    state.seats[0].folded = false;
    state.seats[1].folded = false;
    for (std::size_t index = 0; index < 3U; ++index) {
        state.seats[index].stack = protocol::ChipAmount{999U};
        state.seats[index].total_contribution = protocol::ChipAmount{1U};
    }
    state.seats[0].showdown_status = ShowdownStatus::kRevealed;
    state.seats[1].showdown_status = ShowdownStatus::kRevealed;
    state.seats[0].showdown_cards = {Card(kClubs, 2U), Card(kDiamonds, 3U)};
    state.seats[1].showdown_cards = {Card(kClubs, 4U), Card(kDiamonds, 5U)};

    FakeCardSource source{};
    const std::array board{
        Card(kHearts, 1U), Card(kHearts, 13U), Card(kHearts, 12U),
        Card(kHearts, 11U), Card(kHearts, 10U)};
    for (std::size_t index = 0; index < board.size(); ++index) {
        state.revealed_board.push_back(source.Reveal(source.refs()[index], board[index].value()));
    }
    auto payouts = ComputePayouts(state);
    REQUIRE(payouts);
    CHECK(payouts.value()[0].amount == protocol::ChipAmount{1U});
    CHECK(payouts.value()[1].amount == protocol::ChipAmount{2U});
}

} // namespace mpv2::poker::test
