#include "poker/StateCodec.h"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(
    const std::uint8_t* data,
    std::size_t size) {
    const auto decoded = mpv2::poker::DecodeTableState(
        std::span<const std::uint8_t>{data, size});
    (void)decoded;
    return 0;
}
