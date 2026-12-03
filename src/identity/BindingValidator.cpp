#include "identity/BindingValidator.h"

#include "identity/ApplicationSigner.h"
#include "protocol/v2/CanonicalEncoder.h"

#include <algorithm>

namespace mpv2::identity {

protocol::Result<void> VerifyCommand(
    const protocol::SignedCommand& command,
    const protocol::EpochConfig& epoch_config,
    const CommandBinding& binding) noexcept {
    using protocol::ErrorCode;
    using protocol::MakeError;
    using protocol::Result;

    const auto valid_epoch = protocol::ValidateEpochConfig(epoch_config);
    if (!valid_epoch) return Result<void>::Failure(valid_epoch.error());
    if (command.protocol_version != protocol::kProtocolVersion) {
        return Result<void>::Failure(MakeError(ErrorCode::kInvalidVersion));
    }
    if (command.chain_id != binding.chain_id) {
        return Result<void>::Failure(MakeError(ErrorCode::kChainMismatch));
    }
    if (command.epoch_id != binding.epoch_id ||
        command.epoch_id != epoch_config.epoch_id) {
        return Result<void>::Failure(MakeError(ErrorCode::kEpochMismatch));
    }
    if (command.hand_id != binding.hand_id) {
        return Result<void>::Failure(MakeError(ErrorCode::kHandMismatch));
    }
    if (command.expires_at_height.value() == 0U ||
        binding.current_height.value() > command.expires_at_height.value()) {
        return Result<void>::Failure(MakeError(ErrorCode::kCommandExpired));
    }
    // Encoding validates known type, payload limits, and epoch/hand-level rules.
    const auto canonical = protocol::EncodeUnsignedCommand(command);
    if (!canonical) return Result<void>::Failure(canonical.error());

    const auto validator = std::find_if(
        epoch_config.validators.begin(), epoch_config.validators.end(),
        [&command](const protocol::ValidatorConfig& candidate) {
            return candidate.validator_id == command.signer_id;
        });
    if (validator == epoch_config.validators.end()) {
        return Result<void>::Failure(MakeError(ErrorCode::kSignerUnknown));
    }
    return ApplicationSigner::VerifyCommandSignature(
        command, validator->application_public_key);
}

} // namespace mpv2::identity
