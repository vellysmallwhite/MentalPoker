#pragma once

#include "poker/PokerTypes.h"
#include "protocol/v2/Command.h"
#include "protocol/v2/Result.h"

#include <variant>
#include <vector>

namespace mpv2::poker {

struct DecodedSignedPokerCommand {
    protocol::ValidatorId signer_id{};
    protocol::HandId hand_id{};
    protocol::DecodedPokerPayload payload{};

    bool operator==(const DecodedSignedPokerCommand&) const = default;
};

struct DeckFinalized {
    protocol::DeckId deck_id{};
    std::vector<protocol::CardRef> ordered_refs{};
    protocol::Hash256 artifact_hash{};

    bool operator==(const DeckFinalized&) const = default;
};

struct DealCommitted {
    bool operator==(const DealCommitted&) const = default;
};

struct PrivateDealReady {
    protocol::Hash256 receipt_root{};

    bool operator==(const PrivateDealReady&) const = default;
};

struct PublicCardsRecovered {
    std::vector<RevealedCard> cards{};
    protocol::Hash256 artifact_hash{};

    bool operator==(const PublicCardsRecovered&) const = default;
};

struct ShowdownCardsRecovered {
    protocol::SeatId seat_id{};
    std::array<RevealedCard, 2U> cards{};
    protocol::Hash256 artifact_hash{};

    bool operator==(const ShowdownCardsRecovered&) const = default;
};

struct FatalCryptoInvariant {
    FatalInvariantReason reason{FatalInvariantReason::kInvalidCryptoArtifact};
    protocol::Hash256 artifact_hash{};

    bool operator==(const FatalCryptoInvariant&) const = default;
};

using VerifiedPokerEventBody = std::variant<
    DeckFinalized,
    DealCommitted,
    PrivateDealReady,
    PublicCardsRecovered,
    ShowdownCardsRecovered,
    FatalCryptoInvariant>;

struct VerifiedPokerEvent {
    protocol::HandId hand_id{};
    VerifiedPokerEventBody body{};

    bool operator==(const VerifiedPokerEvent&) const = default;
};

using PokerCommand = std::variant<DecodedSignedPokerCommand, VerifiedPokerEvent>;

[[nodiscard]] protocol::Result<DecodedSignedPokerCommand> DecodeSignedPokerCommand(
    const protocol::SignedCommand& command) noexcept;

} // namespace mpv2::poker
