#include "TestSupport.h"

#include "identity/ApplicationSigner.h"
#include "identity/BindingValidator.h"
#include "identity/ReplayProtector.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace mpv2;

namespace {

constexpr std::array<std::uint8_t, 32> kRfc8032Seed{
    0x9d, 0x61, 0xb1, 0x9d, 0xef, 0xfd, 0x5a, 0x60,
    0xba, 0x84, 0x4a, 0xf4, 0x92, 0xec, 0x2c, 0xc4,
    0x44, 0x49, 0xc5, 0x69, 0x7b, 0x32, 0x69, 0x19,
    0x70, 0x3b, 0xac, 0x03, 0x1c, 0xae, 0x7f, 0x60};
constexpr std::array<std::uint8_t, 32> kRfc8032Public{
    0xd7, 0x5a, 0x98, 0x01, 0x82, 0xb1, 0x0a, 0xb7,
    0xd5, 0x4b, 0xfe, 0xd3, 0xc9, 0x64, 0x07, 0x3a,
    0x0e, 0xe1, 0x72, 0xf3, 0xda, 0xa6, 0x23, 0x25,
    0xaf, 0x02, 0x1a, 0x68, 0xf7, 0x07, 0x51, 0x1a};

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        std::array<char, 64> pattern{};
        const std::string prefix = "/tmp/mpv2-identity-XXXXXX";
        std::copy(prefix.begin(), prefix.end(), pattern.begin());
        const auto* created = ::mkdtemp(pattern.data());
        REQUIRE(created != nullptr);
        path_ = created;
        REQUIRE(::chmod(path_.c_str(), 0700) == 0);
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    [[nodiscard]] std::filesystem::path path() const { return path_; }

private:
    std::string path_;
};

void WriteExact(int fd, const std::uint8_t* bytes, std::size_t size) {
    std::size_t offset = 0U;
    while (offset < size) {
        const auto written = ::write(fd, bytes + offset, size - offset);
        REQUIRE(written > 0);
        offset += static_cast<std::size_t>(written);
    }
}

void WriteRfcKeyFile(const std::filesystem::path& path) {
    std::array<std::uint8_t, 76> bytes{};
    const std::array<std::uint8_t, 8> magic{'M', 'P', 'V', '2', 'K', 'E', 'Y', 0};
    std::copy(magic.begin(), magic.end(), bytes.begin());
    bytes[8] = 0U;
    bytes[9] = 1U;
    bytes[10] = 0U;
    bytes[11] = 1U;
    std::copy(kRfc8032Seed.begin(), kRfc8032Seed.end(), bytes.begin() + 12);
    std::copy(kRfc8032Public.begin(), kRfc8032Public.end(), bytes.begin() + 44);
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    REQUIRE(fd >= 0);
    WriteExact(fd, bytes.data(), bytes.size());
    REQUIRE(::fsync(fd) == 0);
    REQUIRE(::close(fd) == 0);
}

identity::ApplicationSigner LoadRfcSigner(const std::filesystem::path& path) {
    WriteRfcKeyFile(path);
    auto signer = identity::ApplicationSigner::Load(path);
    REQUIRE(signer);
    return std::move(signer.value());
}

protocol::SignedCommand SignedTestCommand(identity::ApplicationSigner& signer) {
    auto command = test::MakeCommand();
    command.epoch_id = protocol::EpochId{7U};
    command.hand_id = protocol::HandId{11U};
    command.signer_sequence = protocol::Sequence{1U};
    command.expires_at_height = protocol::Height{50U};
    auto signature = signer.SignCommand(command);
    REQUIRE(signature);
    command.signature = signature.value();
    return command;
}

} // namespace

TEST_CASE("RFC 8032 seed file derives the expected public key") {
    TemporaryDirectory directory;
    auto signer = LoadRfcSigner(directory.path() / "application.key");
    CHECK(signer.public_key().bytes == kRfc8032Public);
}

TEST_CASE("key generation is atomic no-replace and reloadable") {
    TemporaryDirectory directory;
    const auto path = directory.path() / "application.key";
    const auto previous_umask = ::umask(0777);
    auto generated = identity::ApplicationSigner::GenerateAndStore(path);
    ::umask(previous_umask);
    REQUIRE(generated);
    struct stat status {};
    REQUIRE(::lstat(path.c_str(), &status) == 0);
    CHECK(S_ISREG(status.st_mode));
    CHECK((status.st_mode & 07777U) == 0600U);
    CHECK(status.st_size == 76);
    const auto public_key = generated.value().public_key();
    auto loaded = identity::ApplicationSigner::Load(path);
    REQUIRE(loaded);
    CHECK(loaded.value().public_key() == public_key);
    const auto second = identity::ApplicationSigner::GenerateAndStore(path);
    REQUIRE_FALSE(second);
    CHECK(second.error().code == protocol::ErrorCode::kKeyAlreadyExists);
}

TEST_CASE("strict key loader rejects unsafe files and corruption") {
    TemporaryDirectory directory;
    const auto path = directory.path() / "application.key";

    SECTION("wrong purpose") {
        WriteRfcKeyFile(path);
        const int fd = ::open(path.c_str(), O_WRONLY);
        REQUIRE(fd >= 0);
        const std::uint8_t purpose = 2U;
        REQUIRE(::pwrite(fd, &purpose, 1U, 11) == 1);
        REQUIRE(::close(fd) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyFilePurpose);
    }
    SECTION("wrong magic") {
        WriteRfcKeyFile(path);
        const int fd = ::open(path.c_str(), O_WRONLY);
        REQUIRE(fd >= 0);
        const std::uint8_t byte = 'X';
        REQUIRE(::pwrite(fd, &byte, 1U, 0) == 1);
        REQUIRE(::close(fd) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyFileMagic);
    }
    SECTION("wrong format version") {
        WriteRfcKeyFile(path);
        const int fd = ::open(path.c_str(), O_WRONLY);
        REQUIRE(fd >= 0);
        const std::uint8_t version = 2U;
        REQUIRE(::pwrite(fd, &version, 1U, 9) == 1);
        REQUIRE(::close(fd) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyFileVersion);
    }
    SECTION("0644") {
        WriteRfcKeyFile(path);
        REQUIRE(::chmod(path.c_str(), 0644) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyFilePermissions);
    }
    SECTION("symlink") {
        const auto real_path = directory.path() / "real.key";
        WriteRfcKeyFile(real_path);
        REQUIRE(::symlink(real_path.c_str(), path.c_str()) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyFileType);
    }
    SECTION("directory") {
        REQUIRE(::mkdir(path.c_str(), 0600) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyFileType);
    }
    SECTION("truncated") {
        const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        REQUIRE(fd >= 0);
        const std::uint8_t byte = 0U;
        WriteExact(fd, &byte, 1U);
        REQUIRE(::close(fd) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyFileSize);
    }
    SECTION("public mismatch") {
        WriteRfcKeyFile(path);
        const int fd = ::open(path.c_str(), O_WRONLY);
        REQUIRE(fd >= 0);
        const std::uint8_t byte = 0U;
        REQUIRE(::pwrite(fd, &byte, 1U, 44) == 1);
        REQUIRE(::close(fd) == 0);
        const auto result = identity::ApplicationSigner::Load(path);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kKeyPublicMismatch);
    }
    SECTION("memory lock failure is fail closed") {
        WriteRfcKeyFile(path);
        identity::testing::ForceMemoryLockFailure(true);
        const auto result = identity::ApplicationSigner::Load(path);
        identity::testing::ForceMemoryLockFailure(false);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == protocol::ErrorCode::kMemoryLockFailed);
    }
}

TEST_CASE("key directory must be current-user 0700") {
    TemporaryDirectory directory;
    REQUIRE(::chmod(directory.path().c_str(), 0755) == 0);
    const auto result = identity::ApplicationSigner::GenerateAndStore(
        directory.path() / "application.key");
    REQUIRE_FALSE(result);
    CHECK(result.error().code == protocol::ErrorCode::kKeyDirectoryPermissions);
}

TEST_CASE("every signed command field and payload is cryptographically bound") {
    TemporaryDirectory directory;
    auto signer = LoadRfcSigner(directory.path() / "application.key");
    const auto original = SignedTestCommand(signer);
    CHECK(identity::ApplicationSigner::VerifyCommandSignature(
        original, signer.public_key()));

    auto require_invalid = [&](auto mutate) {
        auto changed = original;
        mutate(changed);
        const auto verified = identity::ApplicationSigner::VerifyCommandSignature(
            changed, signer.public_key());
        REQUIRE_FALSE(verified);
        CHECK(verified.error().code == protocol::ErrorCode::kSignatureInvalid);
    };
    require_invalid([](auto& value) { value.chain_id.bytes[0] ^= 1U; });
    require_invalid([](auto& value) { value.epoch_id = protocol::EpochId{8U}; });
    require_invalid([](auto& value) { value.hand_id = protocol::HandId{12U}; });
    require_invalid([](auto& value) { value.signer_id.bytes[0] ^= 1U; });
    require_invalid([](auto& value) { value.signer_sequence = protocol::Sequence{2U}; });
    require_invalid([](auto& value) { value.expires_at_height = protocol::Height{51U}; });
    require_invalid([](auto& value) {
        value.command_type = protocol::CommandType::kTimeoutAction;
    });
    require_invalid([](auto& value) { value.payload[0] ^= 1U; });
}

TEST_CASE("private envelopes use their own signature and receipt domains") {
    TemporaryDirectory directory;
    auto signer = LoadRfcSigner(directory.path() / "application.key");
    protocol::PrivateEnvelope envelope{};
    envelope.chain_id = test::Filled<protocol::ChainId>(1U);
    envelope.epoch_id = protocol::EpochId{7U};
    envelope.hand_id = protocol::HandId{9U};
    envelope.sender_id = test::Filled<protocol::ValidatorId>(2U);
    envelope.recipient_id = test::Filled<protocol::ValidatorId>(3U);
    envelope.sender_sequence = protocol::Sequence{1U};
    envelope.related_command_hash = test::Filled<protocol::Hash256>(4U);
    envelope.content_type = protocol::PrivateContentType::kDecryptShare;
    envelope.encapsulated_key.assign(32U, 5U);
    envelope.ciphertext = {6U, 7U, 8U};
    const auto signature = signer.SignPrivateEnvelope(envelope);
    REQUIRE(signature);
    envelope.sender_signature = signature.value();
    CHECK(identity::ApplicationSigner::VerifyPrivateEnvelopeSignature(
        envelope, signer.public_key()));
    const auto receipt = protocol::PrivateEnvelopeReceiptHash(envelope);
    REQUIRE(receipt);
    envelope.ciphertext[0] ^= 1U;
    CHECK_FALSE(identity::ApplicationSigner::VerifyPrivateEnvelopeSignature(
        envelope, signer.public_key()));
    const auto changed_receipt = protocol::PrivateEnvelopeReceiptHash(envelope);
    REQUIRE(changed_receipt);
    CHECK(changed_receipt.value() != receipt.value());
}

TEST_CASE("binding validation accepts expiry height itself and resolves application key") {
    TemporaryDirectory directory;
    auto signer = LoadRfcSigner(directory.path() / "application.key");
    auto command = SignedTestCommand(signer);
    auto epoch = test::MakeEpoch(4U);
    epoch.validators[0].validator_id = command.signer_id;
    epoch.validators[0].application_public_key = signer.public_key();
    const auto hash = protocol::ComputeValidatorSetHash(epoch.validators);
    REQUIRE(hash);
    epoch.validator_set_hash = hash.value();
    identity::CommandBinding binding{
        command.chain_id, command.epoch_id, command.hand_id,
        command.expires_at_height};
    CHECK(identity::VerifyCommand(command, epoch, binding));

    auto wrong_binding = binding;
    wrong_binding.chain_id.bytes[0] ^= 1U;
    auto mismatch = identity::VerifyCommand(command, epoch, wrong_binding);
    REQUIRE_FALSE(mismatch);
    CHECK(mismatch.error().code == protocol::ErrorCode::kChainMismatch);
    wrong_binding = binding;
    wrong_binding.epoch_id = protocol::EpochId{8U};
    mismatch = identity::VerifyCommand(command, epoch, wrong_binding);
    REQUIRE_FALSE(mismatch);
    CHECK(mismatch.error().code == protocol::ErrorCode::kEpochMismatch);
    wrong_binding = binding;
    wrong_binding.hand_id = protocol::HandId{12U};
    mismatch = identity::VerifyCommand(command, epoch, wrong_binding);
    REQUIRE_FALSE(mismatch);
    CHECK(mismatch.error().code == protocol::ErrorCode::kHandMismatch);

    binding.current_height = protocol::Height{51U};
    const auto expired = identity::VerifyCommand(command, epoch, binding);
    REQUIRE_FALSE(expired);
    CHECK(expired.error().code == protocol::ErrorCode::kCommandExpired);
}

TEST_CASE("replay state advances only on committed continuous sequences") {
    TemporaryDirectory directory;
    auto signer = LoadRfcSigner(directory.path() / "application.key");
    auto first = SignedTestCommand(signer);
    identity::ReplayProtector replay;
    REQUIRE(replay.Check(first));
    CHECK(replay.tracked_sequences() == 0U);
    REQUIRE(replay.RecordCommitted(first));
    CHECK(replay.tracked_sequences() == 1U);
    const auto duplicate = replay.Check(first);
    REQUIRE(duplicate);
    CHECK(duplicate.value() == identity::ReplayStatus::kDuplicate);

    auto conflict = first;
    conflict.payload[0] ^= 1U;
    auto signature = signer.SignCommand(conflict);
    REQUIRE(signature);
    conflict.signature = signature.value();
    const auto conflict_result = replay.Check(conflict);
    REQUIRE_FALSE(conflict_result);
    CHECK(conflict_result.error().code == protocol::ErrorCode::kSequenceConflict);

    auto second = first;
    second.signer_sequence = protocol::Sequence{2U};
    signature = signer.SignCommand(second);
    REQUIRE(signature);
    second.signature = signature.value();
    CHECK(replay.Check(second));
    CHECK(replay.tracked_sequences() == 1U);
    REQUIRE(replay.RecordCommitted(second));

    auto stale = first;
    stale.signer_sequence = protocol::Sequence{1U};
    signature = signer.SignCommand(stale);
    REQUIRE(signature);
    stale.signature = signature.value();
    const auto stale_result = replay.Check(stale);
    REQUIRE_FALSE(stale_result);
    CHECK(stale_result.error().code == protocol::ErrorCode::kSequenceStale);

    auto gap = second;
    gap.signer_sequence = protocol::Sequence{4U};
    signature = signer.SignCommand(gap);
    REQUIRE(signature);
    gap.signature = signature.value();
    const auto gap_result = replay.Check(gap);
    REQUIRE_FALSE(gap_result);
    CHECK(gap_result.error().code == protocol::ErrorCode::kSequenceGap);

    auto other_epoch = gap;
    other_epoch.epoch_id = protocol::EpochId{8U};
    other_epoch.signer_sequence = protocol::Sequence{1U};
    signature = signer.SignCommand(other_epoch);
    REQUIRE(signature);
    other_epoch.signature = signature.value();
    CHECK(replay.Check(other_epoch));

    auto other_signer = gap;
    other_signer.signer_id.bytes[0] ^= 1U;
    other_signer.signer_sequence = protocol::Sequence{1U};
    signature = signer.SignCommand(other_signer);
    REQUIRE(signature);
    other_signer.signature = signature.value();
    CHECK(replay.Check(other_signer));
}

TEST_CASE("first replay sequence must be exactly one") {
    TemporaryDirectory directory;
    auto signer = LoadRfcSigner(directory.path() / "application.key");
    auto command = SignedTestCommand(signer);
    command.signer_sequence = protocol::Sequence{0U};
    auto signature = signer.SignCommand(command);
    REQUIRE(signature);
    command.signature = signature.value();
    identity::ReplayProtector replay;
    const auto zero = replay.Check(command);
    REQUIRE_FALSE(zero);
    CHECK(zero.error().code == protocol::ErrorCode::kSequenceMustStartAtOne);
    command.signer_sequence = protocol::Sequence{2U};
    signature = signer.SignCommand(command);
    REQUIRE(signature);
    command.signature = signature.value();
    const auto gap = replay.Check(command);
    REQUIRE_FALSE(gap);
    CHECK(gap.error().code == protocol::ErrorCode::kSequenceMustStartAtOne);
}
