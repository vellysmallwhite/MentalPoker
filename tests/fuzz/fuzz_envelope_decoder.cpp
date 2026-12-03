#include "protocol/v2/CanonicalDecoder.h"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static_cast<void>(mpv2::protocol::DecodeSignedPrivateEnvelope(
        std::span<const std::uint8_t>(data, size)));
    return 0;
}
