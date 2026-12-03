#pragma once

#include "protocol/v2/Types.h"

#include <cstdint>

namespace mpv2::protocol {

enum class CommandType : std::uint16_t {
    kEpochProposal = 0x0101,
    kEpochApproval = 0x0102,
    kEpochCancel = 0x0103,
    kDkgStart = 0x0201,
    kDkgCommitment = 0x0202,
    kDkgComplaint = 0x0203,
    kDkgJustification = 0x0204,
    kDkgFinalize = 0x0205,
    kDkgAbort = 0x0206,
    kStartHand = 0x0301,
    kShuffle = 0x0401,
    kShuffleSkip = 0x0402,
    kFinalizeDeck = 0x0403,
    kDeal = 0x0501,
    kPrivateDealReady = 0x0502,
    kPlayerAction = 0x0601,
    kTimeoutAction = 0x0701,
    kRevealPublic = 0x0801,
    kPublicDecryptShare = 0x0802,
    kShowdownReveal = 0x0901,
    kMuck = 0x0902,
    kSettlement = 0x0A01,
    kAbortHand = 0x0A02,
};

struct SignedCommand {
    ProtocolVersion protocol_version{kProtocolVersion};
    ChainId chain_id{};
    EpochId epoch_id{};
    HandId hand_id{};
    ValidatorId signer_id{};
    Sequence signer_sequence{};
    Height expires_at_height{};
    CommandType command_type{CommandType::kEpochProposal};
    CanonicalBytes payload{};
    Ed25519Signature signature{};

    bool operator==(const SignedCommand&) const = default;
};

[[nodiscard]] constexpr bool IsKnownCommandType(CommandType type) noexcept {
    switch (type) {
    case CommandType::kEpochProposal:
    case CommandType::kEpochApproval:
    case CommandType::kEpochCancel:
    case CommandType::kDkgStart:
    case CommandType::kDkgCommitment:
    case CommandType::kDkgComplaint:
    case CommandType::kDkgJustification:
    case CommandType::kDkgFinalize:
    case CommandType::kDkgAbort:
    case CommandType::kStartHand:
    case CommandType::kShuffle:
    case CommandType::kShuffleSkip:
    case CommandType::kFinalizeDeck:
    case CommandType::kDeal:
    case CommandType::kPrivateDealReady:
    case CommandType::kPlayerAction:
    case CommandType::kTimeoutAction:
    case CommandType::kRevealPublic:
    case CommandType::kPublicDecryptShare:
    case CommandType::kShowdownReveal:
    case CommandType::kMuck:
    case CommandType::kSettlement:
    case CommandType::kAbortHand:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr bool IsEpochLevelCommand(CommandType type) noexcept {
    const auto value = static_cast<std::uint16_t>(type);
    return (value >= 0x0101U && value <= 0x0103U) ||
           (value >= 0x0201U && value <= 0x0206U);
}

} // namespace mpv2::protocol
