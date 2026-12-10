#include "rsp_frame_protocol.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

namespace rspframe
{
  namespace
  {
    constexpr std::uint8_t kMagic[] = {'R', 'S', 'P', 'F',
                                        'R', 'A', 'M', 'E'};
    constexpr std::size_t kCrcOffset = 24;
    constexpr std::size_t kParserExtraCapacity = 8192;

    std::uint16_t readU16(const std::uint8_t *data)
    {
      return static_cast<std::uint16_t>(
          (static_cast<std::uint16_t>(data[0]) << 8) | data[1]);
    }

    void writeU16(std::uint8_t *data, std::uint16_t value)
    {
      data[0] = static_cast<std::uint8_t>(value >> 8);
      data[1] = static_cast<std::uint8_t>(value);
    }
  }

  std::uint32_t readU32(const std::uint8_t *data)
  {
    return (static_cast<std::uint32_t>(data[0]) << 24) |
           (static_cast<std::uint32_t>(data[1]) << 16) |
           (static_cast<std::uint32_t>(data[2]) << 8) |
           static_cast<std::uint32_t>(data[3]);
  }

  void writeU32(std::uint8_t *data, std::uint32_t value)
  {
    data[0] = static_cast<std::uint8_t>(value >> 24);
    data[1] = static_cast<std::uint8_t>(value >> 16);
    data[2] = static_cast<std::uint8_t>(value >> 8);
    data[3] = static_cast<std::uint8_t>(value);
  }

  std::uint32_t crc32c(const std::uint8_t *data, std::size_t length)
  {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = 0; i < length; ++i)
    {
      crc ^= data[i];
      for (unsigned int bit = 0; bit < 8; ++bit)
      {
        crc = (crc >> 1) ^ ((crc & 1U) ? 0x82f63b78U : 0U);
      }
    }
    return crc ^ 0xffffffffU;
  }

  std::vector<std::uint8_t> encode(const Frame &frame)
  {
    std::size_t headerLength = kFixedHeaderSize;
    for (const Tlv &extension : frame.extensions)
    {
      if (extension.value.size() > std::numeric_limits<std::uint16_t>::max() ||
          headerLength > kMaxHeaderSize - 4 ||
          extension.value.size() > kMaxHeaderSize - headerLength - 4)
      {
        throw std::invalid_argument("RSP frame header extension is too large");
      }
      headerLength += 4 + extension.value.size();
    }
    if (headerLength > kMaxHeaderSize ||
        frame.payload.size() > kMaxPayloadSize)
    {
      throw std::invalid_argument("RSP frame exceeds version-1 size limits");
    }

    std::vector<std::uint8_t> bytes(headerLength + frame.payload.size(), 0);
    std::copy(std::begin(kMagic), std::end(kMagic), bytes.begin());
    bytes[8] = kVersion;
    bytes[9] = frame.type;
    writeU16(bytes.data() + 12, static_cast<std::uint16_t>(headerLength));
    writeU32(bytes.data() + 16,
             static_cast<std::uint32_t>(frame.payload.size()));
    writeU32(bytes.data() + 20, frame.sequence);

    std::size_t offset = kFixedHeaderSize;
    for (const Tlv &extension : frame.extensions)
    {
      writeU16(bytes.data() + offset, extension.type);
      writeU16(bytes.data() + offset + 2,
               static_cast<std::uint16_t>(extension.value.size()));
      std::copy(extension.value.begin(), extension.value.end(),
                bytes.begin() + static_cast<std::ptrdiff_t>(offset + 4));
      offset += 4 + extension.value.size();
    }
    std::copy(frame.payload.begin(), frame.payload.end(),
              bytes.begin() + static_cast<std::ptrdiff_t>(headerLength));
    writeU32(bytes.data() + kCrcOffset, crc32c(bytes.data(), headerLength));
    return bytes;
  }

  ProbeStatus tryDecode(const std::uint8_t *data, std::size_t length,
                        Frame &frame, std::size_t &frameLength)
  {
    frameLength = 0;
    if (length == 0)
    {
      return ProbeStatus::NeedMore;
    }
    if (!data)
    {
      return ProbeStatus::Invalid;
    }
    const std::size_t magicBytes = std::min(length, sizeof(kMagic));
    if (!std::equal(data, data + magicBytes, std::begin(kMagic)))
    {
      return ProbeStatus::Invalid;
    }
    if (length < sizeof(kMagic))
    {
      return ProbeStatus::NeedMore;
    }
    if (length < kFixedHeaderSize)
    {
      return ProbeStatus::NeedMore;
    }
    if (data[8] != kVersion || data[10] != 0 || data[11] != 0 ||
        data[14] != 0 || data[15] != 0)
    {
      return ProbeStatus::Invalid;
    }

    const std::size_t headerLength = readU16(data + 12);
    const std::size_t payloadLength = readU32(data + 16);
    if (headerLength < kFixedHeaderSize || headerLength > kMaxHeaderSize ||
        payloadLength > kMaxPayloadSize)
    {
      return ProbeStatus::Invalid;
    }
    if (length < headerLength)
    {
      return ProbeStatus::NeedMore;
    }

    std::vector<std::uint8_t> header(data, data + headerLength);
    const std::uint32_t expectedCrc = readU32(header.data() + kCrcOffset);
    std::fill(header.begin() + static_cast<std::ptrdiff_t>(kCrcOffset),
              header.begin() + static_cast<std::ptrdiff_t>(kCrcOffset + 4), 0);
    if (crc32c(header.data(), header.size()) != expectedCrc)
    {
      return ProbeStatus::Invalid;
    }

    Frame decoded;
    decoded.type = data[9];
    decoded.sequence = readU32(data + 20);
    std::size_t offset = kFixedHeaderSize;
    while (offset < headerLength)
    {
      if (headerLength - offset < 4)
      {
        return ProbeStatus::Invalid;
      }
      const std::size_t valueLength = readU16(data + offset + 2);
      if (valueLength > headerLength - offset - 4)
      {
        return ProbeStatus::Invalid;
      }
      Tlv extension;
      extension.type = readU16(data + offset);
      extension.value.assign(data + offset + 4,
                             data + offset + 4 + valueLength);
      decoded.extensions.push_back(std::move(extension));
      offset += 4 + valueLength;
    }

    if (payloadLength > std::numeric_limits<std::size_t>::max() -
                            headerLength)
    {
      return ProbeStatus::Invalid;
    }
    const std::size_t totalLength = headerLength + payloadLength;
    if (length < totalLength)
    {
      return ProbeStatus::NeedMore;
    }
    decoded.payload.assign(data + headerLength, data + totalLength);
    frame = std::move(decoded);
    frameLength = totalLength;
    return ProbeStatus::Complete;
  }

  void Parser::append(const std::uint8_t *data, std::size_t length)
  {
    if (length == 0)
    {
      return;
    }
    if (!data)
    {
      throw std::invalid_argument("Cannot append a null RSP frame buffer");
    }
    const std::size_t capacity =
        kMaxHeaderSize + kMaxPayloadSize + kParserExtraCapacity;
    if (length > capacity || mBuffer.size() > capacity - length)
    {
      throw std::runtime_error("RSP frame input buffer exceeds size limit");
    }
    mBuffer.insert(mBuffer.end(), data, data + length);
  }

  bool Parser::next(Frame &frame)
  {
    if (mBuffer.empty())
    {
      return false;
    }
    std::size_t frameLength = 0;
    const ProbeStatus status =
        tryDecode(mBuffer.data(), mBuffer.size(), frame, frameLength);
    if (status == ProbeStatus::NeedMore)
    {
      return false;
    }
    if (status == ProbeStatus::Invalid)
    {
      throw std::runtime_error("Malformed RSP frame envelope");
    }
    mBuffer.erase(mBuffer.begin(),
                  mBuffer.begin() + static_cast<std::ptrdiff_t>(frameLength));
    return true;
  }
}
