#include "FakeCardSource.h"

namespace mpv2::poker::test {

FakeCardSource::FakeCardSource(std::uint8_t marker) noexcept {
    deck_id_.bytes.fill(marker);
    refs_.reserve(protocol::limits::kDeckCards);
    for (std::size_t index = 0; index < protocol::limits::kDeckCards; ++index) {
        protocol::Hash256 hash{};
        hash.bytes.fill(static_cast<std::uint8_t>(index + 1U));
        refs_.push_back(protocol::CardRef{
            deck_id_,
            protocol::DeckPosition{static_cast<std::uint8_t>(index)},
            hash,
        });
    }
}

RevealedCard FakeCardSource::Reveal(
    const protocol::CardRef& ref,
    std::uint8_t decoded_index) const noexcept {
    return RevealedCard{ref, protocol::CardIndex{decoded_index}};
}

DeckFinalized FakeCardSource::Finalized() const {
    protocol::Hash256 artifact{};
    artifact.bytes.fill(0xA5U);
    return DeckFinalized{deck_id_, refs_, artifact};
}

} // namespace mpv2::poker::test
