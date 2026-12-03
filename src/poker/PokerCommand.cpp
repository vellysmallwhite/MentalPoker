#include "poker/PokerCommand.h"

namespace mpv2::poker {

protocol::Result<DecodedSignedPokerCommand> DecodeSignedPokerCommand(
    const protocol::SignedCommand& command) noexcept {
    auto payload = protocol::DecodePokerPayload(command.command_type, command.payload);
    if (!payload) {
        return protocol::Result<DecodedSignedPokerCommand>::Failure(payload.error());
    }
    return protocol::Result<DecodedSignedPokerCommand>::Success(
        DecodedSignedPokerCommand{
            command.signer_id,
            command.hand_id,
            std::move(payload.value()),
        });
}

} // namespace mpv2::poker
