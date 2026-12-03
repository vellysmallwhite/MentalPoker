#pragma once

#include "protocol/v2/Command.h"
#include "protocol/v2/PrivateEnvelope.h"
#include "protocol/v2/Result.h"

#include <filesystem>

namespace mpv2::identity {

class ApplicationSigner {
public:
    ApplicationSigner(const ApplicationSigner&) = delete;
    ApplicationSigner& operator=(const ApplicationSigner&) = delete;
    ApplicationSigner(ApplicationSigner&& other) noexcept;
    ApplicationSigner& operator=(ApplicationSigner&& other) noexcept;
    ~ApplicationSigner();

    [[nodiscard]] static protocol::Result<ApplicationSigner> GenerateAndStore(
        const std::filesystem::path& path) noexcept;
    [[nodiscard]] static protocol::Result<ApplicationSigner> Load(
        const std::filesystem::path& path) noexcept;

    [[nodiscard]] protocol::Result<protocol::Ed25519Signature> SignCommand(
        const protocol::SignedCommand& command) const noexcept;
    [[nodiscard]] protocol::Result<protocol::Ed25519Signature> SignPrivateEnvelope(
        const protocol::PrivateEnvelope& envelope) const noexcept;

    [[nodiscard]] static protocol::Result<void> VerifyCommandSignature(
        const protocol::SignedCommand& command,
        const protocol::Ed25519PublicKey& public_key) noexcept;
    [[nodiscard]] static protocol::Result<void> VerifyPrivateEnvelopeSignature(
        const protocol::PrivateEnvelope& envelope,
        const protocol::Ed25519PublicKey& public_key) noexcept;

    [[nodiscard]] const protocol::Ed25519PublicKey& public_key() const noexcept {
        return public_key_;
    }

private:
    ApplicationSigner(
        unsigned char* secret_key,
        protocol::Ed25519PublicKey public_key) noexcept;
    static protocol::Result<ApplicationSigner> FromSeed(
        const std::array<std::uint8_t, 32>& seed) noexcept;
    void Reset() noexcept;

    unsigned char* secret_key_{nullptr};
    protocol::Ed25519PublicKey public_key_{};
};

namespace testing {

// Test-only fault injection. It does not weaken production call sites and is
// reset by each test that uses it.
void ForceMemoryLockFailure(bool force) noexcept;

} // namespace testing

} // namespace mpv2::identity
