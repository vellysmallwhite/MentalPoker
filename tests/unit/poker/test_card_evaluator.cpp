#include "PokerTestSupport.h"

#include "poker/CardLayout.h"
#include "poker/HandEvaluator.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace mpv2::poker::test {
namespace {

protocol::CardIndex Card(CardSuit suit, std::uint8_t rank) {
    auto card = EncodeCardIndex(suit, rank);
    REQUIRE(card);
    return card.value();
}

HandValue Evaluate(std::array<protocol::CardIndex, 7U> cards) {
    auto value = EvaluateSevenCards(cards);
    REQUIRE(value);
    return value.value();
}

} // namespace

TEST_CASE("v2 card indexes preserve the frozen v1 suit and rank table") {
    for (std::uint8_t suit = 0U; suit < 4U; ++suit) {
        for (std::uint8_t rank = 1U; rank <= 13U; ++rank) {
            const auto expected = static_cast<std::uint8_t>(suit * 13U + rank - 1U);
            auto encoded = EncodeCardIndex(static_cast<CardSuit>(suit), rank);
            REQUIRE(encoded);
            REQUIRE(encoded.value().value() == expected);
            auto decoded = DecodeCardIndex(encoded.value());
            REQUIRE(decoded);
            REQUIRE(static_cast<std::uint8_t>(decoded.value().suit) == suit);
            REQUIRE(decoded.value().legacy_rank == rank);
            REQUIRE(decoded.value().evaluation_rank == (rank == 1U ? 14U : rank));
        }
    }
    REQUIRE_FALSE(DecodeCardIndex(protocol::CardIndex{52U}));
}

TEST_CASE("seven card evaluator covers every category and exactly 21 combinations") {
    using enum CardSuit;
    const std::array cases{
        std::pair{HandCategory::kStraightFlush,
                  std::array{Card(kHearts, 1), Card(kHearts, 13), Card(kHearts, 12),
                             Card(kHearts, 11), Card(kHearts, 10), Card(kClubs, 2),
                             Card(kDiamonds, 3)}},
        std::pair{HandCategory::kFourOfAKind,
                  std::array{Card(kHearts, 1), Card(kDiamonds, 1), Card(kClubs, 1),
                             Card(kSpades, 1), Card(kHearts, 13), Card(kClubs, 2),
                             Card(kDiamonds, 3)}},
        std::pair{HandCategory::kFullHouse,
                  std::array{Card(kHearts, 1), Card(kDiamonds, 1), Card(kSpades, 1),
                             Card(kHearts, 13), Card(kDiamonds, 13), Card(kClubs, 2),
                             Card(kDiamonds, 3)}},
        std::pair{HandCategory::kFlush,
                  std::array{Card(kHearts, 1), Card(kHearts, 11), Card(kHearts, 8),
                             Card(kHearts, 4), Card(kHearts, 2), Card(kClubs, 13),
                             Card(kDiamonds, 12)}},
        std::pair{HandCategory::kStraight,
                  std::array{Card(kHearts, 1), Card(kDiamonds, 13), Card(kClubs, 12),
                             Card(kSpades, 11), Card(kHearts, 10), Card(kClubs, 2),
                             Card(kDiamonds, 3)}},
        std::pair{HandCategory::kThreeOfAKind,
                  std::array{Card(kHearts, 1), Card(kDiamonds, 1), Card(kSpades, 1),
                             Card(kHearts, 13), Card(kDiamonds, 12), Card(kClubs, 7),
                             Card(kDiamonds, 2)}},
        std::pair{HandCategory::kTwoPair,
                  std::array{Card(kHearts, 1), Card(kDiamonds, 1), Card(kHearts, 13),
                             Card(kDiamonds, 13), Card(kClubs, 12), Card(kSpades, 7),
                             Card(kDiamonds, 2)}},
        std::pair{HandCategory::kOnePair,
                  std::array{Card(kHearts, 1), Card(kDiamonds, 1), Card(kHearts, 13),
                             Card(kDiamonds, 12), Card(kClubs, 9), Card(kSpades, 7),
                             Card(kDiamonds, 2)}},
        std::pair{HandCategory::kHighCard,
                  std::array{Card(kHearts, 1), Card(kDiamonds, 13), Card(kClubs, 12),
                             Card(kSpades, 9), Card(kHearts, 7), Card(kClubs, 4),
                             Card(kDiamonds, 2)}},
    };
    for (const auto& [category, cards] : cases) {
        std::size_t combinations = 0U;
        auto value = EvaluateSevenCards(cards, &combinations);
        REQUIRE(value);
        CHECK(value.value().category == category);
        CHECK(combinations == 21U);
    }
}

TEST_CASE("wheel straight and complete kicker ordering are deterministic") {
    using enum CardSuit;
    const auto wheel = Evaluate({
        Card(kHearts, 1), Card(kDiamonds, 2), Card(kClubs, 3), Card(kSpades, 4),
        Card(kHearts, 5), Card(kClubs, 9), Card(kDiamonds, 13)});
    REQUIRE(wheel.category == HandCategory::kStraight);
    REQUIRE(wheel.tiebreak[0] == 5U);

    const auto ace_king = Evaluate({
        Card(kHearts, 1), Card(kDiamonds, 1), Card(kClubs, 13), Card(kSpades, 12),
        Card(kHearts, 9), Card(kClubs, 7), Card(kDiamonds, 2)});
    const auto ace_queen = Evaluate({
        Card(kClubs, 1), Card(kSpades, 1), Card(kHearts, 12), Card(kDiamonds, 11),
        Card(kClubs, 9), Card(kSpades, 7), Card(kHearts, 2)});
    REQUIRE(ace_king > ace_queen);
}

TEST_CASE("evaluator rejects duplicate decoded cards") {
    using enum CardSuit;
    const auto ace = Card(kHearts, 1);
    auto result = EvaluateSevenCards({
        ace, ace, Card(kDiamonds, 2), Card(kClubs, 3), Card(kSpades, 4),
        Card(kHearts, 5), Card(kDiamonds, 6)});
    REQUIRE_FALSE(result);
    REQUIRE(result.error().code == protocol::ErrorCode::kFsmDuplicateCard);
}

} // namespace mpv2::poker::test
