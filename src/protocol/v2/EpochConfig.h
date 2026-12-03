#pragma once

#include "protocol/v2/Types.h"

#include <cstdint>
#include <vector>

namespace mpv2::protocol {

inline constexpr std::uint16_t kCryptoSuiteSecp256k1 = 0x0001;

struct ValidatorConfig {
    ValidatorId validator_id{};
    SeatId seat_id{};
    std::uint64_t voting_power{1};
    Ed25519PublicKey comet_public_key{};
    Ed25519PublicKey application_public_key{};
    TransportPublicKey transport_public_key{};
    HpkePublicKey hpke_public_key{};
    std::uint16_t shamir_index{0};

    bool operator==(const ValidatorConfig&) const = default;
};

struct EpochConfig {
    EpochId epoch_id{};
    std::vector<ValidatorConfig> validators{};
    std::uint8_t validator_count{0};
    std::uint8_t max_byzantine{0};
    std::uint8_t quorum{0};
    std::uint16_t crypto_suite_id{kCryptoSuiteSecp256k1};
    Hash256 dkg_transcript_root{};
    CompressedSecp256k1Point joint_public_key{};
    std::vector<CompressedSecp256k1Point> verification_shares{};
    Hash256 validator_set_hash{};
    Height activation_height{};

    bool operator==(const EpochConfig&) const = default;
};

[[nodiscard]] Result<void> ValidateEpochConfig(const EpochConfig& config) noexcept;
[[nodiscard]] Result<CanonicalBytes> EncodeCanonicalValidatorSet(
    const std::vector<ValidatorConfig>& validators) noexcept;
[[nodiscard]] Result<Hash256> ComputeValidatorSetHash(
    const std::vector<ValidatorConfig>& validators) noexcept;

} // namespace mpv2::protocol
