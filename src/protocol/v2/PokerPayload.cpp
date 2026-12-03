#include "protocol/v2/PokerPayload.h"

#include "protocol/v2/CanonicalDecoder.h"
#include "protocol/v2/CanonicalEncoder.h"
#include "protocol/v2/Limits.h"

#include <algorithm>
#include <new>
#include <type_traits>

namespace mpv2::protocol {
namespace {

constexpr std::size_t kMaxPayloadBytes = 4096U;

bool AppendCardRef(CanonicalEncoder& encoder, const CardRef& ref) noexcept {
    if (ref.deck_position.value() >= limits::kDeckCards) return false;
    return encoder.AppendFixed(ref.deck_id.bytes) &&
           encoder.AppendU8(ref.deck_position.value()) &&
           encoder.AppendFixed(ref.ciphertext_hash.bytes);
}

Result<CardRef> ReadCardRef(CanonicalDecoder& decoder) noexcept {
    auto deck = decoder.ReadFixed(32U);
    auto position = decoder.ReadU8();
    auto hash = decoder.ReadFixed(32U);
    if (!deck) return Result<CardRef>::Failure(deck.error());
    if (!position) return Result<CardRef>::Failure(position.error());
    if (!hash) return Result<CardRef>::Failure(hash.error());
    if (position.value() >= limits::kDeckCards) {
        return Result<CardRef>::Failure(MakeError(ErrorCode::kFsmInvalidPayload));
    }
    CardRef ref{};
    std::copy(deck.value().begin(), deck.value().end(), ref.deck_id.bytes.begin());
    ref.deck_position = DeckPosition{position.value()};
    std::copy(hash.value().begin(), hash.value().end(), ref.ciphertext_hash.bytes.begin());
    return Result<CardRef>::Success(ref);
}

bool AppendSortedStartingSeats(
    CanonicalEncoder& encoder,
    const std::vector<StartingSeat>& seats) noexcept {
    if (seats.size() < 2U || seats.size() > limits::kMaxValidators ||
        !encoder.AppendU32(static_cast<std::uint32_t>(seats.size()))) {
        return false;
    }
    std::uint8_t previous = 0U;
    bool first = true;
    for (const auto& seat : seats) {
        if ((!first && seat.seat_id.value() <= previous) ||
            seat.seat_id.value() >= limits::kMaxValidators ||
            seat.starting_stack.value() == 0U) {
            return false;
        }
        first = false;
        previous = seat.seat_id.value();
        if (!encoder.AppendU8(seat.seat_id.value()) ||
            !encoder.AppendU64(seat.starting_stack.value())) {
            return false;
        }
    }
    return true;
}

bool AppendSortedPayouts(
    CanonicalEncoder& encoder,
    const std::vector<Payout>& payouts) noexcept {
    if (payouts.size() < limits::kMinValidators ||
        payouts.size() > limits::kMaxValidators ||
        !encoder.AppendU32(static_cast<std::uint32_t>(payouts.size()))) {
        return false;
    }
    for (std::size_t index = 0; index < payouts.size(); ++index) {
        if (payouts[index].seat_id.value() != index ||
            !encoder.AppendU8(payouts[index].seat_id.value()) ||
            !encoder.AppendU64(payouts[index].amount.value())) {
            return false;
        }
    }
    return true;
}

template <typename T>
Result<DecodedPokerPayload> FinishPayload(
    CanonicalDecoder& decoder,
    T payload) noexcept {
    auto end = decoder.RequireEnd();
    if (!end) return Result<DecodedPokerPayload>::Failure(end.error());
    return Result<DecodedPokerPayload>::Success(
        DecodedPokerPayload{std::move(payload)});
}

} // namespace

Result<CanonicalBytes> EncodePokerPayload(
    const DecodedPokerPayload& payload) noexcept {
    CanonicalEncoder encoder{kMaxPayloadBytes};
    const bool valid = std::visit(
        [&encoder](const auto& value) noexcept {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, StartHandPayload>) {
                return AppendSortedStartingSeats(encoder, value.participants) &&
                       encoder.AppendU8(value.dealer_button.value());
            } else if constexpr (std::is_same_v<T, PlayerActionPayload>) {
                return IsKnownActionKind(value.kind) &&
                       encoder.AppendU8(static_cast<std::uint8_t>(value.kind)) &&
                       encoder.AppendU64(value.target_street_contribution.value());
            } else if constexpr (std::is_same_v<T, TimeoutActionPayload>) {
                return encoder.AppendU8(value.expected_actor.value()) &&
                       encoder.AppendU64(value.expected_deadline.value());
            } else if constexpr (std::is_same_v<T, ShowdownRevealPayload>) {
                return AppendCardRef(encoder, value.first) &&
                       AppendCardRef(encoder, value.second) &&
                       value.first != value.second;
            } else if constexpr (std::is_same_v<T, MuckPayload>) {
                return true;
            } else if constexpr (std::is_same_v<T, SettlementPayload>) {
                return AppendSortedPayouts(encoder, value.payouts);
            } else if constexpr (std::is_same_v<T, AbortHandPayload>) {
                const bool fatal = value.reason == AbortReason::kFatalInvariant;
                return IsKnownAbortReason(value.reason) &&
                       ((fatal && value.expected_deadline.value() == 0U) ||
                        (!fatal && value.expected_deadline.value() != 0U)) &&
                       encoder.AppendU8(static_cast<std::uint8_t>(value.reason)) &&
                       encoder.AppendU64(value.expected_deadline.value());
            }
            return false;
        },
        payload);
    if (!valid || !encoder.ok()) {
        return Result<CanonicalBytes>::Failure(
            encoder.ok() ? MakeError(ErrorCode::kFsmInvalidPayload) : encoder.error());
    }
    return Result<CanonicalBytes>::Success(encoder.Take());
}

Result<DecodedPokerPayload> DecodePokerPayload(
    CommandType type,
    std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() > kMaxPayloadBytes) {
        return Result<DecodedPokerPayload>::Failure(MakeError(ErrorCode::kResourceLimit));
    }
    CanonicalDecoder decoder{bytes};
    try {
        switch (type) {
        case CommandType::kStartHand: {
            auto count = decoder.ReadU32();
            if (!count) return Result<DecodedPokerPayload>::Failure(count.error());
            if (count.value() < 2U || count.value() > limits::kMaxValidators) {
                return Result<DecodedPokerPayload>::Failure(
                    MakeError(ErrorCode::kFsmInvalidPayload));
            }
            StartHandPayload payload{};
            payload.participants.reserve(count.value());
            std::uint8_t previous = 0U;
            for (std::uint32_t index = 0; index < count.value(); ++index) {
                auto seat = decoder.ReadU8();
                auto stack = decoder.ReadU64();
                if (!seat) return Result<DecodedPokerPayload>::Failure(seat.error());
                if (!stack) return Result<DecodedPokerPayload>::Failure(stack.error());
                if (seat.value() >= limits::kMaxValidators || stack.value() == 0U ||
                    (index != 0U && seat.value() <= previous)) {
                    return Result<DecodedPokerPayload>::Failure(
                        MakeError(ErrorCode::kFsmInvalidPayload));
                }
                previous = seat.value();
                payload.participants.push_back(
                    StartingSeat{SeatId{seat.value()}, ChipAmount{stack.value()}});
            }
            auto button = decoder.ReadU8();
            if (!button) return Result<DecodedPokerPayload>::Failure(button.error());
            payload.dealer_button = SeatId{button.value()};
            return FinishPayload(decoder, std::move(payload));
        }
        case CommandType::kPlayerAction: {
            auto kind = decoder.ReadU8();
            auto target = decoder.ReadU64();
            if (!kind) return Result<DecodedPokerPayload>::Failure(kind.error());
            if (!target) return Result<DecodedPokerPayload>::Failure(target.error());
            const auto parsed = static_cast<ActionKind>(kind.value());
            if (!IsKnownActionKind(parsed)) {
                return Result<DecodedPokerPayload>::Failure(
                    MakeError(ErrorCode::kFsmInvalidPayload));
            }
            return FinishPayload(
                decoder, PlayerActionPayload{parsed, ChipAmount{target.value()}});
        }
        case CommandType::kTimeoutAction: {
            auto seat = decoder.ReadU8();
            auto deadline = decoder.ReadU64();
            if (!seat) return Result<DecodedPokerPayload>::Failure(seat.error());
            if (!deadline) return Result<DecodedPokerPayload>::Failure(deadline.error());
            if (deadline.value() == 0U) {
                return Result<DecodedPokerPayload>::Failure(
                    MakeError(ErrorCode::kFsmInvalidPayload));
            }
            return FinishPayload(
                decoder,
                TimeoutActionPayload{SeatId{seat.value()}, Height{deadline.value()}});
        }
        case CommandType::kShowdownReveal: {
            auto first = ReadCardRef(decoder);
            auto second = ReadCardRef(decoder);
            if (!first) return Result<DecodedPokerPayload>::Failure(first.error());
            if (!second) return Result<DecodedPokerPayload>::Failure(second.error());
            if (first.value() == second.value()) {
                return Result<DecodedPokerPayload>::Failure(
                    MakeError(ErrorCode::kFsmInvalidPayload));
            }
            return FinishPayload(
                decoder, ShowdownRevealPayload{first.value(), second.value()});
        }
        case CommandType::kMuck:
            return FinishPayload(decoder, MuckPayload{});
        case CommandType::kSettlement: {
            auto count = decoder.ReadU32();
            if (!count) return Result<DecodedPokerPayload>::Failure(count.error());
            if (count.value() < limits::kMinValidators ||
                count.value() > limits::kMaxValidators) {
                return Result<DecodedPokerPayload>::Failure(
                    MakeError(ErrorCode::kFsmInvalidPayload));
            }
            SettlementPayload payload{};
            payload.payouts.reserve(count.value());
            for (std::uint32_t index = 0; index < count.value(); ++index) {
                auto seat = decoder.ReadU8();
                auto amount = decoder.ReadU64();
                if (!seat) return Result<DecodedPokerPayload>::Failure(seat.error());
                if (!amount) return Result<DecodedPokerPayload>::Failure(amount.error());
                if (seat.value() != index) {
                    return Result<DecodedPokerPayload>::Failure(
                        MakeError(ErrorCode::kFsmInvalidPayload));
                }
                payload.payouts.push_back(
                    Payout{SeatId{seat.value()}, ChipAmount{amount.value()}});
            }
            return FinishPayload(decoder, std::move(payload));
        }
        case CommandType::kAbortHand: {
            auto reason = decoder.ReadU8();
            auto deadline = decoder.ReadU64();
            if (!reason) return Result<DecodedPokerPayload>::Failure(reason.error());
            if (!deadline) return Result<DecodedPokerPayload>::Failure(deadline.error());
            const auto parsed = static_cast<AbortReason>(reason.value());
            const bool fatal = parsed == AbortReason::kFatalInvariant;
            if (!IsKnownAbortReason(parsed) ||
                (fatal && deadline.value() != 0U) ||
                (!fatal && deadline.value() == 0U)) {
                return Result<DecodedPokerPayload>::Failure(
                    MakeError(ErrorCode::kFsmInvalidPayload));
            }
            return FinishPayload(
                decoder, AbortHandPayload{parsed, Height{deadline.value()}});
        }
        default:
            return Result<DecodedPokerPayload>::Failure(
                MakeError(ErrorCode::kFsmInvalidPayload));
        }
    } catch (const std::bad_alloc&) {
        return Result<DecodedPokerPayload>::Failure(
            MakeError(ErrorCode::kAllocationFailure));
    } catch (...) {
        return Result<DecodedPokerPayload>::Failure(
            MakeError(ErrorCode::kAllocationFailure));
    }
}

} // namespace mpv2::protocol
