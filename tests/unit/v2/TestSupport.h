#pragma once

#include "protocol/v2/DomainHash.h"
#include "protocol/v2/EpochConfig.h"

#include <algorithm>
#include <cstdint>

namespace mpv2::test {

template <typename Fixed>
Fixed Filled(std::uint8_t start) {
    Fixed result{};
    for (std::size_t index = 0; index < result.bytes.size(); ++index) {
        result.bytes[index] = static_cast<std::uint8_t>(start + index);
    }
    return result;
}

inline protocol::SignedCommand MakeCommand() {
    protocol::SignedCommand command{};
    command.chain_id = Filled<protocol::ChainId>(0x10U);
    command.epoch_id = protocol::EpochId{0x0102030405060708ULL};
    command.hand_id = protocol::HandId{0x1112131415161718ULL};
    command.signer_id = Filled<protocol::ValidatorId>(0x30U);
    command.signer_sequence = protocol::Sequence{0x2122232425262728ULL};
    command.expires_at_height = protocol::Height{0x3132333435363738ULL};
    command.command_type = protocol::CommandType::kPlayerAction;
    command.payload = {0xAAU, 0xBBU, 0xCCU};
    command.signature = Filled<protocol::Ed25519Signature>(0x50U);
    return command;
}

inline protocol::EpochConfig MakeEpoch(std::size_t count) {
    protocol::EpochConfig config{};
    config.epoch_id = protocol::EpochId{7U};
    config.validator_count = static_cast<std::uint8_t>(count);
    config.max_byzantine = static_cast<std::uint8_t>((count - 1U) / 3U);
    config.quorum = static_cast<std::uint8_t>((2U * count) / 3U + 1U);
    config.crypto_suite_id = protocol::kCryptoSuiteSecp256k1;
    config.dkg_transcript_root = Filled<protocol::Hash256>(0x20U);
    config.joint_public_key = Filled<protocol::CompressedSecp256k1Point>(0x02U);
    config.activation_height = protocol::Height{99U};
    for (std::size_t index = 0; index < count; ++index) {
        protocol::ValidatorConfig validator{};
        validator.validator_id = Filled<protocol::ValidatorId>(
            static_cast<std::uint8_t>(0x10U + index));
        validator.seat_id = protocol::SeatId{static_cast<std::uint8_t>(index)};
        validator.voting_power = 1U;
        validator.comet_public_key = Filled<protocol::Ed25519PublicKey>(
            static_cast<std::uint8_t>(0x30U + index));
        validator.application_public_key = Filled<protocol::Ed25519PublicKey>(
            static_cast<std::uint8_t>(0x50U + index));
        validator.transport_public_key = Filled<protocol::TransportPublicKey>(
            static_cast<std::uint8_t>(0x70U + index));
        validator.hpke_public_key = Filled<protocol::HpkePublicKey>(
            static_cast<std::uint8_t>(0x90U + index));
        validator.shamir_index = static_cast<std::uint16_t>(index + 1U);
        config.validators.push_back(validator);
        config.verification_shares.push_back(
            Filled<protocol::CompressedSecp256k1Point>(
                static_cast<std::uint8_t>(0x03U + index)));
    }
    const auto hash = protocol::ComputeValidatorSetHash(config.validators);
    if (hash) config.validator_set_hash = hash.value();
    return config;
}

} // namespace mpv2::test
