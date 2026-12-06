#ifndef RTL_SDR_LEGACY_H
#define RTL_SDR_LEGACY_H

#include <cstddef>
#include <cstdint>

constexpr std::size_t kMaxQueuedSampleBuffers = 500;
constexpr std::uint32_t kRtlTcpR820tTuner = 5;
constexpr std::uint32_t kRtlTcpGainCount = 28;

struct RtlTcpDongleInfo
{
    char magic[4];
    std::uint32_t tunerType;
    std::uint32_t tunerGainCount;
};
static_assert(sizeof(RtlTcpDongleInfo) == 12,
              "RTL-TCP dongle info must be 12 bytes");

#endif