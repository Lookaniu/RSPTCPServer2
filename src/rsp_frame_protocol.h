#ifndef RSP_FRAME_PROTOCOL_H
#define RSP_FRAME_PROTOCOL_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rspframe
{
  constexpr std::size_t kFixedHeaderSize = 28;
  constexpr std::size_t kMaxHeaderSize = 4096;
  constexpr std::size_t kMaxPayloadSize = 16U * 1024U * 1024U;
  constexpr std::uint8_t kVersion = 1;
  constexpr std::uint8_t kIqData = 0x01;
  constexpr std::uint8_t kCommandAck = 0x02;
  constexpr std::uint8_t kModeReady = 0x03;
  constexpr std::uint8_t kCommand = 0x20;
  constexpr std::uint16_t kSystemGainTlv = 0x0001;

  struct Tlv
  {
    std::uint16_t type = 0;
    std::vector<std::uint8_t> value;
  };

  struct Frame
  {
    std::uint8_t type = 0;
    std::uint32_t sequence = 0;
    std::vector<Tlv> extensions;
    std::vector<std::uint8_t> payload;
  };

  enum class ProbeStatus
  {
    NeedMore,
    Invalid,
    Complete
  };

  std::uint32_t readU32(const std::uint8_t *data);
  void writeU32(std::uint8_t *data, std::uint32_t value);
  std::uint32_t crc32c(const std::uint8_t *data, std::size_t length);
  std::vector<std::uint8_t> encode(const Frame &frame);
  ProbeStatus tryDecode(const std::uint8_t *data, std::size_t length,
                        Frame &frame, std::size_t &frameLength);

  class Parser
  {
  public:
    void append(const std::uint8_t *data, std::size_t length);
    bool next(Frame &frame);

  private:
    std::vector<std::uint8_t> mBuffer;
  };
}

#endif
