#include "poker/HandEvaluator.h"

#include "poker/CardLayout.h"

#include <algorithm>
#include <array>

namespace mpv2::poker {
namespace {

HandValue EvaluateFive(const std::array<DecodedCard, 5U>& cards) noexcept {
    std::array<std::uint8_t, 15U> counts{};
    std::array<std::uint8_t, 5U> ranks{};
    bool flush = true;
    for (std::size_t index = 0; index < cards.size(); ++index) {
        ranks[index] = cards[index].evaluation_rank;
        ++counts[ranks[index]];
        if (index != 0U && cards[index].suit != cards[0].suit) flush = false;
    }
    std::sort(ranks.begin(), ranks.end(), std::greater<>());

    std::uint8_t straight_high = 0U;
    std::uint8_t run = 0U;
    for (std::uint8_t rank = 2U; rank <= 14U; ++rank) {
        if (counts[rank] != 0U) {
            ++run;
            if (run >= 5U) straight_high = rank;
        } else {
            run = 0U;
        }
    }
    if (counts[14U] != 0U && counts[2U] != 0U && counts[3U] != 0U &&
        counts[4U] != 0U && counts[5U] != 0U) {
        straight_high = std::max<std::uint8_t>(straight_high, 5U);
    }

    std::uint8_t four = 0U;
    std::uint8_t three = 0U;
    std::array<std::uint8_t, 2U> pairs{};
    std::size_t pair_count = 0U;
    for (std::uint8_t rank = 14U; rank >= 2U; --rank) {
        if (counts[rank] == 4U) four = rank;
        if (counts[rank] == 3U && three == 0U) three = rank;
        if (counts[rank] == 2U && pair_count < pairs.size()) {
            pairs[pair_count++] = rank;
        }
        if (rank == 2U) break;
    }

    HandValue value{};
    if (flush && straight_high != 0U) {
        value.category = HandCategory::kStraightFlush;
        value.tiebreak[0] = straight_high;
        return value;
    }
    if (four != 0U) {
        value.category = HandCategory::kFourOfAKind;
        value.tiebreak[0] = four;
        for (const auto rank : ranks) {
            if (rank != four) {
                value.tiebreak[1] = rank;
                break;
            }
        }
        return value;
    }
    if (three != 0U && pair_count != 0U) {
        value.category = HandCategory::kFullHouse;
        value.tiebreak[0] = three;
        value.tiebreak[1] = pairs[0];
        return value;
    }
    if (flush) {
        value.category = HandCategory::kFlush;
        value.tiebreak = ranks;
        return value;
    }
    if (straight_high != 0U) {
        value.category = HandCategory::kStraight;
        value.tiebreak[0] = straight_high;
        return value;
    }
    if (three != 0U) {
        value.category = HandCategory::kThreeOfAKind;
        value.tiebreak[0] = three;
        std::size_t output = 1U;
        for (const auto rank : ranks) {
            if (rank != three && output < 3U) value.tiebreak[output++] = rank;
        }
        return value;
    }
    if (pair_count >= 2U) {
        value.category = HandCategory::kTwoPair;
        value.tiebreak[0] = pairs[0];
        value.tiebreak[1] = pairs[1];
        for (const auto rank : ranks) {
            if (rank != pairs[0] && rank != pairs[1]) {
                value.tiebreak[2] = rank;
                break;
            }
        }
        return value;
    }
    if (pair_count == 1U) {
        value.category = HandCategory::kOnePair;
        value.tiebreak[0] = pairs[0];
        std::size_t output = 1U;
        for (const auto rank : ranks) {
            if (rank != pairs[0] && output < 4U) value.tiebreak[output++] = rank;
        }
        return value;
    }
    value.category = HandCategory::kHighCard;
    value.tiebreak = ranks;
    return value;
}

} // namespace

protocol::Result<HandValue> EvaluateSevenCards(
    const std::array<protocol::CardIndex, 7U>& cards,
    std::size_t* combinations_evaluated) noexcept {
    std::array<DecodedCard, 7U> decoded{};
    for (std::size_t index = 0; index < cards.size(); ++index) {
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (cards[index] == cards[earlier]) {
                return protocol::Result<HandValue>::Failure(
                    protocol::MakeError(protocol::ErrorCode::kFsmDuplicateCard));
            }
        }
        auto card = DecodeCardIndex(cards[index]);
        if (!card) return protocol::Result<HandValue>::Failure(card.error());
        decoded[index] = card.value();
    }

    HandValue best{};
    bool have_best = false;
    std::size_t count = 0U;
    for (std::size_t a = 0; a < 3U; ++a) {
        for (std::size_t b = a + 1U; b < 4U; ++b) {
            for (std::size_t c = b + 1U; c < 5U; ++c) {
                for (std::size_t d = c + 1U; d < 6U; ++d) {
                    for (std::size_t e = d + 1U; e < 7U; ++e) {
                        const auto value = EvaluateFive(
                            {decoded[a], decoded[b], decoded[c], decoded[d], decoded[e]});
                        if (!have_best || value > best) {
                            best = value;
                            have_best = true;
                        }
                        ++count;
                    }
                }
            }
        }
    }
    if (combinations_evaluated != nullptr) *combinations_evaluated = count;
    if (count != 21U || !have_best) {
        return protocol::Result<HandValue>::Failure(
            protocol::MakeError(protocol::ErrorCode::kFsmInvariantViolation));
    }
    return protocol::Result<HandValue>::Success(best);
}

} // namespace mpv2::poker
