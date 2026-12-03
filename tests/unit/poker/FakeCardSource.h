#pragma once

#include "poker/PokerCommand.h"
#include "protocol/v2/Limits.h"

#include <vector>

namespace mpv2::poker::test {

class FakeCardSource {
public:
    explicit FakeCardSource(std::uint8_t marker = 0x42U) noexcept;

    [[nodiscard]] const protocol::DeckId& deck_id() const noexcept {
        return deck_id_;
    }
    [[nodiscard]] const std::vector<protocol::CardRef>& refs() const noexcept {
        return refs_;
    }
    [[nodiscard]] RevealedCard Reveal(
        const protocol::CardRef& ref,
        std::uint8_t decoded_index) const noexcept;
    [[nodiscard]] DeckFinalized Finalized() const;

private:
    protocol::DeckId deck_id_{};
    std::vector<protocol::CardRef> refs_{};
};

} // namespace mpv2::poker::test
