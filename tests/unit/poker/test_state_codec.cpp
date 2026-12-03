#include "PokerTestSupport.h"

#include "poker/StateCodec.h"

#include <catch2/catch_test_macros.hpp>
#include <string>

namespace mpv2::poker::test {
namespace {

std::string Hex(const protocol::Hash256& hash) {
    constexpr char digits[] = "0123456789abcdef";
    std::string output;
    output.reserve(hash.bytes.size() * 2U);
    for (const auto byte : hash.bytes) {
        output.push_back(digits[byte >> 4U]);
        output.push_back(digits[byte & 0x0FU]);
    }
    return output;
}

} // namespace

TEST_CASE("initial table state has frozen canonical size and hash") {
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    auto encoded = EncodeTableState(initial.value());
    auto hash = ComputeStateHash(initial.value());
    REQUIRE(encoded);
    REQUIRE(hash);
    REQUIRE(encoded.value().size() == 497U);
    REQUIRE(Hex(hash.value()) ==
            "4bcf48692a74dd46a54c699ea1d4928df73c687a5427b965dbdffc9daa2f49bb");
}

TEST_CASE("canonical table state round trips with no trailing bytes") {
    FakeCardSource source{};
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    const auto state = StartAndDeal(initial.value(), source);
    auto encoded = EncodeTableState(state);
    REQUIRE(encoded);
    auto decoded = DecodeTableState(encoded.value());
    REQUIRE(decoded);
    REQUIRE(decoded.value() == state);

    encoded.value().push_back(0U);
    auto trailing = DecodeTableState(encoded.value());
    REQUIRE_FALSE(trailing);
    REQUIRE(trailing.error().code == protocol::ErrorCode::kTrailingBytes);
}

TEST_CASE("table state decoder rejects unknown phase truncation and oversized frames") {
    auto initial = CreateInitialTableState(MakeTableInit());
    REQUIRE(initial);
    auto encoded = EncodeTableState(initial.value());
    REQUIRE(encoded);
    REQUIRE(encoded.value().size() > 51U);
    encoded.value()[50U] = 0xFFU;
    REQUIRE_FALSE(DecodeTableState(encoded.value()));

    encoded.value().resize(40U);
    auto truncated = DecodeTableState(encoded.value());
    REQUIRE_FALSE(truncated);

    protocol::CanonicalBytes oversized(
        protocol::limits::kMaxTableStateBytes + 1U, 0U);
    auto too_large = DecodeTableState(oversized);
    REQUIRE_FALSE(too_large);
    REQUIRE(too_large.error().code == protocol::ErrorCode::kResourceLimit);
}

} // namespace mpv2::poker::test
