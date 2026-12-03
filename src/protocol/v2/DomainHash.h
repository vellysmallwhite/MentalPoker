#pragma once

#include "protocol/v2/Command.h"
#include "protocol/v2/PrivateEnvelope.h"
#include "protocol/v2/Result.h"

#include <span>
#include <string_view>

namespace mpv2::protocol {

inline constexpr std::string_view kCommandDomain = "MPV2/COMMAND";
inline constexpr std::string_view kPrivateEnvelopeDomain = "MPV2/PRIVATE_ENVELOPE";
inline constexpr std::string_view kReceiptDomain = "MPV2/RECEIPT";
inline constexpr std::string_view kEpochDomain = "MPV2/EPOCH";
inline constexpr std::string_view kStateDomain = "MPV2/STATE";

[[nodiscard]] Result<Hash256> DomainSeparatedHash(
    std::string_view domain,
    std::span<const std::uint8_t> canonical_bytes) noexcept;
[[nodiscard]] Result<CanonicalBytes> CommandSignBytes(
    const SignedCommand& command) noexcept;
[[nodiscard]] Result<Hash256> CommandHash(const SignedCommand& command) noexcept;
[[nodiscard]] Result<CanonicalBytes> PrivateEnvelopeSignBytes(
    const PrivateEnvelope& envelope) noexcept;
[[nodiscard]] Result<Hash256> PrivateEnvelopeReceiptHash(
    const PrivateEnvelope& envelope) noexcept;

} // namespace mpv2::protocol
