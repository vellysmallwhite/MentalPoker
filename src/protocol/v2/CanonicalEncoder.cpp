#include "protocol/v2/CanonicalEncoder.h"

#include "protocol/v2/Limits.h"

#include <algorithm>
#include <limits>
#include <new>

namespace mpv2::protocol {
namespace {

Result<void> ValidateCommandForEncoding(const SignedCommand& command) noexcept {
    if (command.protocol_version != kProtocolVersion) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidVersion));
    }
    if (!IsKnownCommandType(command.command_type)) {
        return Result<void>::Failure(MakeError(ErrorCode::kUnknownCommandType));
    }
    if (command.expires_at_height.value() == 0U) {
        return Result<void>::Failure(MakeError(ErrorCode::kNonCanonical));
    }
    const bool epoch_level = IsEpochLevelCommand(command.command_type);
    if ((epoch_level && command.hand_id.value() != 0U) ||
        (!epoch_level && command.hand_id.value() == 0U)) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidHandBinding));
    }
    if (command.payload.size() > limits::kMaxCommandPayloadBytes) {
        return Result<void>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    return Result<void>::Success();
}

Result<void> ValidateEnvelopeForEncoding(const PrivateEnvelope& envelope) noexcept {
    if (envelope.protocol_version != kProtocolVersion) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidVersion));
    }
    if (envelope.content_type != PrivateContentType::kDkgShare &&
        envelope.content_type != PrivateContentType::kDecryptShare) {
        return Result<void>::Failure(MakeError(ErrorCode::kUnknownPrivateContentType));
    }
    if (envelope.hpke_suite != HpkeSuiteId::kX25519HkdfSha256ChaCha20Poly1305) {
        return Result<void>::Failure(MakeError(ErrorCode::kUnknownHpkeSuite));
    }
    if (envelope.encapsulated_key.size() != limits::kX25519EncapsulatedKeyBytes) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidLength));
    }
    if (envelope.ciphertext.size() > limits::kMaxCiphertextBytes) {
        return Result<void>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    const bool is_dkg = envelope.content_type == PrivateContentType::kDkgShare;
    if ((is_dkg && envelope.hand_id.value() != 0U) ||
        (!is_dkg && envelope.hand_id.value() == 0U)) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidHandBinding));
    }
    return Result<void>::Success();
}

template <std::size_t Size, typename Tag>
bool AppendFixed(CanonicalEncoder& encoder, const FixedBytes<Tag, Size>& value) noexcept {
    return encoder.AppendFixed(value.bytes);
}

bool AppendValidator(CanonicalEncoder& encoder, const ValidatorConfig& validator) noexcept {
    return AppendFixed(encoder, validator.validator_id) &&
           encoder.AppendU8(validator.seat_id.value()) &&
           encoder.AppendU64(validator.voting_power) &&
           AppendFixed(encoder, validator.comet_public_key) &&
           AppendFixed(encoder, validator.application_public_key) &&
           AppendFixed(encoder, validator.transport_public_key) &&
           AppendFixed(encoder, validator.hpke_public_key) &&
           encoder.AppendU16(validator.shamir_index);
}

} // namespace

CanonicalEncoder::CanonicalEncoder(std::size_t maximum_size) noexcept
    : maximum_size_(maximum_size) {}

bool CanonicalEncoder::ReserveFor(std::size_t count) noexcept {
    if (!ok()) {
        return false;
    }
    if (count > maximum_size_ - bytes_.size()) {
        error_ = MakeError(ErrorCode::kResourceLimit);
        return false;
    }
    try {
        bytes_.reserve(bytes_.size() + count);
    } catch (const std::bad_alloc&) {
        error_ = MakeError(ErrorCode::kAllocationFailure);
        return false;
    } catch (...) {
        error_ = MakeError(ErrorCode::kAllocationFailure);
        return false;
    }
    return true;
}

bool CanonicalEncoder::AppendU8(std::uint8_t value) noexcept {
    if (!ReserveFor(1U)) return false;
    bytes_.push_back(value);
    return true;
}

bool CanonicalEncoder::AppendU16(std::uint16_t value) noexcept {
    if (!ReserveFor(2U)) return false;
    bytes_.push_back(static_cast<std::uint8_t>(value >> 8U));
    bytes_.push_back(static_cast<std::uint8_t>(value));
    return true;
}

bool CanonicalEncoder::AppendU32(std::uint32_t value) noexcept {
    if (!ReserveFor(4U)) return false;
    for (int shift = 24; shift >= 0; shift -= 8) {
        bytes_.push_back(static_cast<std::uint8_t>(value >> static_cast<unsigned>(shift)));
    }
    return true;
}

bool CanonicalEncoder::AppendU64(std::uint64_t value) noexcept {
    if (!ReserveFor(8U)) return false;
    for (int shift = 56; shift >= 0; shift -= 8) {
        bytes_.push_back(static_cast<std::uint8_t>(value >> static_cast<unsigned>(shift)));
    }
    return true;
}

bool CanonicalEncoder::AppendFixed(std::span<const std::uint8_t> bytes) noexcept {
    if (!ReserveFor(bytes.size())) return false;
    bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
    return true;
}

bool CanonicalEncoder::AppendVariable(
    std::span<const std::uint8_t> bytes,
    std::size_t field_limit) noexcept {
    if (bytes.size() > field_limit ||
        bytes.size() > std::numeric_limits<std::uint32_t>::max()) {
        error_ = MakeError(ErrorCode::kResourceLimit);
        return false;
    }
    return AppendU32(static_cast<std::uint32_t>(bytes.size())) && AppendFixed(bytes);
}

Result<CanonicalBytes> EncodeUnsignedCommand(const SignedCommand& command) noexcept {
    const auto valid = ValidateCommandForEncoding(command);
    if (!valid) return Result<CanonicalBytes>::Failure(valid.error());

    CanonicalEncoder encoder(limits::kMaxFrameBytes);
    const bool ok = encoder.AppendU16(command.protocol_version.value()) &&
                    AppendFixed(encoder, command.chain_id) &&
                    encoder.AppendU64(command.epoch_id.value()) &&
                    encoder.AppendU64(command.hand_id.value()) &&
                    AppendFixed(encoder, command.signer_id) &&
                    encoder.AppendU64(command.signer_sequence.value()) &&
                    encoder.AppendU64(command.expires_at_height.value()) &&
                    encoder.AppendU16(static_cast<std::uint16_t>(command.command_type)) &&
                    encoder.AppendVariable(command.payload, limits::kMaxCommandPayloadBytes);
    if (!ok) return Result<CanonicalBytes>::Failure(encoder.error());
    return Result<CanonicalBytes>::Success(encoder.Take());
}

Result<CanonicalBytes> EncodeSignedCommand(const SignedCommand& command) noexcept {
    auto encoded = EncodeUnsignedCommand(command);
    if (!encoded) return encoded;
    CanonicalEncoder encoder(limits::kMaxFrameBytes);
    if (!encoder.AppendFixed(encoded.value()) || !AppendFixed(encoder, command.signature)) {
        return Result<CanonicalBytes>::Failure(encoder.error());
    }
    return Result<CanonicalBytes>::Success(encoder.Take());
}

Result<CanonicalBytes> EncodeUnsignedPrivateEnvelope(
    const PrivateEnvelope& envelope) noexcept {
    const auto valid = ValidateEnvelopeForEncoding(envelope);
    if (!valid) return Result<CanonicalBytes>::Failure(valid.error());

    CanonicalEncoder encoder(limits::kMaxFrameBytes);
    const bool ok = encoder.AppendU16(envelope.protocol_version.value()) &&
                    AppendFixed(encoder, envelope.chain_id) &&
                    encoder.AppendU64(envelope.epoch_id.value()) &&
                    encoder.AppendU64(envelope.hand_id.value()) &&
                    AppendFixed(encoder, envelope.sender_id) &&
                    AppendFixed(encoder, envelope.recipient_id) &&
                    encoder.AppendU64(envelope.sender_sequence.value()) &&
                    AppendFixed(encoder, envelope.related_command_hash) &&
                    encoder.AppendU16(static_cast<std::uint16_t>(envelope.content_type)) &&
                    encoder.AppendU16(static_cast<std::uint16_t>(envelope.hpke_suite)) &&
                    encoder.AppendVariable(
                        envelope.encapsulated_key, limits::kMaxEncapsulatedKeyBytes) &&
                    encoder.AppendVariable(envelope.ciphertext, limits::kMaxCiphertextBytes);
    if (!ok) return Result<CanonicalBytes>::Failure(encoder.error());
    return Result<CanonicalBytes>::Success(encoder.Take());
}

Result<CanonicalBytes> EncodeSignedPrivateEnvelope(
    const PrivateEnvelope& envelope) noexcept {
    auto encoded = EncodeUnsignedPrivateEnvelope(envelope);
    if (!encoded) return encoded;
    CanonicalEncoder encoder(limits::kMaxFrameBytes);
    if (!encoder.AppendFixed(encoded.value()) || !AppendFixed(encoder, envelope.sender_signature)) {
        return Result<CanonicalBytes>::Failure(encoder.error());
    }
    return Result<CanonicalBytes>::Success(encoder.Take());
}

Result<CanonicalBytes> EncodeCanonicalValidatorSet(
    const std::vector<ValidatorConfig>& validators) noexcept {
    if (validators.size() < limits::kMinValidators ||
        validators.size() > limits::kMaxValidators) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
    }
    CanonicalEncoder encoder(limits::kMaxFrameBytes);
    if (!encoder.AppendU32(static_cast<std::uint32_t>(validators.size()))) {
        return Result<CanonicalBytes>::Failure(encoder.error());
    }
    for (const auto& validator : validators) {
        if (!AppendValidator(encoder, validator)) {
            return Result<CanonicalBytes>::Failure(encoder.error());
        }
    }
    return Result<CanonicalBytes>::Success(encoder.Take());
}

Result<CanonicalBytes> EncodeEpochConfig(const EpochConfig& config) noexcept {
    const auto valid = ValidateEpochConfig(config);
    if (!valid) return Result<CanonicalBytes>::Failure(valid.error());

    CanonicalEncoder encoder(limits::kMaxFrameBytes);
    bool ok = encoder.AppendU64(config.epoch_id.value()) &&
              encoder.AppendU32(static_cast<std::uint32_t>(config.validators.size()));
    for (const auto& validator : config.validators) {
        ok = ok && AppendValidator(encoder, validator);
    }
    ok = ok && encoder.AppendU8(config.validator_count) &&
         encoder.AppendU8(config.max_byzantine) &&
         encoder.AppendU8(config.quorum) &&
         encoder.AppendU16(config.crypto_suite_id) &&
         AppendFixed(encoder, config.dkg_transcript_root) &&
         AppendFixed(encoder, config.joint_public_key) &&
         encoder.AppendU32(static_cast<std::uint32_t>(config.verification_shares.size()));
    for (const auto& share : config.verification_shares) {
        ok = ok && AppendFixed(encoder, share);
    }
    ok = ok && AppendFixed(encoder, config.validator_set_hash) &&
         encoder.AppendU64(config.activation_height.value());
    if (!ok) return Result<CanonicalBytes>::Failure(encoder.error());
    return Result<CanonicalBytes>::Success(encoder.Take());
}

} // namespace mpv2::protocol
