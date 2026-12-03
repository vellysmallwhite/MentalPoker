#pragma once

#include "protocol/v2/Command.h"
#include "protocol/v2/EpochConfig.h"
#include "protocol/v2/PrivateEnvelope.h"
#include "protocol/v2/Result.h"

#include <cstdint>
#include <span>
#include <utility>

namespace mpv2::protocol {

class CanonicalEncoder {
public:
    explicit CanonicalEncoder(std::size_t maximum_size) noexcept;

    [[nodiscard]] bool AppendU8(std::uint8_t value) noexcept;
    [[nodiscard]] bool AppendU16(std::uint16_t value) noexcept;
    [[nodiscard]] bool AppendU32(std::uint32_t value) noexcept;
    [[nodiscard]] bool AppendU64(std::uint64_t value) noexcept;
    [[nodiscard]] bool AppendFixed(std::span<const std::uint8_t> bytes) noexcept;
    [[nodiscard]] bool AppendVariable(
        std::span<const std::uint8_t> bytes,
        std::size_t field_limit) noexcept;

    [[nodiscard]] CanonicalBytes&& Take() noexcept { return std::move(bytes_); }
    [[nodiscard]] bool ok() const noexcept { return error_.code == ErrorCode::kOk; }
    [[nodiscard]] ProtocolError error() const noexcept { return error_; }

private:
    [[nodiscard]] bool ReserveFor(std::size_t count) noexcept;

    CanonicalBytes bytes_{};
    std::size_t maximum_size_;
    ProtocolError error_{};
};

[[nodiscard]] Result<CanonicalBytes> EncodeUnsignedCommand(
    const SignedCommand& command) noexcept;
[[nodiscard]] Result<CanonicalBytes> EncodeSignedCommand(
    const SignedCommand& command) noexcept;

[[nodiscard]] Result<CanonicalBytes> EncodeUnsignedPrivateEnvelope(
    const PrivateEnvelope& envelope) noexcept;
[[nodiscard]] Result<CanonicalBytes> EncodeSignedPrivateEnvelope(
    const PrivateEnvelope& envelope) noexcept;

[[nodiscard]] Result<CanonicalBytes> EncodeEpochConfig(
    const EpochConfig& config) noexcept;

} // namespace mpv2::protocol
