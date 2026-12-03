#pragma once

#include <cstdint>

namespace mpv2::protocol {

// These numeric values are part of the public protocol API. Never renumber or
// reuse an assigned value.
enum class ErrorCode : std::uint16_t {
    kOk = 0x0000,

    kInvalidVersion = 0x0101,
    kUnknownCommandType = 0x0102,
    kUnknownPrivateContentType = 0x0103,
    kUnknownHpkeSuite = 0x0104,
    kTruncated = 0x0105,
    kInvalidLength = 0x0106,
    kResourceLimit = 0x0107,
    kTrailingBytes = 0x0108,
    kNonCanonical = 0x0109,
    kInvalidEpochConfig = 0x010A,
    kDuplicateValidator = 0x010B,
    kDuplicateSeat = 0x010C,
    kInvalidHandBinding = 0x010D,
    kArithmeticOverflow = 0x010E,
    kAllocationFailure = 0x010F,

    kSodiumInitializationFailed = 0x0201,
    kInvalidKeyPath = 0x0202,
    kKeyDirectoryOwnership = 0x0203,
    kKeyDirectoryPermissions = 0x0204,
    kKeyFileType = 0x0205,
    kKeyFileOwnership = 0x0206,
    kKeyFilePermissions = 0x0207,
    kKeyFileSize = 0x0208,
    kKeyFileMagic = 0x0209,
    kKeyFileVersion = 0x020A,
    kKeyFilePurpose = 0x020B,
    kKeyPublicMismatch = 0x020C,
    kKeyAlreadyExists = 0x020D,
    kKeyFileIo = 0x020E,
    kMemoryLockFailed = 0x020F,
    kSignatureInvalid = 0x0210,

    kSequenceMustStartAtOne = 0x0301,
    kSequenceConflict = 0x0302,
    kSequenceStale = 0x0303,
    kSequenceGap = 0x0304,
    kSequenceOverflow = 0x0305,

    kChainMismatch = 0x0401,
    kEpochMismatch = 0x0402,
    kHandMismatch = 0x0403,
    kCommandExpired = 0x0404,
    kSignerUnknown = 0x0405,

    kFsmInvalidRules = 0x0501,
    kFsmInvalidState = 0x0502,
    kFsmWrongPhase = 0x0503,
    kFsmUnauthorized = 0x0504,
    kFsmInsufficientPlayers = 0x0505,
    kFsmInvalidSeat = 0x0506,
    kFsmNotCurrentActor = 0x0507,
    kFsmActionExpired = 0x0508,
    kFsmTimeoutNotReached = 0x0509,
    kFsmInvalidAction = 0x050A,
    kFsmInvalidTarget = 0x050B,
    kFsmRaiseNotReopened = 0x050C,
    kFsmCardLayoutMismatch = 0x050D,
    kFsmDuplicateCardRef = 0x050E,
    kFsmDuplicateCard = 0x050F,
    kFsmRevealUnauthorized = 0x0510,
    kFsmSettlementMismatch = 0x0511,
    kFsmNoEligiblePot = 0x0512,
    kFsmAbortNotAllowed = 0x0513,
    kFsmInvariantViolation = 0x0514,
    kFsmInvalidPayload = 0x0515,
};

struct ProtocolError {
    ErrorCode code{ErrorCode::kOk};
    bool retryable{false};

    [[nodiscard]] constexpr const char* message() const noexcept {
        switch (code) {
        case ErrorCode::kOk: return "ok";
        case ErrorCode::kInvalidVersion: return "invalid protocol version";
        case ErrorCode::kUnknownCommandType: return "unknown command type";
        case ErrorCode::kUnknownPrivateContentType: return "unknown private content type";
        case ErrorCode::kUnknownHpkeSuite: return "unknown HPKE suite";
        case ErrorCode::kTruncated: return "truncated canonical input";
        case ErrorCode::kInvalidLength: return "invalid canonical length";
        case ErrorCode::kResourceLimit: return "protocol resource limit exceeded";
        case ErrorCode::kTrailingBytes: return "trailing canonical bytes";
        case ErrorCode::kNonCanonical: return "non-canonical value";
        case ErrorCode::kInvalidEpochConfig: return "invalid epoch configuration";
        case ErrorCode::kDuplicateValidator: return "duplicate validator";
        case ErrorCode::kDuplicateSeat: return "duplicate seat";
        case ErrorCode::kInvalidHandBinding: return "command type and hand id disagree";
        case ErrorCode::kArithmeticOverflow: return "unsigned arithmetic overflow";
        case ErrorCode::kAllocationFailure: return "allocation failed";
        case ErrorCode::kSodiumInitializationFailed: return "libsodium initialization failed";
        case ErrorCode::kInvalidKeyPath: return "invalid key path";
        case ErrorCode::kKeyDirectoryOwnership: return "key directory has wrong owner";
        case ErrorCode::kKeyDirectoryPermissions: return "key directory permissions must be 0700";
        case ErrorCode::kKeyFileType: return "key path is not a regular non-symlink file";
        case ErrorCode::kKeyFileOwnership: return "key file has wrong owner";
        case ErrorCode::kKeyFilePermissions: return "key file permissions must be 0600";
        case ErrorCode::kKeyFileSize: return "key file must be exactly 76 bytes";
        case ErrorCode::kKeyFileMagic: return "key file magic mismatch";
        case ErrorCode::kKeyFileVersion: return "key file version mismatch";
        case ErrorCode::kKeyFilePurpose: return "key file purpose mismatch";
        case ErrorCode::kKeyPublicMismatch: return "key file public key mismatch";
        case ErrorCode::kKeyAlreadyExists: return "key file already exists";
        case ErrorCode::kKeyFileIo: return "key file I/O failed";
        case ErrorCode::kMemoryLockFailed: return "secure memory lock failed";
        case ErrorCode::kSignatureInvalid: return "Ed25519 signature invalid";
        case ErrorCode::kSequenceMustStartAtOne: return "first sequence must be one";
        case ErrorCode::kSequenceConflict: return "sequence conflicts with committed hash";
        case ErrorCode::kSequenceStale: return "sequence is stale";
        case ErrorCode::kSequenceGap: return "sequence has a gap";
        case ErrorCode::kSequenceOverflow: return "sequence cannot advance";
        case ErrorCode::kChainMismatch: return "command chain mismatch";
        case ErrorCode::kEpochMismatch: return "command epoch mismatch";
        case ErrorCode::kHandMismatch: return "command hand mismatch";
        case ErrorCode::kCommandExpired: return "command expired";
        case ErrorCode::kSignerUnknown: return "command signer is not in epoch";
        case ErrorCode::kFsmInvalidRules: return "invalid poker rules";
        case ErrorCode::kFsmInvalidState: return "invalid poker state";
        case ErrorCode::kFsmWrongPhase: return "command is not valid in this poker phase";
        case ErrorCode::kFsmUnauthorized: return "poker command signer is unauthorized";
        case ErrorCode::kFsmInsufficientPlayers: return "fewer than two seats can participate";
        case ErrorCode::kFsmInvalidSeat: return "invalid poker seat";
        case ErrorCode::kFsmNotCurrentActor: return "signer is not the current actor";
        case ErrorCode::kFsmActionExpired: return "player action deadline has passed";
        case ErrorCode::kFsmTimeoutNotReached: return "poker timeout deadline has not passed";
        case ErrorCode::kFsmInvalidAction: return "invalid poker action";
        case ErrorCode::kFsmInvalidTarget: return "invalid target street contribution";
        case ErrorCode::kFsmRaiseNotReopened: return "raise right has not reopened";
        case ErrorCode::kFsmCardLayoutMismatch: return "card layout does not match committed deck";
        case ErrorCode::kFsmDuplicateCardRef: return "duplicate card reference";
        case ErrorCode::kFsmDuplicateCard: return "duplicate decoded card";
        case ErrorCode::kFsmRevealUnauthorized: return "card reveal is not authorized";
        case ErrorCode::kFsmSettlementMismatch: return "settlement does not match recomputed payouts";
        case ErrorCode::kFsmNoEligiblePot: return "pot has no eligible seat";
        case ErrorCode::kFsmAbortNotAllowed: return "hand abort is not currently allowed";
        case ErrorCode::kFsmInvariantViolation: return "poker invariant violation";
        case ErrorCode::kFsmInvalidPayload: return "invalid poker command payload";
        }
        return "unknown protocol error";
    }
};

[[nodiscard]] constexpr ProtocolError MakeError(
    ErrorCode code,
    bool retryable = false) noexcept {
    return ProtocolError{code, retryable};
}

} // namespace mpv2::protocol
