#pragma once

#include <cstdint>

namespace mpv2::identity {

enum class KeyPurpose : std::uint16_t {
    kApplication = 1,
    kComet = 2,
    kTransport = 3,
    kHpke = 4,
    kThresholdShare = 5,
};

} // namespace mpv2::identity
