#include "TestSupport.h"

#include "protocol/v2/CanonicalDecoder.h"
#include "protocol/v2/CanonicalEncoder.h"
#include "protocol/v2/Limits.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <vector>

using namespace mpv2;

TEST_CASE("canonical integers are fixed-width big-endian at frozen offsets") {
    const auto command = test::MakeCommand();
    const auto encoded = protocol::EncodeUnsignedCommand(command);
    REQUIRE(encoded);
    REQUIRE(encoded.value().size() == 107U);
    const auto& bytes = encoded.value();
    CHECK(bytes[0] == 0x00U);
    CHECK(bytes[1] == 0x02U);
    CHECK(std::equal(command.chain_id.bytes.begin(), command.chain_id.bytes.end(),
                     bytes.begin() + 2));
    CHECK(std::vector<std::uint8_t>(bytes.begin() + 34, bytes.begin() + 42) ==
          std::vector<std::uint8_t>{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08});
    CHECK(std::vector<std::uint8_t>(bytes.begin() + 42, bytes.begin() + 50) ==
          std::vector<std::uint8_t>{0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18});
    CHECK(bytes[98] == 0x06U);
    CHECK(bytes[99] == 0x01U);
    CHECK(std::vector<std::uint8_t>(bytes.begin() + 100, bytes.begin() + 104) ==
          std::vector<std::uint8_t>{0x00, 0x00, 0x00, 0x03});
}

TEST_CASE("command codec round-trips and rejects malformed frames") {
    const auto command = test::MakeCommand();
    const auto encoded = protocol::EncodeSignedCommand(command);
    REQUIRE(encoded);
    REQUIRE(encoded.value().size() == 171U);
    const auto decoded = protocol::DecodeSignedCommand(encoded.value());
    REQUIRE(decoded);
    CHECK(decoded.value() == command);

    SECTION("truncation") {
        auto malformed = encoded.value();
        malformed.pop_back();
        const auto result = protocol::DecodeSignedCommand(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kTruncated);
    }
    SECTION("trailing bytes") {
        auto malformed = encoded.value();
        malformed.push_back(0U);
        const auto result = protocol::DecodeSignedCommand(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kTrailingBytes);
    }
    SECTION("unknown version") {
        auto malformed = encoded.value();
        malformed[1] = 3U;
        const auto result = protocol::DecodeSignedCommand(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kInvalidVersion);
    }
    SECTION("unknown command") {
        auto malformed = encoded.value();
        malformed[98] = 0x7FU;
        malformed[99] = 0xFFU;
        const auto result = protocol::DecodeSignedCommand(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kUnknownCommandType);
    }
    SECTION("false payload length is checked before allocation") {
        auto malformed = encoded.value();
        malformed[100] = 0x00U;
        malformed[101] = 0x02U;
        malformed[102] = 0x00U;
        malformed[103] = 0x01U;
        const auto result = protocol::DecodeSignedCommand(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kResourceLimit);
    }
    SECTION("oversized frame") {
        std::vector<std::uint8_t> malformed(protocol::limits::kMaxFrameBytes + 1U);
        const auto result = protocol::DecodeSignedCommand(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kResourceLimit);
    }
}

TEST_CASE("command hand binding and nonzero expiry are canonical") {
    auto command = test::MakeCommand();
    command.command_type = protocol::CommandType::kDkgStart;
    CHECK_FALSE(protocol::EncodeUnsignedCommand(command));
    command.hand_id = protocol::HandId{0U};
    CHECK(protocol::EncodeUnsignedCommand(command));
    command.command_type = protocol::CommandType::kStartHand;
    CHECK_FALSE(protocol::EncodeUnsignedCommand(command));
    command.hand_id = protocol::HandId{1U};
    command.expires_at_height = protocol::Height{0U};
    const auto result = protocol::EncodeUnsignedCommand(command);
    REQUIRE_FALSE(result);
    CHECK(result.error().code == protocol::ErrorCode::kNonCanonical);
}

TEST_CASE("private envelope has separate bounded fields and strict enums") {
    protocol::PrivateEnvelope envelope{};
    envelope.chain_id = test::Filled<protocol::ChainId>(1U);
    envelope.epoch_id = protocol::EpochId{2U};
    envelope.hand_id = protocol::HandId{3U};
    envelope.sender_id = test::Filled<protocol::ValidatorId>(4U);
    envelope.recipient_id = test::Filled<protocol::ValidatorId>(5U);
    envelope.sender_sequence = protocol::Sequence{6U};
    envelope.related_command_hash = test::Filled<protocol::Hash256>(7U);
    envelope.content_type = protocol::PrivateContentType::kDecryptShare;
    envelope.encapsulated_key.assign(32U, 0xA5U);
    envelope.ciphertext = {1U, 2U, 3U};
    envelope.sender_signature = test::Filled<protocol::Ed25519Signature>(8U);
    const auto encoded = protocol::EncodeSignedPrivateEnvelope(envelope);
    REQUIRE(encoded);
    const auto decoded = protocol::DecodeSignedPrivateEnvelope(encoded.value());
    REQUIRE(decoded);
    CHECK(decoded.value() == envelope);

    SECTION("unknown content") {
        auto malformed = encoded.value();
        malformed[154] = 0x7FU;
        malformed[155] = 0xFFU;
        const auto result = protocol::DecodeSignedPrivateEnvelope(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kUnknownPrivateContentType);
    }
    SECTION("unknown suite") {
        auto malformed = encoded.value();
        malformed[156] = 0x00U;
        malformed[157] = 0x02U;
        const auto result = protocol::DecodeSignedPrivateEnvelope(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kUnknownHpkeSuite);
    }
    SECTION("ciphertext length is limited before allocation") {
        auto malformed = encoded.value();
        malformed[194] = 0x00U;
        malformed[195] = 0x04U;
        malformed[196] = 0x00U;
        malformed[197] = 0x01U;
        const auto result = protocol::DecodeSignedPrivateEnvelope(malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kResourceLimit);
    }
    SECTION("encapsulated key is exactly X25519 length") {
        envelope.encapsulated_key.resize(31U);
        const auto result = protocol::EncodeSignedPrivateEnvelope(envelope);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kInvalidLength);
    }
    SECTION("content type determines hand binding") {
        envelope.content_type = protocol::PrivateContentType::kDkgShare;
        CHECK_FALSE(protocol::EncodeSignedPrivateEnvelope(envelope));
        envelope.hand_id = protocol::HandId{0U};
        CHECK(protocol::EncodeSignedPrivateEnvelope(envelope));
    }
}

TEST_CASE("epoch configs enforce N f Q ordering power and uniqueness") {
    for (const auto count : {4U, 7U, 10U}) {
        INFO("N=" << count);
        const auto config = test::MakeEpoch(count);
        CHECK(protocol::ValidateEpochConfig(config));
        const auto encoded = protocol::EncodeEpochConfig(config);
        REQUIRE(encoded);
        const auto decoded = protocol::DecodeEpochConfig(encoded.value());
        REQUIRE(decoded);
        CHECK(decoded.value() == config);
    }

    SECTION("wrong quorum") {
        auto config = test::MakeEpoch(7U);
        ++config.quorum;
        CHECK_FALSE(protocol::ValidateEpochConfig(config));
    }
    SECTION("wrong power") {
        auto config = test::MakeEpoch(4U);
        config.validators[0].voting_power = 2U;
        CHECK_FALSE(protocol::ValidateEpochConfig(config));
    }
    SECTION("unsorted seats") {
        auto config = test::MakeEpoch(4U);
        std::swap(config.validators[0], config.validators[1]);
        CHECK_FALSE(protocol::ValidateEpochConfig(config));
    }
    SECTION("duplicate validator") {
        auto config = test::MakeEpoch(4U);
        config.validators[1].validator_id = config.validators[0].validator_id;
        const auto result = protocol::ValidateEpochConfig(config);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kDuplicateValidator);
    }
    SECTION("duplicate seat") {
        auto config = test::MakeEpoch(4U);
        config.validators[1].seat_id = config.validators[0].seat_id;
        const auto result = protocol::ValidateEpochConfig(config);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kDuplicateSeat);
    }
    SECTION("validator set hash is bound") {
        auto config = test::MakeEpoch(4U);
        config.validator_set_hash.bytes[0] ^= 1U;
        CHECK_FALSE(protocol::ValidateEpochConfig(config));
    }
    SECTION("decoder rejects unknown crypto suite") {
        const auto config = test::MakeEpoch(4U);
        auto encoded = protocol::EncodeEpochConfig(config);
        REQUIRE(encoded);
        encoded.value()[699] = 0x00U;
        encoded.value()[700] = 0x02U;
        const auto result = protocol::DecodeEpochConfig(encoded.value());
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kInvalidEpochConfig);
    }
    SECTION("decoder rejects false share count before allocation") {
        const auto config = test::MakeEpoch(4U);
        auto encoded = protocol::EncodeEpochConfig(config);
        REQUIRE(encoded);
        encoded.value()[766] = 0x00U;
        encoded.value()[767] = 0x00U;
        encoded.value()[768] = 0x00U;
        encoded.value()[769] = 0x0AU;
        const auto result = protocol::DecodeEpochConfig(encoded.value());
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kInvalidEpochConfig);
    }
    SECTION("decoder rejects truncation and trailing bytes") {
        const auto config = test::MakeEpoch(4U);
        auto encoded = protocol::EncodeEpochConfig(config);
        REQUIRE(encoded);
        auto truncated = encoded.value();
        truncated.pop_back();
        CHECK_FALSE(protocol::DecodeEpochConfig(truncated));
        auto trailing = encoded.value();
        trailing.push_back(0U);
        const auto result = protocol::DecodeEpochConfig(trailing);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kTrailingBytes);
    }
}

TEST_CASE("checked chip arithmetic rejects overflow") {
    CHECK(protocol::CheckedAdd(protocol::ChipAmount{1U}, protocol::ChipAmount{2U}));
    const auto overflow = protocol::CheckedAdd(
        protocol::ChipAmount{UINT64_MAX}, protocol::ChipAmount{1U});
    REQUIRE_FALSE(overflow);
    CHECK(overflow.error().code == protocol::ErrorCode::kArithmeticOverflow);
}

TEST_CASE("all decoders tolerate a deterministic malformed smoke corpus") {
    std::uint64_t state = 0x6d70763266757a7aULL;
    for (std::size_t sample = 0; sample < 1000U; ++sample) {
        state ^= state << 13U;
        state ^= state >> 7U;
        state ^= state << 17U;
        std::vector<std::uint8_t> bytes(state % 1024U);
        for (auto& byte : bytes) {
            state ^= state << 13U;
            state ^= state >> 7U;
            state ^= state << 17U;
            byte = static_cast<std::uint8_t>(state);
        }
        static_cast<void>(protocol::DecodeSignedCommand(bytes));
        static_cast<void>(protocol::DecodeSignedPrivateEnvelope(bytes));
        static_cast<void>(protocol::DecodeEpochConfig(bytes));
    }
    SUCCEED();
}
