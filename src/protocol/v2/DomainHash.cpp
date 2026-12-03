#include "protocol/v2/DomainHash.h"

#include "protocol/v2/CanonicalEncoder.h"
#include "protocol/v2/Limits.h"

#include <sodium.h>

#include <new>

namespace mpv2::protocol {
namespace {

Result<CanonicalBytes> PrefixDomain(
    std::string_view domain,
    CanonicalBytes canonical) noexcept {
    if (domain.size() > limits::kMaxFrameBytes ||
        canonical.size() > limits::kMaxFrameBytes - domain.size()) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    try {
        CanonicalBytes result;
        result.reserve(domain.size() + canonical.size());
        result.insert(result.end(), domain.begin(), domain.end());
        result.insert(result.end(), canonical.begin(), canonical.end());
        return Result<CanonicalBytes>::Success(std::move(result));
    } catch (const std::bad_alloc&) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<CanonicalBytes>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }
}

} // namespace

Result<Hash256> DomainSeparatedHash(
    std::string_view domain,
    std::span<const std::uint8_t> canonical_bytes) noexcept {
    if (sodium_init() < 0) {
        return Result<Hash256>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    Hash256 result{};
    crypto_hash_sha256_state state{};
    if (crypto_hash_sha256_init(&state) != 0 ||
        crypto_hash_sha256_update(
            &state,
            reinterpret_cast<const unsigned char*>(domain.data()),
            domain.size()) != 0) {
        return Result<Hash256>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    if (!canonical_bytes.empty() &&
        crypto_hash_sha256_update(
            &state, canonical_bytes.data(), canonical_bytes.size()) != 0) {
        return Result<Hash256>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    if (crypto_hash_sha256_final(&state, result.bytes.data()) != 0) {
        return Result<Hash256>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    return Result<Hash256>::Success(result);
}

Result<CanonicalBytes> CommandSignBytes(const SignedCommand& command) noexcept {
    auto canonical = EncodeUnsignedCommand(command);
    if (!canonical) return canonical;
    return PrefixDomain(kCommandDomain, std::move(canonical.value()));
}

Result<Hash256> CommandHash(const SignedCommand& command) noexcept {
    auto canonical = EncodeSignedCommand(command);
    if (!canonical) return Result<Hash256>::Failure(canonical.error());
    return DomainSeparatedHash(kCommandDomain, canonical.value());
}

Result<CanonicalBytes> PrivateEnvelopeSignBytes(
    const PrivateEnvelope& envelope) noexcept {
    auto canonical = EncodeUnsignedPrivateEnvelope(envelope);
    if (!canonical) return canonical;
    return PrefixDomain(kPrivateEnvelopeDomain, std::move(canonical.value()));
}

Result<Hash256> PrivateEnvelopeReceiptHash(
    const PrivateEnvelope& envelope) noexcept {
    auto canonical = EncodeSignedPrivateEnvelope(envelope);
    if (!canonical) return Result<Hash256>::Failure(canonical.error());
    return DomainSeparatedHash(kReceiptDomain, canonical.value());
}

} // namespace mpv2::protocol
