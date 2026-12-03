#pragma once

#include <cstddef>

namespace mpv2::protocol::limits {

inline constexpr std::size_t kMaxFrameBytes = 256U * 1024U;
inline constexpr std::size_t kMaxBlockBytes = 2U * 1024U * 1024U;
inline constexpr std::size_t kMaxCommandPayloadBytes = 128U * 1024U;
inline constexpr std::size_t kMaxEncapsulatedKeyBytes = 64U;
inline constexpr std::size_t kX25519EncapsulatedKeyBytes = 32U;
inline constexpr std::size_t kMaxCiphertextBytes = 192U * 1024U;
inline constexpr std::size_t kMinValidators = 4U;
inline constexpr std::size_t kMaxValidators = 10U;
inline constexpr std::size_t kDeckCards = 52U;
inline constexpr std::size_t kHoleCardsPerSeat = 2U;
inline constexpr std::size_t kBoardCards = 5U;
inline constexpr std::size_t kBurnCards = 3U;
inline constexpr std::size_t kMaxPots = kMaxValidators;
inline constexpr std::size_t kMaxTableStateBytes = 64U * 1024U;

} // namespace mpv2::protocol::limits
