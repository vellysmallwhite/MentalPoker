#include "protocol/v2/PokerPayload.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(
    const std::uint8_t* data,
    std::size_t size) {
    if (size == 0U) return 0;
    constexpr std::array types{
        mpv2::protocol::CommandType::kStartHand,
        mpv2::protocol::CommandType::kPlayerAction,
        mpv2::protocol::CommandType::kTimeoutAction,
        mpv2::protocol::CommandType::kShowdownReveal,
        mpv2::protocol::CommandType::kMuck,
        mpv2::protocol::CommandType::kSettlement,
        mpv2::protocol::CommandType::kAbortHand,
    };
    const auto type = types[data[0] % types.size()];
    const auto decoded = mpv2::protocol::DecodePokerPayload(
        type, std::span<const std::uint8_t>{data + 1U, size - 1U});
    (void)decoded;
    return 0;
}
