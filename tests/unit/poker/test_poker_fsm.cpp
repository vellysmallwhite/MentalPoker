#include "PokerTestSupport.h"

#include "poker/PotCalculator.h"
#include "poker/StateCodec.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>

namespace mpv2::poker::test {
namespace {

TableState Act(
    const TableState& state,
    std::uint8_t seat,
    protocol::ActionKind kind,
    std::uint64_t target,
    std::uint64_t height) {
    return ApplyState(
        state,
        Signed(
            state,
            seat,
            protocol::PlayerActionPayload{kind, protocol::ChipAmount{target}}),
        height);
}

TableState CheckRound(TableState state, std::uint64_t& height) {
    const auto first = state.current_actor.value().value();
    for (std::size_t count = 0; count < state.seats.size(); ++count) {
        const auto actor = state.current_actor.value().value();
        state = Act(state, actor, protocol::ActionKind::kCheck, 0U, ++height);
        if (!IsBettingPhase(state.phase)) break;
        if (state.current_actor.value().value() == first) break;
    }
    return state;
}

TableState RunCompleteTrace() {
    FakeCardSource source{};
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    auto state = StartAndDeal(initial.value(), source);
    std::uint64_t height = 4U;
    REQUIRE(state.phase == HandPhase::kPreflop);
    REQUIRE(state.current_actor == protocol::SeatId{3U});

    state = Act(state, 3U, protocol::ActionKind::kCall, 20U, ++height);
    state = Act(state, 0U, protocol::ActionKind::kCall, 20U, ++height);
    state = Act(state, 1U, protocol::ActionKind::kCall, 20U, ++height);
    state = Act(state, 2U, protocol::ActionKind::kCheck, 20U, ++height);
    REQUIRE(state.phase == HandPhase::kFlopReveal);

    state = ApplyState(
        state,
        VerifiedPokerEvent{
            state.hand_id,
            PublicCardsRecovered{
                {
                    source.Reveal(state.board_refs[0], 0U),
                    source.Reveal(state.board_refs[1], 14U),
                    source.Reveal(state.board_refs[2], 28U),
                },
                {},
            },
        },
        ++height);
    REQUIRE(state.phase == HandPhase::kFlop);
    state = CheckRound(std::move(state), height);
    REQUIRE(state.phase == HandPhase::kTurnReveal);

    state = ApplyState(
        state,
        VerifiedPokerEvent{
            state.hand_id,
            PublicCardsRecovered{
                {source.Reveal(state.board_refs[3], 42U)}, {},
            },
        },
        ++height);
    state = CheckRound(std::move(state), height);
    REQUIRE(state.phase == HandPhase::kRiverReveal);

    state = ApplyState(
        state,
        VerifiedPokerEvent{
            state.hand_id,
            PublicCardsRecovered{
                {source.Reveal(state.board_refs[4], 1U)}, {},
            },
        },
        ++height);
    state = CheckRound(std::move(state), height);
    REQUIRE(state.phase == HandPhase::kShowdown);
    REQUIRE(state.current_actor == protocol::SeatId{1U});

    for (const std::uint8_t seat : {1U, 2U}) {
        const auto& seat_state = state.seats[seat];
        state = ApplyState(
            state,
            Signed(
                state,
                seat,
                protocol::ShowdownRevealPayload{
                    seat_state.hole_card_refs[0].value(),
                    seat_state.hole_card_refs[1].value(),
                }),
            ++height);
    }
    state = ApplyState(
        state,
        Signed(state, 3U, protocol::MuckPayload{}),
        ++height);
    {
        const auto& seat = state.seats[0];
        state = ApplyState(
            state,
            Signed(
                state,
                0U,
                protocol::ShowdownRevealPayload{
                    seat.hole_card_refs[0].value(),
                    seat.hole_card_refs[1].value(),
                }),
            ++height);
    }
    REQUIRE(state.phase == HandPhase::kShowdown);
    REQUIRE_FALSE(state.current_actor.has_value());

    const std::array<std::array<std::uint8_t, 2U>, 3U> hole_indexes{
        std::array<std::uint8_t, 2U>{2U, 3U},
        std::array<std::uint8_t, 2U>{4U, 5U},
        std::array<std::uint8_t, 2U>{6U, 7U},
    };
    for (std::size_t index = 0; index < 3U; ++index) {
        const auto seat_id = static_cast<std::uint8_t>(index == 2U ? 0U : index + 1U);
        const auto& seat = state.seats[seat_id];
        state = ApplyState(
            state,
            VerifiedPokerEvent{
                state.hand_id,
                ShowdownCardsRecovered{
                    protocol::SeatId{seat_id},
                    {
                        source.Reveal(
                            seat.hole_card_refs[0].value(), hole_indexes[index][0]),
                        source.Reveal(
                            seat.hole_card_refs[1].value(), hole_indexes[index][1]),
                    },
                    {},
                },
            },
            ++height);
    }
    REQUIRE(state.phase == HandPhase::kSettlement);
    auto payouts = ComputePayouts(state);
    REQUIRE(payouts);
    state = ApplyState(
        state,
        Signed(state, 0U, protocol::SettlementPayload{payouts.value()}),
        ++height);
    return state;
}

} // namespace

TEST_CASE("pure FSM completes every Holdem street and recomputable settlement") {
    const auto state = RunCompleteTrace();
    REQUIRE(state.phase == HandPhase::kBetweenHands);
    REQUIRE(state.hand_id == protocol::HandId{1U});
    REQUIRE(state.last_result.has_value());
    REQUIRE(state.last_result->kind == HandResultKind::kSettlement);
    REQUIRE(SumStacksAndContributions(state) == 4000U);
    REQUIRE(state.starting_total_chips == protocol::ChipAmount{4000U});
    REQUIRE(state.dealer_button == protocol::SeatId{1U});
}

TEST_CASE("button blinds and first actor are deterministic for heads up and 4 7 10 seats") {
    FakeCardSource source{};
    for (const std::size_t seat_count : {4U, 7U, 10U}) {
        auto initial = CreateInitialTableState(
            MakeTableInit(std::vector<std::uint64_t>(seat_count, 1000U)));
        REQUIRE(initial);
        const auto state = StartAndDeal(initial.value(), source);
        CHECK(state.small_blind_seat == protocol::SeatId{1U});
        CHECK(state.big_blind_seat == protocol::SeatId{2U});
        CHECK(state.current_actor == protocol::SeatId{3U});
        CHECK(SumStacksAndContributions(state) == seat_count * 1000U);
    }

    auto heads_up_init = MakeTableInit();
    heads_up_init.seats[2].sitting_out = true;
    heads_up_init.seats[3].sitting_out = true;
    auto heads_up = CreateInitialTableState(heads_up_init);
    REQUIRE(heads_up);
    const auto state = StartAndDeal(heads_up.value(), source);
    CHECK(state.small_blind_seat == protocol::SeatId{0U});
    CHECK(state.big_blind_seat == protocol::SeatId{1U});
    CHECK(state.current_actor == protocol::SeatId{0U});
}

TEST_CASE("short blinds become all in and fewer than two eligible seats cannot start") {
    auto short_init = MakeTableInit({1000U, 5U, 1000U, 1000U});
    auto short_table = CreateInitialTableState(short_init);
    REQUIRE(short_table);
    auto state = short_table.value();
    protocol::StartHandPayload start{};
    for (const auto& seat : state.seats) {
        start.participants.push_back({seat.seat_id, seat.stack});
    }
    start.dealer_button = state.dealer_button;
    state = ApplyState(
        state,
        Signed(state, 0U, start, protocol::HandId{1U}),
        1U);
    REQUIRE(state.seats[1].stack == protocol::ChipAmount{});
    REQUIRE(state.seats[1].all_in);
    REQUIRE(state.seats[1].total_contribution == protocol::ChipAmount{5U});

    auto insufficient_init = MakeTableInit();
    insufficient_init.seats[1].sitting_out = true;
    insufficient_init.seats[2].sitting_out = true;
    insufficient_init.seats[3].sitting_out = true;
    auto insufficient = CreateInitialTableState(insufficient_init);
    REQUIRE(insufficient);
    protocol::StartHandPayload one{{
        {protocol::SeatId{0U}, protocol::ChipAmount{1000U}},
    }, protocol::SeatId{0U}};
    auto rejected = Validate(
        insufficient.value(),
        Signed(
            insufficient.value(), 0U, one, protocol::HandId{1U}),
        protocol::Height{1U});
    REQUIRE_FALSE(rejected);
    REQUIRE(rejected.error().code == protocol::ErrorCode::kFsmInsufficientPlayers);
}

TEST_CASE("same trace produces identical canonical state and state hash") {
    const auto first = RunCompleteTrace();
    const auto second = RunCompleteTrace();
    auto first_bytes = EncodeTableState(first);
    auto second_bytes = EncodeTableState(second);
    auto first_hash = ComputeStateHash(first);
    auto second_hash = ComputeStateHash(second);
    REQUIRE(first_bytes);
    REQUIRE(second_bytes);
    REQUIRE(first_hash);
    REQUIRE(second_hash);
    REQUIRE(first_bytes.value() == second_bytes.value());
    REQUIRE(first_hash.value() == second_hash.value());
}

TEST_CASE("settlement payload cannot vote a different winner") {
    FakeCardSource source{};
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    auto state = StartAndDeal(initial.value(), source);
    std::uint64_t height = 5U;
    state = Act(state, 3U, protocol::ActionKind::kFold, 0U, height++);
    state = Act(state, 0U, protocol::ActionKind::kFold, 0U, height++);
    state = Act(state, 1U, protocol::ActionKind::kFold, 10U, height++);
    REQUIRE(state.phase == HandPhase::kSettlement);
    auto payouts = ComputePayouts(state);
    REQUIRE(payouts);
    auto forged = payouts.value();
    const auto winner = std::find_if(
        forged.begin(), forged.end(),
        [](const protocol::Payout& payout) { return payout.amount.value() != 0U; });
    REQUIRE(winner != forged.end());
    const auto stolen = winner->amount;
    winner->amount = protocol::ChipAmount{};
    forged[0].amount = stolen;
    if (winner->seat_id == protocol::SeatId{0U}) {
        forged[1].amount = stolen;
    }
    auto rejected = Validate(
        state,
        Signed(state, 0U, protocol::SettlementPayload{forged}),
        protocol::Height{height});
    REQUIRE_FALSE(rejected);
    REQUIRE(rejected.error().code == protocol::ErrorCode::kFsmSettlementMismatch);
}

TEST_CASE("timeout boundary is height strict and derives check or fold") {
    FakeCardSource source{};
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    const auto state = StartAndDeal(initial.value(), source);
    const auto actor = state.current_actor.value();
    const protocol::TimeoutActionPayload timeout{
        actor, state.action_deadline_height};
    auto at_deadline = Validate(
        state,
        Signed(state, 0U, timeout),
        state.action_deadline_height);
    REQUIRE_FALSE(at_deadline);
    REQUIRE(at_deadline.error().code == protocol::ErrorCode::kFsmTimeoutNotReached);

    auto player_at_deadline = Validate(
        state,
        Signed(
            state,
            actor.value(),
            protocol::PlayerActionPayload{
                protocol::ActionKind::kCall, protocol::ChipAmount{20U}}),
        state.action_deadline_height);
    REQUIRE(player_at_deadline);

    const auto timed_out = ApplyState(
        state,
        Signed(state, 0U, timeout),
        state.action_deadline_height.value() + 1U);
    REQUIRE(timed_out.seats[actor.value()].folded);
}

TEST_CASE("crypto timeout abort restores starting stacks and moves button once") {
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    auto state = initial.value();
    protocol::StartHandPayload start{};
    for (const auto& seat : state.seats) {
        start.participants.push_back({seat.seat_id, seat.stack});
    }
    start.dealer_button = state.dealer_button;
    state = ApplyState(
        state,
        Signed(state, 0U, start, protocol::HandId{1U}),
        1U);
    REQUIRE(state.crypto_deadlines.shuffle == protocol::Height{11U});
    const protocol::AbortHandPayload abort{
        protocol::AbortReason::kShuffleTimeout, protocol::Height{11U}};
    REQUIRE_FALSE(Validate(state, Signed(state, 1U, abort), protocol::Height{11U}));
    state = ApplyState(state, Signed(state, 1U, abort), 12U);
    REQUIRE(state.phase == HandPhase::kBetweenHands);
    REQUIRE(state.dealer_button == protocol::SeatId{1U});
    for (const auto& seat : state.seats) {
        REQUIRE(seat.stack == protocol::ChipAmount{1000U});
        REQUIRE(seat.total_contribution == protocol::ChipAmount{});
    }
    REQUIRE(state.last_result->kind == HandResultKind::kAbort);
}

TEST_CASE("verified duplicate cards fail closed through ABORTING") {
    FakeCardSource source{};
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    auto state = StartAndDeal(initial.value(), source);
    std::uint64_t height = 5U;
    state = Act(state, 3U, protocol::ActionKind::kCall, 20U, height++);
    state = Act(state, 0U, protocol::ActionKind::kCall, 20U, height++);
    state = Act(state, 1U, protocol::ActionKind::kCall, 20U, height++);
    state = Act(state, 2U, protocol::ActionKind::kCheck, 20U, height++);
    REQUIRE(state.phase == HandPhase::kFlopReveal);
    protocol::Hash256 artifact{};
    artifact.bytes.fill(0x77U);
    state = ApplyState(
        state,
        VerifiedPokerEvent{
            state.hand_id,
            PublicCardsRecovered{
                {
                    source.Reveal(state.board_refs[0], 0U),
                    source.Reveal(state.board_refs[1], 0U),
                    source.Reveal(state.board_refs[2], 2U),
                },
                artifact,
            },
        },
        height++);
    REQUIRE(state.phase == HandPhase::kAborting);
    REQUIRE(state.fatal_invariant.has_value());
    const protocol::AbortHandPayload abort{
        protocol::AbortReason::kFatalInvariant, protocol::Height{}};
    state = ApplyState(state, Signed(state, 0U, abort), height);
    REQUIRE(state.phase == HandPhase::kBetweenHands);
    REQUIRE(SumStacksAndContributions(state) == 4000U);
}

} // namespace mpv2::poker::test
