#pragma once

#include "protocol/v2/ErrorCode.h"
#include "protocol/v2/Result.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

namespace mpv2::protocol {

template <typename Tag, typename UInt>
class StrongUInt {
    static_assert(std::is_unsigned_v<UInt>);

public:
    using value_type = UInt;

    constexpr StrongUInt() noexcept = default;
    explicit constexpr StrongUInt(UInt value) noexcept : value_(value) {}

    [[nodiscard]] constexpr UInt value() const noexcept { return value_; }
    constexpr auto operator<=>(const StrongUInt&) const noexcept = default;

private:
    UInt value_{0};
};

template <typename Tag, std::size_t Size>
struct FixedBytes {
    std::array<std::uint8_t, Size> bytes{};
    [[nodiscard]] constexpr bool operator==(const FixedBytes& other) const noexcept {
        return bytes == other.bytes;
    }
    [[nodiscard]] constexpr bool operator<(const FixedBytes& other) const noexcept {
        return bytes < other.bytes;
    }
};

struct ProtocolVersionTag;
struct EpochIdTag;
struct HandIdTag;
struct HeightTag;
struct SequenceTag;
struct ChipAmountTag;
struct SeatIdTag;
struct CardIndexTag;
struct DeckPositionTag;
struct BlockCountTag;

using ProtocolVersion = StrongUInt<ProtocolVersionTag, std::uint16_t>;
using EpochId = StrongUInt<EpochIdTag, std::uint64_t>;
using HandId = StrongUInt<HandIdTag, std::uint64_t>;
using Height = StrongUInt<HeightTag, std::uint64_t>;
using Sequence = StrongUInt<SequenceTag, std::uint64_t>;
using ChipAmount = StrongUInt<ChipAmountTag, std::uint64_t>;
using SeatId = StrongUInt<SeatIdTag, std::uint8_t>;
using CardIndex = StrongUInt<CardIndexTag, std::uint8_t>;
using DeckPosition = StrongUInt<DeckPositionTag, std::uint8_t>;
using BlockCount = StrongUInt<BlockCountTag, std::uint64_t>;

inline constexpr ProtocolVersion kProtocolVersion{2};

struct ChainIdTag;
struct ValidatorIdTag;
struct Hash256Tag;
struct DeckIdTag;
struct Ed25519PublicKeyTag;
struct Ed25519SignatureTag;
struct CompressedSecp256k1PointTag;
struct TransportPublicKeyTag;
struct HpkePublicKeyTag;

using ChainId = FixedBytes<ChainIdTag, 32>;
using ValidatorId = FixedBytes<ValidatorIdTag, 32>;
using Hash256 = FixedBytes<Hash256Tag, 32>;
using DeckId = FixedBytes<DeckIdTag, 32>;
using Ed25519PublicKey = FixedBytes<Ed25519PublicKeyTag, 32>;
using Ed25519Signature = FixedBytes<Ed25519SignatureTag, 64>;
using CompressedSecp256k1Point = FixedBytes<CompressedSecp256k1PointTag, 33>;
using TransportPublicKey = FixedBytes<TransportPublicKeyTag, 32>;
using HpkePublicKey = FixedBytes<HpkePublicKeyTag, 32>;
using CanonicalBytes = std::vector<std::uint8_t>;

[[nodiscard]] inline Result<ChipAmount> CheckedAdd(
    ChipAmount left,
    ChipAmount right) noexcept {
    if (right.value() > std::numeric_limits<std::uint64_t>::max() - left.value()) {
        return Result<ChipAmount>::Failure(MakeError(ErrorCode::kArithmeticOverflow));
    }
    return Result<ChipAmount>::Success(ChipAmount{left.value() + right.value()});
}

[[nodiscard]] inline Result<ChipAmount> CheckedSubtract(
    ChipAmount left,
    ChipAmount right) noexcept {
    if (right.value() > left.value()) {
        return Result<ChipAmount>::Failure(MakeError(ErrorCode::kArithmeticOverflow));
    }
    return Result<ChipAmount>::Success(ChipAmount{left.value() - right.value()});
}

[[nodiscard]] inline Result<ChipAmount> CheckedMultiply(
    ChipAmount left,
    std::uint64_t multiplier) noexcept {
    if (multiplier != 0U &&
        left.value() > std::numeric_limits<std::uint64_t>::max() / multiplier) {
        return Result<ChipAmount>::Failure(MakeError(ErrorCode::kArithmeticOverflow));
    }
    return Result<ChipAmount>::Success(ChipAmount{left.value() * multiplier});
}

[[nodiscard]] inline Result<Height> CheckedAdd(
    Height height,
    BlockCount blocks) noexcept {
    if (blocks.value() > std::numeric_limits<std::uint64_t>::max() - height.value()) {
        return Result<Height>::Failure(MakeError(ErrorCode::kArithmeticOverflow));
    }
    return Result<Height>::Success(Height{height.value() + blocks.value()});
}

} // namespace mpv2::protocol
