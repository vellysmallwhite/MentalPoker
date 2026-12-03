#pragma once

#include "protocol/v2/Command.h"
#include "protocol/v2/EpochConfig.h"
#include "protocol/v2/PrivateEnvelope.h"
#include "protocol/v2/Result.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace mpv2::protocol {

class CanonicalDecoder {
public:
    explicit CanonicalDecoder(std::span<const std::uint8_t> input) noexcept;

    [[nodiscard]] Result<std::uint8_t> ReadU8() noexcept;
    [[nodiscard]] Result<std::uint16_t> ReadU16() noexcept;
    [[nodiscard]] Result<std::uint32_t> ReadU32() noexcept;
    [[nodiscard]] Result<std::uint64_t> ReadU64() noexcept;
    [[nodiscard]] Result<std::span<const std::uint8_t>> ReadFixed(
        std::size_t size) noexcept;
    [[nodiscard]] Result<CanonicalBytes> ReadVariable(std::size_t limit) noexcept;
    [[nodiscard]] Result<void> RequireEnd() const noexcept;
    [[nodiscard]] std::size_t remaining() const noexcept;

private:
    std::span<const std::uint8_t> input_;
    std::size_t offset_{0};
};

[[nodiscard]] Result<SignedCommand> DecodeSignedCommand(
    std::span<const std::uint8_t> bytes) noexcept;
[[nodiscard]] Result<PrivateEnvelope> DecodeSignedPrivateEnvelope(
    std::span<const std::uint8_t> bytes) noexcept;
[[nodiscard]] Result<EpochConfig> DecodeEpochConfig(
    std::span<const std::uint8_t> bytes) noexcept;

} // namespace mpv2::protocol
