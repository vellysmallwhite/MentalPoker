#pragma once

#include "poker/PokerTypes.h"
#include "protocol/v2/Result.h"

#include <array>
#include <cstddef>

namespace mpv2::poker {

[[nodiscard]] protocol::Result<HandValue> EvaluateSevenCards(
    const std::array<protocol::CardIndex, 7U>& cards,
    std::size_t* combinations_evaluated = nullptr) noexcept;

} // namespace mpv2::poker
