#include "identity/ApplicationSigner.h"

#include "identity/KeyPurpose.h"
#include "protocol/v2/DomainHash.h"

#include <sodium.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace mpv2::identity {
namespace {

using protocol::ErrorCode;
using protocol::MakeError;
using protocol::Result;

inline constexpr std::array<std::uint8_t, 8> kKeyMagic{
    'M', 'P', 'V', '2', 'K', 'E', 'Y', '\0'};
inline constexpr std::uint16_t kKeyFormatVersion = 1U;
inline constexpr std::size_t kSeedBytes = crypto_sign_SEEDBYTES;
inline constexpr std::size_t kPublicKeyBytes = crypto_sign_PUBLICKEYBYTES;
inline constexpr std::size_t kSecretKeyBytes = crypto_sign_SECRETKEYBYTES;
inline constexpr std::size_t kKeyFileBytes = 76U;

std::atomic_bool g_force_memory_lock_failure{false};

class FileDescriptor {
public:
    explicit FileDescriptor(int fd = -1) noexcept : fd_(fd) {}
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    FileDescriptor(FileDescriptor&& other) noexcept : fd_(other.release()) {}
    ~FileDescriptor() { if (fd_ >= 0) ::close(fd_); }
    [[nodiscard]] int get() const noexcept { return fd_; }
    [[nodiscard]] int release() noexcept {
        const int result = fd_;
        fd_ = -1;
        return result;
    }

private:
    int fd_;
};

void StoreU16(std::array<std::uint8_t, kKeyFileBytes>& bytes,
              std::size_t offset,
              std::uint16_t value) noexcept {
    bytes[offset] = static_cast<std::uint8_t>(value >> 8U);
    bytes[offset + 1U] = static_cast<std::uint8_t>(value);
}

std::uint16_t LoadU16(const std::array<std::uint8_t, kKeyFileBytes>& bytes,
                      std::size_t offset) noexcept {
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(bytes[offset]) << 8U) | bytes[offset + 1U]);
}

Result<FileDescriptor> OpenValidatedParent(
    const std::filesystem::path& path,
    std::string& filename) noexcept {
    try {
        if (path.empty() || !path.has_filename() || path.filename() == "." ||
            path.filename() == "..") {
            return Result<FileDescriptor>::Failure(MakeError(ErrorCode::kInvalidKeyPath));
        }
        const auto parent = path.has_parent_path() ? path.parent_path() : std::filesystem::path{"."};
        filename = path.filename().string();
        if (filename.empty() || filename.find('/') != std::string::npos) {
            return Result<FileDescriptor>::Failure(MakeError(ErrorCode::kInvalidKeyPath));
        }
        const int flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC
#ifdef O_NOFOLLOW
            | O_NOFOLLOW
#endif
            ;
        FileDescriptor directory(::open(parent.c_str(), flags));
        if (directory.get() < 0) {
            return Result<FileDescriptor>::Failure(
                MakeError(errno == ELOOP ? ErrorCode::kKeyFileType : ErrorCode::kKeyFileIo));
        }
        struct stat status {};
        if (::fstat(directory.get(), &status) != 0 || !S_ISDIR(status.st_mode)) {
            return Result<FileDescriptor>::Failure(MakeError(ErrorCode::kKeyFileIo));
        }
        if (status.st_uid != ::getuid()) {
            return Result<FileDescriptor>::Failure(
                MakeError(ErrorCode::kKeyDirectoryOwnership));
        }
        if ((status.st_mode & 07777U) != 0700U) {
            return Result<FileDescriptor>::Failure(
                MakeError(ErrorCode::kKeyDirectoryPermissions));
        }
        return Result<FileDescriptor>::Success(std::move(directory));
    } catch (...) {
        return Result<FileDescriptor>::Failure(MakeError(ErrorCode::kInvalidKeyPath));
    }
}

Result<void> ValidateKeyStatus(const struct stat& status) noexcept {
    if (!S_ISREG(status.st_mode)) {
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileType));
    }
    if (status.st_uid != ::getuid()) {
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileOwnership));
    }
    if ((status.st_mode & 07777U) != 0600U) {
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFilePermissions));
    }
    if (status.st_size != static_cast<off_t>(kKeyFileBytes)) {
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileSize));
    }
    return Result<void>::Success();
}

Result<void> WriteAll(int fd, std::span<const std::uint8_t> bytes) noexcept {
    std::size_t offset = 0U;
    while (offset < bytes.size()) {
        const auto written = ::write(fd, bytes.data() + offset, bytes.size() - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            return Result<void>::Failure(MakeError(ErrorCode::kKeyFileIo));
        }
        offset += static_cast<std::size_t>(written);
    }
    return Result<void>::Success();
}

Result<void> ReadAll(int fd, std::span<std::uint8_t> bytes) noexcept {
    std::size_t offset = 0U;
    while (offset < bytes.size()) {
        const auto count = ::read(fd, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            return Result<void>::Failure(MakeError(ErrorCode::kKeyFileIo));
        }
        offset += static_cast<std::size_t>(count);
    }
    std::uint8_t extra = 0U;
    ssize_t extra_count = 0;
    do {
        extra_count = ::read(fd, &extra, 1U);
    } while (extra_count < 0 && errno == EINTR);
    if (extra_count != 0) {
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileSize));
    }
    return Result<void>::Success();
}

Result<void> StoreKeyFile(
    int directory_fd,
    const std::string& filename,
    const std::array<std::uint8_t, kSeedBytes>& seed,
    const protocol::Ed25519PublicKey& public_key) noexcept {
    std::array<std::uint8_t, kKeyFileBytes> file_bytes{};
    std::copy(kKeyMagic.begin(), kKeyMagic.end(), file_bytes.begin());
    StoreU16(file_bytes, 8U, kKeyFormatVersion);
    StoreU16(file_bytes, 10U, static_cast<std::uint16_t>(KeyPurpose::kApplication));
    std::copy(seed.begin(), seed.end(), file_bytes.begin() + 12);
    std::copy(public_key.bytes.begin(), public_key.bytes.end(), file_bytes.begin() + 44);

    std::array<std::uint8_t, 8> suffix_bytes{};
    randombytes_buf(suffix_bytes.data(), suffix_bytes.size());
    constexpr char kHex[] = "0123456789abcdef";
    std::string temporary_name;
    try {
        temporary_name.reserve(filename.size() + 23U);
        temporary_name.push_back('.');
        temporary_name.append(filename);
        temporary_name.append(".tmp.");
        for (const auto byte : suffix_bytes) {
            temporary_name.push_back(kHex[byte >> 4U]);
            temporary_name.push_back(kHex[byte & 0x0FU]);
        }
    } catch (...) {
        sodium_memzero(file_bytes.data(), file_bytes.size());
        return Result<void>::Failure(MakeError(ErrorCode::kAllocationFailure));
    }

    const int flags = O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC
#ifdef O_NOFOLLOW
        | O_NOFOLLOW
#endif
        ;
    FileDescriptor temporary(::openat(directory_fd, temporary_name.c_str(), flags, 0600));
    if (temporary.get() < 0) {
        sodium_memzero(file_bytes.data(), file_bytes.size());
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileIo));
    }
    const auto cleanup = [&]() noexcept {
        ::unlinkat(directory_fd, temporary_name.c_str(), 0);
    };
    if (::fchmod(temporary.get(), 0600) != 0) {
        sodium_memzero(file_bytes.data(), file_bytes.size());
        cleanup();
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileIo));
    }
    auto written = WriteAll(temporary.get(), file_bytes);
    sodium_memzero(file_bytes.data(), file_bytes.size());
    if (!written || ::fsync(temporary.get()) != 0) {
        cleanup();
        return Result<void>::Failure(
            written ? MakeError(ErrorCode::kKeyFileIo) : written.error());
    }
    struct stat temporary_status {};
    if (::fstat(temporary.get(), &temporary_status) != 0) {
        cleanup();
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileIo));
    }
    const auto valid_temporary = ValidateKeyStatus(temporary_status);
    if (!valid_temporary) {
        cleanup();
        return valid_temporary;
    }

    if (::linkat(directory_fd, temporary_name.c_str(), directory_fd,
                 filename.c_str(), 0) != 0) {
        const auto code = errno == EEXIST ? ErrorCode::kKeyAlreadyExists
                                         : ErrorCode::kKeyFileIo;
        cleanup();
        return Result<void>::Failure(MakeError(code));
    }
    if (::unlinkat(directory_fd, temporary_name.c_str(), 0) != 0 ||
        ::fsync(directory_fd) != 0) {
        return Result<void>::Failure(MakeError(ErrorCode::kKeyFileIo));
    }
    return Result<void>::Success();
}

Result<protocol::Ed25519Signature> SignBytes(
    std::span<const std::uint8_t> bytes,
    const unsigned char* secret_key) noexcept {
    protocol::Ed25519Signature signature{};
    unsigned long long signature_length = 0U;
    if (secret_key == nullptr ||
        crypto_sign_detached(
            signature.bytes.data(), &signature_length,
            bytes.data(), bytes.size(), secret_key) != 0 ||
        signature_length != signature.bytes.size()) {
        return Result<protocol::Ed25519Signature>::Failure(
            MakeError(ErrorCode::kSignatureInvalid));
    }
    return Result<protocol::Ed25519Signature>::Success(signature);
}

Result<void> VerifyBytes(
    std::span<const std::uint8_t> bytes,
    const protocol::Ed25519Signature& signature,
    const protocol::Ed25519PublicKey& public_key) noexcept {
    if (crypto_sign_verify_detached(signature.bytes.data(), bytes.data(), bytes.size(),
                                    public_key.bytes.data()) != 0) {
        return Result<void>::Failure(MakeError(ErrorCode::kSignatureInvalid));
    }
    return Result<void>::Success();
}

} // namespace

ApplicationSigner::ApplicationSigner(
    unsigned char* secret_key,
    protocol::Ed25519PublicKey public_key) noexcept
    : secret_key_(secret_key), public_key_(public_key) {}

ApplicationSigner::ApplicationSigner(ApplicationSigner&& other) noexcept
    : secret_key_(other.secret_key_), public_key_(other.public_key_) {
    other.secret_key_ = nullptr;
    other.public_key_ = {};
}

ApplicationSigner& ApplicationSigner::operator=(ApplicationSigner&& other) noexcept {
    if (this != &other) {
        Reset();
        secret_key_ = other.secret_key_;
        public_key_ = other.public_key_;
        other.secret_key_ = nullptr;
        other.public_key_ = {};
    }
    return *this;
}

ApplicationSigner::~ApplicationSigner() { Reset(); }

void ApplicationSigner::Reset() noexcept {
    if (secret_key_ != nullptr) {
        // sodium_free() wipes, unlocks, and releases guarded memory.
        sodium_free(secret_key_);
        secret_key_ = nullptr;
    }
    sodium_memzero(public_key_.bytes.data(), public_key_.bytes.size());
}

Result<ApplicationSigner> ApplicationSigner::FromSeed(
    const std::array<std::uint8_t, 32>& seed) noexcept {
    if (sodium_init() < 0) {
        return Result<ApplicationSigner>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    auto* secret = static_cast<unsigned char*>(sodium_malloc(kSecretKeyBytes));
    if (secret == nullptr) {
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kMemoryLockFailed));
    }
    if (g_force_memory_lock_failure.load(std::memory_order_relaxed) ||
        sodium_mlock(secret, kSecretKeyBytes) != 0) {
        sodium_free(secret);
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kMemoryLockFailed));
    }
    protocol::Ed25519PublicKey public_key{};
    if (crypto_sign_seed_keypair(public_key.bytes.data(), secret, seed.data()) != 0) {
        sodium_free(secret);
        return Result<ApplicationSigner>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    return Result<ApplicationSigner>::Success(
        ApplicationSigner(secret, public_key));
}

Result<ApplicationSigner> ApplicationSigner::GenerateAndStore(
    const std::filesystem::path& path) noexcept {
    if (sodium_init() < 0) {
        return Result<ApplicationSigner>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    std::string filename;
    auto directory = OpenValidatedParent(path, filename);
    if (!directory) return Result<ApplicationSigner>::Failure(directory.error());
    std::array<std::uint8_t, kSeedBytes> seed{};
    randombytes_buf(seed.data(), seed.size());
    auto signer = FromSeed(seed);
    if (!signer) {
        sodium_memzero(seed.data(), seed.size());
        return signer;
    }
    auto stored = StoreKeyFile(
        directory.value().get(), filename, seed, signer.value().public_key());
    sodium_memzero(seed.data(), seed.size());
    if (!stored) return Result<ApplicationSigner>::Failure(stored.error());
    return signer;
}

Result<ApplicationSigner> ApplicationSigner::Load(
    const std::filesystem::path& path) noexcept {
    if (sodium_init() < 0) {
        return Result<ApplicationSigner>::Failure(
            MakeError(ErrorCode::kSodiumInitializationFailed));
    }
    std::string filename;
    auto directory = OpenValidatedParent(path, filename);
    if (!directory) return Result<ApplicationSigner>::Failure(directory.error());
    struct stat path_status {};
    if (::fstatat(directory.value().get(), filename.c_str(), &path_status,
                  AT_SYMLINK_NOFOLLOW) != 0) {
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kKeyFileIo));
    }
    auto valid_status = ValidateKeyStatus(path_status);
    if (!valid_status) return Result<ApplicationSigner>::Failure(valid_status.error());

    const int flags = O_RDONLY | O_CLOEXEC
#ifdef O_NOFOLLOW
        | O_NOFOLLOW
#endif
        ;
    FileDescriptor file(::openat(directory.value().get(), filename.c_str(), flags));
    if (file.get() < 0) {
        return Result<ApplicationSigner>::Failure(
            MakeError(errno == ELOOP ? ErrorCode::kKeyFileType : ErrorCode::kKeyFileIo));
    }
    struct stat opened_status {};
    if (::fstat(file.get(), &opened_status) != 0 ||
        opened_status.st_dev != path_status.st_dev ||
        opened_status.st_ino != path_status.st_ino) {
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kKeyFileIo));
    }
    valid_status = ValidateKeyStatus(opened_status);
    if (!valid_status) return Result<ApplicationSigner>::Failure(valid_status.error());

    std::array<std::uint8_t, kKeyFileBytes> bytes{};
    auto read = ReadAll(file.get(), bytes);
    if (!read) {
        sodium_memzero(bytes.data(), bytes.size());
        return Result<ApplicationSigner>::Failure(read.error());
    }
    if (!std::equal(kKeyMagic.begin(), kKeyMagic.end(), bytes.begin())) {
        sodium_memzero(bytes.data(), bytes.size());
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kKeyFileMagic));
    }
    if (LoadU16(bytes, 8U) != kKeyFormatVersion) {
        sodium_memzero(bytes.data(), bytes.size());
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kKeyFileVersion));
    }
    if (LoadU16(bytes, 10U) != static_cast<std::uint16_t>(KeyPurpose::kApplication)) {
        sodium_memzero(bytes.data(), bytes.size());
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kKeyFilePurpose));
    }
    std::array<std::uint8_t, kSeedBytes> seed{};
    std::copy(bytes.begin() + 12, bytes.begin() + 44, seed.begin());
    protocol::Ed25519PublicKey stored_public_key{};
    std::copy(bytes.begin() + 44, bytes.end(), stored_public_key.bytes.begin());
    sodium_memzero(bytes.data(), bytes.size());

    auto signer = FromSeed(seed);
    sodium_memzero(seed.data(), seed.size());
    if (!signer) return signer;
    if (sodium_memcmp(signer.value().public_key().bytes.data(),
                      stored_public_key.bytes.data(), kPublicKeyBytes) != 0) {
        return Result<ApplicationSigner>::Failure(MakeError(ErrorCode::kKeyPublicMismatch));
    }
    return signer;
}

Result<protocol::Ed25519Signature> ApplicationSigner::SignCommand(
    const protocol::SignedCommand& command) const noexcept {
    auto bytes = protocol::CommandSignBytes(command);
    if (!bytes) {
        return Result<protocol::Ed25519Signature>::Failure(bytes.error());
    }
    return SignBytes(bytes.value(), secret_key_);
}

Result<protocol::Ed25519Signature> ApplicationSigner::SignPrivateEnvelope(
    const protocol::PrivateEnvelope& envelope) const noexcept {
    auto bytes = protocol::PrivateEnvelopeSignBytes(envelope);
    if (!bytes) {
        return Result<protocol::Ed25519Signature>::Failure(bytes.error());
    }
    return SignBytes(bytes.value(), secret_key_);
}

Result<void> ApplicationSigner::VerifyCommandSignature(
    const protocol::SignedCommand& command,
    const protocol::Ed25519PublicKey& public_key) noexcept {
    auto bytes = protocol::CommandSignBytes(command);
    if (!bytes) return Result<void>::Failure(bytes.error());
    return VerifyBytes(bytes.value(), command.signature, public_key);
}

Result<void> ApplicationSigner::VerifyPrivateEnvelopeSignature(
    const protocol::PrivateEnvelope& envelope,
    const protocol::Ed25519PublicKey& public_key) noexcept {
    auto bytes = protocol::PrivateEnvelopeSignBytes(envelope);
    if (!bytes) return Result<void>::Failure(bytes.error());
    return VerifyBytes(bytes.value(), envelope.sender_signature, public_key);
}

namespace testing {

void ForceMemoryLockFailure(bool force) noexcept {
    g_force_memory_lock_failure.store(force, std::memory_order_relaxed);
}

} // namespace testing

} // namespace mpv2::identity
