#include "protocol/v2/EpochConfig.h"

#include "protocol/v2/CanonicalEncoder.h"
#include "protocol/v2/DomainHash.h"
#include "protocol/v2/Limits.h"

#include <algorithm>

namespace mpv2::protocol {

Result<Hash256> ComputeValidatorSetHash(
    const std::vector<ValidatorConfig>& validators) noexcept {
    auto canonical = EncodeCanonicalValidatorSet(validators);
    if (!canonical) return Result<Hash256>::Failure(canonical.error());
    return DomainSeparatedHash(kEpochDomain, canonical.value());
}

Result<void> ValidateEpochConfig(const EpochConfig& config) noexcept {
    const auto count = config.validators.size();
    if (count < limits::kMinValidators || count > limits::kMaxValidators ||
        config.validator_count != count ||
        config.verification_shares.size() != count ||
        config.crypto_suite_id != kCryptoSuiteSecp256k1 ||
        config.epoch_id.value() == 0U || config.activation_height.value() == 0U) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
    }
    const auto expected_f = static_cast<std::uint8_t>((count - 1U) / 3U);
    const auto expected_q = static_cast<std::uint8_t>((2U * count) / 3U + 1U);
    if (config.max_byzantine != expected_f || config.quorum != expected_q) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
    }

    std::uint8_t previous_seat = 0U;
    bool first = true;
    for (std::size_t index = 0; index < count; ++index) {
        const auto& validator = config.validators[index];
        const auto seat = validator.seat_id.value();
        if (seat >= count) {
            return Result<void>::Failure(MakeError(ErrorCode::kNonCanonical));
        }
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            const auto& prior = config.validators[earlier];
            if (prior.validator_id == validator.validator_id) {
                return Result<void>::Failure(MakeError(ErrorCode::kDuplicateValidator));
            }
            if (prior.seat_id == validator.seat_id) {
                return Result<void>::Failure(MakeError(ErrorCode::kDuplicateSeat));
            }
            if (prior.shamir_index == validator.shamir_index) {
                return Result<void>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
            }
        }
        if (!first && seat <= previous_seat) {
            return Result<void>::Failure(MakeError(ErrorCode::kNonCanonical));
        }
        first = false;
        previous_seat = seat;
        if (validator.voting_power != 1U || validator.shamir_index == 0U) {
            return Result<void>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
        }
    }
    // Canonical seats are dense and zero-based, not merely increasing.
    for (std::size_t index = 0; index < count; ++index) {
        if (config.validators[index].seat_id.value() != index) {
            return Result<void>::Failure(MakeError(ErrorCode::kNonCanonical));
        }
    }
    const auto expected_hash = ComputeValidatorSetHash(config.validators);
    if (!expected_hash) return Result<void>::Failure(expected_hash.error());
    if (expected_hash.value() != config.validator_set_hash) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
    }
    return Result<void>::Success();
}

} // namespace mpv2::protocol
