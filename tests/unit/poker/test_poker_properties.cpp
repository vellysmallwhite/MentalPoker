#include "FakeCardSource.h"

#include "poker/PokerStateMachine.h"
#include "poker/StateCodec.h"

#include <catch2/catch_test_macros.hpp>
#include <rapidcheck.h>

namespace mpv2::poker::test {
namespace {

std::uint64_t ConservedTotal(const TableState& state) {
    std::uint64_t total = 0U;
    for (const auto& seat : state.seats) {
        total += seat.stack.value();
        total += seat.total_contribution.value();
    }
    return total;
}

} // namespace

TEST_CASE("RapidCheck legal traces preserve poker invariants and deterministic replay") {
    const bool passed = rc::check(
        "legal generated preflop traces conserve chips and replay identically",
        [] {
            const auto seat_count = *rc::gen::inRange<std::uint8_t>(4U, 11U);
            const auto button = *rc::gen::inRange<std::uint8_t>(0U, seat_count);
            const auto stack_size = *rc::gen::inRange<std::uint64_t>(20U, 5001U);

            TableInit init{};
            init.chain_id.bytes.fill(0x33U);
            init.epoch_id = protocol::EpochId{1U};
            init.rules = TableRules{
                protocol::ChipAmount{10U},
                protocol::ChipAmount{20U},
                protocol::SeatId{button},
                protocol::BlockCount{5U},
                protocol::BlockCount{10U},
                protocol::BlockCount{10U},
                protocol::BlockCount{10U},
                protocol::BlockCount{5U},
                protocol::BlockCount{10U},
            };
            for (std::uint8_t index = 0U; index < seat_count; ++index) {
                protocol::ValidatorId validator{};
                validator.bytes.fill(static_cast<std::uint8_t>(index + 1U));
                init.seats.push_back(InitialSeat{
                    protocol::SeatId{index}, validator,
                    protocol::ChipAmount{stack_size}, false});
            }
            auto created = CreateInitialTableState(init);
            RC_ASSERT(created);
            auto state = created.value();
            protocol::StartHandPayload start{};
            for (const auto& seat : state.seats) {
                start.participants.push_back({seat.seat_id, seat.stack});
            }
            start.dealer_button = state.dealer_button;
            DecodedSignedPokerCommand start_command{
                state.seats[0].validator_id,
                protocol::HandId{1U},
                start,
            };
            auto started = Apply(
                state, PokerCommand{start_command}, protocol::Height{1U});
            RC_ASSERT(started);
            state = started.value().next_state;

            FakeCardSource source{0x55U};
            for (const auto& event : std::array<VerifiedPokerEventBody, 3U>{
                     source.Finalized(), DealCommitted{}, PrivateDealReady{}}) {
                auto result = Apply(
                    state,
                    PokerCommand{VerifiedPokerEvent{state.hand_id, event}},
                    protocol::Height{static_cast<std::uint64_t>(2U + event.index())});
                RC_ASSERT(result);
                state = result.value().next_state;
            }
            RC_ASSERT(ConservedTotal(state) == state.starting_total_chips.value());

            std::uint64_t height = 5U;
            const auto maximum_steps = static_cast<std::size_t>(seat_count) * 4U;
            for (std::size_t step = 0U;
                 step < maximum_steps && IsBettingPhase(state.phase); ++step) {
                RC_ASSERT(state.current_actor.has_value());
                const auto actor_id = state.current_actor.value();
                const auto& actor = state.seats[actor_id.value()];
                RC_ASSERT(actor.participating && !actor.folded && !actor.all_in);
                RC_ASSERT(actor.street_contribution.value() <= state.current_bet.value());
                const auto call_needed =
                    state.current_bet.value() - actor.street_contribution.value();
                const auto choice = *rc::gen::inRange<int>(0, 4);
                protocol::PlayerActionPayload action{};
                if (choice == 0) {
                    action = {
                        protocol::ActionKind::kFold,
                        actor.street_contribution,
                    };
                } else if (choice == 1 || actor.stack.value() == 0U) {
                    action = call_needed == 0U
                                 ? protocol::PlayerActionPayload{
                                       protocol::ActionKind::kCheck,
                                       actor.street_contribution}
                                 : protocol::PlayerActionPayload{
                                       protocol::ActionKind::kCall,
                                       protocol::ChipAmount{
                                           actor.street_contribution.value() +
                                           std::min(call_needed, actor.stack.value())}};
                } else if (choice == 2) {
                    action = {
                        protocol::ActionKind::kAllIn,
                        protocol::ChipAmount{
                            actor.street_contribution.value() + actor.stack.value()},
                    };
                } else {
                    const auto maximum =
                        actor.street_contribution.value() + actor.stack.value();
                    const auto minimum =
                        state.current_bet.value() + state.last_full_raise_size.value();
                    if (actor.raise_reopened && maximum > minimum) {
                        action = {
                            protocol::ActionKind::kRaise,
                            protocol::ChipAmount{minimum},
                        };
                    } else {
                        action = call_needed == 0U
                                     ? protocol::PlayerActionPayload{
                                           protocol::ActionKind::kCheck,
                                           actor.street_contribution}
                                     : protocol::PlayerActionPayload{
                                           protocol::ActionKind::kCall,
                                           protocol::ChipAmount{
                                               actor.street_contribution.value() +
                                               std::min(call_needed, actor.stack.value())}};
                    }
                }
                const DecodedSignedPokerCommand command{
                    actor.validator_id, state.hand_id, action};
                const PokerCommand input{command};
                const auto prior = state;
                const auto current_height = protocol::Height{height++};
                auto first = Apply(prior, input, current_height);
                auto replay = Apply(prior, input, current_height);
                RC_ASSERT(first);
                RC_ASSERT(replay);
                RC_ASSERT(first.value().next_state == replay.value().next_state);
                RC_ASSERT(first.value().state_hash == replay.value().state_hash);
                state = first.value().next_state;
                RC_ASSERT(ConservedTotal(state) == state.starting_total_chips.value());
                for (const auto& seat : state.seats) {
                    RC_ASSERT(seat.street_contribution.value() <=
                              seat.total_contribution.value());
                }
                if (state.current_actor.has_value()) {
                    const auto& next = state.seats[state.current_actor->value()];
                    RC_ASSERT(next.participating && !next.folded && !next.all_in);
                }
                auto canonical = EncodeTableState(state);
                RC_ASSERT(canonical);
            }
        });
    REQUIRE(passed);
}

} // namespace mpv2::poker::test
