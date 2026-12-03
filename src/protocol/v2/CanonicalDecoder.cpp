#include "protocol/v2/CanonicalDecoder.h"

#include "protocol/v2/Limits.h"

#include <algorithm>
#include <cstring>
#include <new>

namespace mpv2::protocol {
namespace {

template <std::size_t Size, typename Tag>
Result<FixedBytes<Tag, Size>> ReadFixedValue(CanonicalDecoder& decoder) noexcept {
    auto bytes = decoder.ReadFixed(Size);
    if (!bytes) return Result<FixedBytes<Tag, Size>>::Failure(bytes.error());
    FixedBytes<Tag, Size> value{};
    std::copy(bytes.value().begin(), bytes.value().end(), value.bytes.begin());
    return Result<FixedBytes<Tag, Size>>::Success(value);
}

Result<ValidatorConfig> ReadValidator(CanonicalDecoder& decoder) noexcept {
    ValidatorConfig validator{};
    auto validator_id = ReadFixedValue<32, ValidatorIdTag>(decoder);
    auto seat = decoder.ReadU8();
    auto voting_power = decoder.ReadU64();
    auto comet = ReadFixedValue<32, Ed25519PublicKeyTag>(decoder);
    auto application = ReadFixedValue<32, Ed25519PublicKeyTag>(decoder);
    auto transport = ReadFixedValue<32, TransportPublicKeyTag>(decoder);
    auto hpke = ReadFixedValue<32, HpkePublicKeyTag>(decoder);
    auto shamir = decoder.ReadU16();
    if (!validator_id) return Result<ValidatorConfig>::Failure(validator_id.error());
    if (!seat) return Result<ValidatorConfig>::Failure(seat.error());
    if (!voting_power) return Result<ValidatorConfig>::Failure(voting_power.error());
    if (!comet) return Result<ValidatorConfig>::Failure(comet.error());
    if (!application) return Result<ValidatorConfig>::Failure(application.error());
    if (!transport) return Result<ValidatorConfig>::Failure(transport.error());
    if (!hpke) return Result<ValidatorConfig>::Failure(hpke.error());
    if (!shamir) return Result<ValidatorConfig>::Failure(shamir.error());
    validator.validator_id = validator_id.value();
    validator.seat_id = SeatId{seat.value()};
    validator.voting_power = voting_power.value();
    validator.comet_public_key = comet.value();
    validator.application_public_key = application.value();
    validator.transport_public_key = transport.value();
    validator.hpke_public_key = hpke.value();
    validator.shamir_index = shamir.value();
    return Result<ValidatorConfig>::Success(validator);
}

} // namespace

CanonicalDecoder::CanonicalDecoder(std::span<const std::uint8_t> input) noexcept
    : input_(input) {}

std::size_t CanonicalDecoder::remaining() const noexcept {
    return input_.size() - offset_;
}

Result<std::span<const std::uint8_t>> CanonicalDecoder::ReadFixed(
    std::size_t size) noexcept {
    if (size > remaining()) {
        return Result<std::span<const std::uint8_t>>::Failure(
            MakeError(ErrorCode::kTruncated));
    }
    const auto result = input_.subspan(offset_, size);
    offset_ += size;
    return Result<std::span<const std::uint8_t>>::Success(result);
}

Result<std::uint8_t> CanonicalDecoder::ReadU8() noexcept {
    auto bytes = ReadFixed(1U);
    if (!bytes) return Result<std::uint8_t>::Failure(bytes.error());
    return Result<std::uint8_t>::Success(bytes.value()[0]);
}

Result<std::uint16_t> CanonicalDecoder::ReadU16() noexcept {
    auto bytes = ReadFixed(2U);
    if (!bytes) return Result<std::uint16_t>::Failure(bytes.error());
    return Result<std::uint16_t>::Success(
        (static_cast<std::uint16_t>(bytes.value()[0]) << 8U) |
        static_cast<std::uint16_t>(bytes.value()[1]));
}

Result<std::uint32_t> CanonicalDecoder::ReadU32() noexcept {
    auto bytes = ReadFixed(4U);
    if (!bytes) return Result<std::uint32_t>::Failure(bytes.error());
    std::uint32_t value = 0U;
    for (const auto byte : bytes.value()) value = (value << 8U) | byte;
    return Result<std::uint32_t>::Success(value);
}

Result<std::uint64_t> CanonicalDecoder::ReadU64() noexcept {
    auto bytes = ReadFixed(8U);
    if (!bytes) return Result<std::uint64_t>::Failure(bytes.error());
    std::uint64_t value = 0U;
    for (const auto byte : bytes.value()) value = (value << 8U) | byte;
    return Result<std::uint64_t>::Success(value);
}

Result<CanonicalBytes> CanonicalDecoder::ReadVariable(std::size_t limit) noexcept {
    auto length = ReadU32();
    if (!length) return Result<CanonicalBytes>::Failure(length.error());
    if (length.value() > limit) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    if (length.value() > remaining()) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kTruncated));
    }
    try {
        CanonicalBytes value(
            input_.begin() + static_cast<std::ptrdiff_t>(offset_),
            input_.begin() + static_cast<std::ptrdiff_t>(offset_ + length.value()));
        offset_ += length.value();
        return Result<CanonicalBytes>::Success(std::move(value));
    } catch (const std::bad_alloc&) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
}

Result<void> CanonicalDecoder::RequireEnd() const noexcept {
    if (remaining() != 0U) {
        return Result<void>::Failure(MakeError(ErrorCode::kTrailingBytes));
    }
    return Result<void>::Success();
}

Result<SignedCommand> DecodeSignedCommand(
    std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() > limits::kMaxFrameBytes) {
        return Result<SignedCommand>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    CanonicalDecoder decoder(bytes);
    SignedCommand command{};
    auto version = decoder.ReadU16();
    auto chain = ReadFixedValue<32, ChainIdTag>(decoder);
    auto epoch = decoder.ReadU64();
    auto hand = decoder.ReadU64();
    auto signer = ReadFixedValue<32, ValidatorIdTag>(decoder);
    auto sequence = decoder.ReadU64();
    auto expiry = decoder.ReadU64();
    auto type = decoder.ReadU16();
    if (!version) return Result<SignedCommand>::Failure(version.error());
    if (!chain) return Result<SignedCommand>::Failure(chain.error());
    if (!epoch) return Result<SignedCommand>::Failure(epoch.error());
    if (!hand) return Result<SignedCommand>::Failure(hand.error());
    if (!signer) return Result<SignedCommand>::Failure(signer.error());
    if (!sequence) return Result<SignedCommand>::Failure(sequence.error());
    if (!expiry) return Result<SignedCommand>::Failure(expiry.error());
    if (!type) return Result<SignedCommand>::Failure(type.error());
    if (version.value() != kProtocolVersion.value()) {
        return Result<SignedCommand>::Failure(MakeError(ErrorCode::kInvalidVersion));
    }
    const auto command_type = static_cast<CommandType>(type.value());
    if (!IsKnownCommandType(command_type)) {
        return Result<SignedCommand>::Failure(MakeError(ErrorCode::kUnknownCommandType));
    }
    if (expiry.value() == 0U) {
        return Result<SignedCommand>::Failure(MakeError(ErrorCode::kNonCanonical));
    }
    const bool epoch_level = IsEpochLevelCommand(command_type);
    if ((epoch_level && hand.value() != 0U) || (!epoch_level && hand.value() == 0U)) {
        return Result<SignedCommand>::Failure(MakeError(ErrorCode::kInvalidHandBinding));
    }
    auto payload = decoder.ReadVariable(limits::kMaxCommandPayloadBytes);
    if (!payload) return Result<SignedCommand>::Failure(payload.error());
    auto signature = ReadFixedValue<64, Ed25519SignatureTag>(decoder);
    if (!signature) return Result<SignedCommand>::Failure(signature.error());
    auto end = decoder.RequireEnd();
    if (!end) return Result<SignedCommand>::Failure(end.error());

    command.protocol_version = ProtocolVersion{version.value()};
    command.chain_id = chain.value();
    command.epoch_id = EpochId{epoch.value()};
    command.hand_id = HandId{hand.value()};
    command.signer_id = signer.value();
    command.signer_sequence = Sequence{sequence.value()};
    command.expires_at_height = Height{expiry.value()};
    command.command_type = command_type;
    command.payload = std::move(payload.value());
    command.signature = signature.value();
    return Result<SignedCommand>::Success(std::move(command));
}

Result<PrivateEnvelope> DecodeSignedPrivateEnvelope(
    std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() > limits::kMaxFrameBytes) {
        return Result<PrivateEnvelope>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    CanonicalDecoder decoder(bytes);
    PrivateEnvelope envelope{};
    auto version = decoder.ReadU16();
    auto chain = ReadFixedValue<32, ChainIdTag>(decoder);
    auto epoch = decoder.ReadU64();
    auto hand = decoder.ReadU64();
    auto sender = ReadFixedValue<32, ValidatorIdTag>(decoder);
    auto recipient = ReadFixedValue<32, ValidatorIdTag>(decoder);
    auto sequence = decoder.ReadU64();
    auto related_hash = ReadFixedValue<32, Hash256Tag>(decoder);
    auto content_type = decoder.ReadU16();
    auto suite = decoder.ReadU16();
    if (!version) return Result<PrivateEnvelope>::Failure(version.error());
    if (!chain) return Result<PrivateEnvelope>::Failure(chain.error());
    if (!epoch) return Result<PrivateEnvelope>::Failure(epoch.error());
    if (!hand) return Result<PrivateEnvelope>::Failure(hand.error());
    if (!sender) return Result<PrivateEnvelope>::Failure(sender.error());
    if (!recipient) return Result<PrivateEnvelope>::Failure(recipient.error());
    if (!sequence) return Result<PrivateEnvelope>::Failure(sequence.error());
    if (!related_hash) return Result<PrivateEnvelope>::Failure(related_hash.error());
    if (!content_type) return Result<PrivateEnvelope>::Failure(content_type.error());
    if (!suite) return Result<PrivateEnvelope>::Failure(suite.error());
    if (version.value() != kProtocolVersion.value()) {
        return Result<PrivateEnvelope>::Failure(MakeError(ErrorCode::kInvalidVersion));
    }
    if (content_type.value() != static_cast<std::uint16_t>(PrivateContentType::kDkgShare) &&
        content_type.value() != static_cast<std::uint16_t>(PrivateContentType::kDecryptShare)) {
        return Result<PrivateEnvelope>::Failure(
            MakeError(ErrorCode::kUnknownPrivateContentType));
    }
    if (suite.value() != static_cast<std::uint16_t>(
            HpkeSuiteId::kX25519HkdfSha256ChaCha20Poly1305)) {
        return Result<PrivateEnvelope>::Failure(MakeError(ErrorCode::kUnknownHpkeSuite));
    }
    const auto decoded_content_type = static_cast<PrivateContentType>(content_type.value());
    const bool is_dkg = decoded_content_type == PrivateContentType::kDkgShare;
    if ((is_dkg && hand.value() != 0U) || (!is_dkg && hand.value() == 0U)) {
        return Result<PrivateEnvelope>::Failure(MakeError(ErrorCode::kInvalidHandBinding));
    }
    auto encapsulated = decoder.ReadVariable(limits::kMaxEncapsulatedKeyBytes);
    if (!encapsulated) return Result<PrivateEnvelope>::Failure(encapsulated.error());
    if (encapsulated.value().size() != limits::kX25519EncapsulatedKeyBytes) {
        return Result<PrivateEnvelope>::Failure(MakeError(ErrorCode::kInvalidLength));
    }
    auto ciphertext = decoder.ReadVariable(limits::kMaxCiphertextBytes);
    if (!ciphertext) return Result<PrivateEnvelope>::Failure(ciphertext.error());
    auto signature = ReadFixedValue<64, Ed25519SignatureTag>(decoder);
    if (!signature) return Result<PrivateEnvelope>::Failure(signature.error());
    auto end = decoder.RequireEnd();
    if (!end) return Result<PrivateEnvelope>::Failure(end.error());

    envelope.protocol_version = ProtocolVersion{version.value()};
    envelope.chain_id = chain.value();
    envelope.epoch_id = EpochId{epoch.value()};
    envelope.hand_id = HandId{hand.value()};
    envelope.sender_id = sender.value();
    envelope.recipient_id = recipient.value();
    envelope.sender_sequence = Sequence{sequence.value()};
    envelope.related_command_hash = related_hash.value();
    envelope.content_type = decoded_content_type;
    envelope.hpke_suite = static_cast<HpkeSuiteId>(suite.value());
    envelope.encapsulated_key = std::move(encapsulated.value());
    envelope.ciphertext = std::move(ciphertext.value());
    envelope.sender_signature = signature.value();
    return Result<PrivateEnvelope>::Success(std::move(envelope));
}

Result<EpochConfig> DecodeEpochConfig(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() > limits::kMaxFrameBytes) {
        return Result<EpochConfig>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    CanonicalDecoder decoder(bytes);
    EpochConfig config{};
    auto epoch = decoder.ReadU64();
    auto validator_count = decoder.ReadU32();
    if (!epoch) return Result<EpochConfig>::Failure(epoch.error());
    if (!validator_count) return Result<EpochConfig>::Failure(validator_count.error());
    if (validator_count.value() < limits::kMinValidators ||
        validator_count.value() > limits::kMaxValidators) {
        return Result<EpochConfig>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
    }
    try {
        config.validators.reserve(validator_count.value());
        for (std::uint32_t index = 0; index < validator_count.value(); ++index) {
            auto validator = ReadValidator(decoder);
            if (!validator) return Result<EpochConfig>::Failure(validator.error());
            config.validators.push_back(std::move(validator.value()));
        }
    } catch (const std::bad_alloc&) {
        return Result<EpochConfig>::Failure(MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<EpochConfig>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
    auto declared_count = decoder.ReadU8();
    auto max_byzantine = decoder.ReadU8();
    auto quorum = decoder.ReadU8();
    auto suite = decoder.ReadU16();
    auto root = ReadFixedValue<32, Hash256Tag>(decoder);
    auto joint = ReadFixedValue<33, CompressedSecp256k1PointTag>(decoder);
    auto share_count = decoder.ReadU32();
    if (!declared_count) return Result<EpochConfig>::Failure(declared_count.error());
    if (!max_byzantine) return Result<EpochConfig>::Failure(max_byzantine.error());
    if (!quorum) return Result<EpochConfig>::Failure(quorum.error());
    if (!suite) return Result<EpochConfig>::Failure(suite.error());
    if (!root) return Result<EpochConfig>::Failure(root.error());
    if (!joint) return Result<EpochConfig>::Failure(joint.error());
    if (!share_count) return Result<EpochConfig>::Failure(share_count.error());
    if (share_count.value() != validator_count.value()) {
        return Result<EpochConfig>::Failure(MakeError(ErrorCode::kInvalidEpochConfig));
    }
    try {
        config.verification_shares.reserve(share_count.value());
        for (std::uint32_t index = 0; index < share_count.value(); ++index) {
            auto share = ReadFixedValue<33, CompressedSecp256k1PointTag>(decoder);
            if (!share) return Result<EpochConfig>::Failure(share.error());
            config.verification_shares.push_back(share.value());
        }
    } catch (const std::bad_alloc&) {
        return Result<EpochConfig>::Failure(MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<EpochConfig>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
    auto set_hash = ReadFixedValue<32, Hash256Tag>(decoder);
    auto activation = decoder.ReadU64();
    if (!set_hash) return Result<EpochConfig>::Failure(set_hash.error());
    if (!activation) return Result<EpochConfig>::Failure(activation.error());
    auto end = decoder.RequireEnd();
    if (!end) return Result<EpochConfig>::Failure(end.error());

    config.epoch_id = EpochId{epoch.value()};
    config.validator_count = declared_count.value();
    config.max_byzantine = max_byzantine.value();
    config.quorum = quorum.value();
    config.crypto_suite_id = suite.value();
    config.dkg_transcript_root = root.value();
    config.joint_public_key = joint.value();
    config.validator_set_hash = set_hash.value();
    config.activation_height = Height{activation.value()};
    const auto valid = ValidateEpochConfig(config);
    if (!valid) return Result<EpochConfig>::Failure(valid.error());
    return Result<EpochConfig>::Success(std::move(config));
}

} // namespace mpv2::protocol
