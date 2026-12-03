#pragma once

#include "FakeCardSource.h"
#include "poker/PokerStateMachine.h"

#include <catch2/catch_test_macros.hpp>

namespace mpv2::poker::test {

inline protocol::ValidatorId Validator(std::uint8_t marker) {
    protocol::ValidatorId id{};
    id.bytes.fill(marker);
    return id;
}

inline TableInit MakeTableInit(
    std::vector<std::uint64_t> stacks = {1000U, 1000U, 1000U, 1000U},
    std::uint8_t button = 0U) {
    TableInit init{};
    init.chain_id.bytes.fill(0x11U);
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
    for (std::size_t index = 0; index < stacks.size(); ++index) {
        init.seats.push_back(InitialSeat{
            protocol::SeatId{static_cast<std::uint8_t>(index)},
            Validator(static_cast<std::uint8_t>(index + 1U)),
            protocol::ChipAmount{stacks[index]},
            false,
        });
    }
    return init;
}

inline DecodedSignedPokerCommand Signed(
    const TableState& state,
    std::uint8_t signer_seat,
    protocol::DecodedPokerPayload payload,
    std::optional<protocol::HandId> hand_id = std::nullopt) {
    return DecodedSignedPokerCommand{
        state.seats[signer_seat].validator_id,
        hand_id.value_or(state.hand_id),
        std::move(payload),
    };
}

inline TableState ApplyState(
    const TableState& state,
    PokerCommand command,
    std::uint64_t height) {
    auto result = Apply(state, command, protocol::Height{height});
    REQUIRE(result);
    return std::move(result.value().next_state);
}

inline TableState StartAndDeal(
    TableState state,
    const FakeCardSource& cards,
    std::uint64_t height = 1U) {
    protocol::StartHandPayload start{};
    for (const auto& seat : state.seats) {
        if (!seat.sitting_out && seat.stack.value() != 0U) {
            start.participants.push_back(
                protocol::StartingSeat{seat.seat_id, seat.stack});
        }
    }
    start.dealer_button = state.dealer_button;
    state = ApplyState(
        state,
        Signed(
            state, 0U, start,
            protocol::HandId{state.hand_id.value() + 1U}),
        height);
    state = ApplyState(
        state,
        VerifiedPokerEvent{state.hand_id, cards.Finalized()},
        height + 1U);
    state = ApplyState(
        state,
        VerifiedPokerEvent{state.hand_id, DealCommitted{}},
        height + 2U);
    protocol::Hash256 receipt{};
    receipt.bytes.fill(0x66U);
    state = ApplyState(
        state,
        VerifiedPokerEvent{state.hand_id, PrivateDealReady{receipt}},
        height + 3U);
    return state;
}

inline std::uint64_t SumStacksAndContributions(const TableState& state) {
    std::uint64_t total = 0U;
    for (const auto& seat : state.seats) {
        total += seat.stack.value();
        total += seat.total_contribution.value();
    }
    return total;
}

} // namespace mpv2::poker::test
