#include "PokerTestSupport.h"

#include "protocol/v2/PokerPayload.h"

#include <catch2/catch_test_macros.hpp>

namespace mpv2::poker::test {

TEST_CASE("poker payload codecs are strict canonical and big endian") {
    protocol::PlayerActionPayload action{
        protocol::ActionKind::kRaise, protocol::ChipAmount{0x0102030405060708ULL}};
    auto encoded = protocol::EncodePokerPayload(action);
    REQUIRE(encoded);
    REQUIRE(encoded.value().size() == 9U);
    REQUIRE(encoded.value()[0] == 0x05U);
    REQUIRE(encoded.value()[1] == 0x01U);
    REQUIRE(encoded.value()[8] == 0x08U);
    auto decoded = protocol::DecodePokerPayload(
        protocol::CommandType::kPlayerAction, encoded.value());
    REQUIRE(decoded);
    REQUIRE(std::get<protocol::PlayerActionPayload>(decoded.value()) == action);

    encoded.value().push_back(0U);
    auto trailing = protocol::DecodePokerPayload(
        protocol::CommandType::kPlayerAction, encoded.value());
    REQUIRE_FALSE(trailing);
    REQUIRE(trailing.error().code == protocol::ErrorCode::kTrailingBytes);
}

TEST_CASE("poker payload codecs reject unknown enums duplicates and noncanonical empties") {
    const std::array<std::uint8_t, 9U> unknown_action{
        0xFFU, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    REQUIRE_FALSE(protocol::DecodePokerPayload(
        protocol::CommandType::kPlayerAction, unknown_action));

    protocol::SettlementPayload bad_payouts{{
        {protocol::SeatId{0U}, protocol::ChipAmount{1U}},
        {protocol::SeatId{0U}, protocol::ChipAmount{2U}},
        {protocol::SeatId{2U}, protocol::ChipAmount{}},
        {protocol::SeatId{3U}, protocol::ChipAmount{}},
    }};
    REQUIRE_FALSE(protocol::EncodePokerPayload(bad_payouts));

    const std::array<std::uint8_t, 1U> nonempty_muck{0U};
    auto muck = protocol::DecodePokerPayload(
        protocol::CommandType::kMuck, nonempty_muck);
    REQUIRE_FALSE(muck);
    REQUIRE(muck.error().code == protocol::ErrorCode::kTrailingBytes);
}

TEST_CASE("start hand payload requires sorted positive participants") {
    protocol::StartHandPayload payload{
        {
            {protocol::SeatId{0U}, protocol::ChipAmount{100U}},
            {protocol::SeatId{1U}, protocol::ChipAmount{200U}},
        },
        protocol::SeatId{0U},
    };
    auto encoded = protocol::EncodePokerPayload(payload);
    REQUIRE(encoded);
    auto decoded = protocol::DecodePokerPayload(
        protocol::CommandType::kStartHand, encoded.value());
    REQUIRE(decoded);
    REQUIRE(std::get<protocol::StartHandPayload>(decoded.value()) == payload);

    std::swap(payload.participants[0], payload.participants[1]);
    REQUIRE_FALSE(protocol::EncodePokerPayload(payload));
}

} // namespace mpv2::poker::test
