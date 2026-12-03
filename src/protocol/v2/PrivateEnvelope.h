#pragma once

#include "protocol/v2/Types.h"

#include <cstdint>

namespace mpv2::protocol {

enum class PrivateContentType : std::uint16_t {
    kDkgShare = 0x0001,
    kDecryptShare = 0x0002,
};

enum class HpkeSuiteId : std::uint16_t {
    // RFC 9180: DHKEM(X25519, HKDF-SHA256) / HKDF-SHA256 / ChaCha20Poly1305.
    kX25519HkdfSha256ChaCha20Poly1305 = 0x0001,
};

struct PrivateEnvelope {
    ProtocolVersion protocol_version{kProtocolVersion};
    ChainId chain_id{};
    EpochId epoch_id{};
    HandId hand_id{};
    ValidatorId sender_id{};
    ValidatorId recipient_id{};
    Sequence sender_sequence{};
    Hash256 related_command_hash{};
    PrivateContentType content_type{PrivateContentType::kDkgShare};
    HpkeSuiteId hpke_suite{HpkeSuiteId::kX25519HkdfSha256ChaCha20Poly1305};
    CanonicalBytes encapsulated_key{};
    CanonicalBytes ciphertext{};
    Ed25519Signature sender_signature{};

    bool operator==(const PrivateEnvelope&) const = default;
};

} // namespace mpv2::protocol
