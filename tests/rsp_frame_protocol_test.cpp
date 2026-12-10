#include "rsp_frame_protocol.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
  void expect(bool condition, const char *message)
  {
    if (!condition)
    {
      throw std::runtime_error(message);
    }
  }

  void testCrc32c()
  {
    constexpr char input[] = "123456789";
    expect(rspframe::crc32c(
               reinterpret_cast<const std::uint8_t *>(input), 9) ==
               0xe3069283U,
           "CRC-32C does not match the standard check value");
  }

  void testRoundTripAndFragmentedParser()
  {
    rspframe::Frame original;
    original.type = rspframe::kIqData;
    original.sequence = 42;
    original.extensions.push_back({rspframe::kSystemGainTlv, {0, 0, 2, 0xD3}});
    original.payload = {1, 2, 3, 4};

    const std::vector<std::uint8_t> encoded = rspframe::encode(original);
    rspframe::Frame decoded;
    std::size_t decodedLength = 0;
    expect(rspframe::tryDecode(encoded.data(), 7, decoded, decodedLength) ==
               rspframe::ProbeStatus::NeedMore,
           "A partial magic was not reported as incomplete");
    expect(rspframe::tryDecode(encoded.data(), encoded.size(), decoded,
                               decodedLength) ==
               rspframe::ProbeStatus::Complete,
           "A valid encoded frame did not decode");
    expect(decodedLength == encoded.size() && decoded.type == original.type &&
               decoded.sequence == original.sequence &&
               decoded.extensions.size() == 1 &&
               decoded.extensions[0].type == rspframe::kSystemGainTlv &&
               decoded.extensions[0].value == original.extensions[0].value &&
               decoded.payload == original.payload,
           "Decoded frame differed from the encoded frame");

    rspframe::Parser parser;
    parser.append(encoded.data(), 9);
    expect(!parser.next(decoded), "Parser completed an incomplete frame");
    parser.append(encoded.data() + 9, encoded.size() - 9);
    expect(parser.next(decoded), "Parser did not complete a fragmented frame");
    expect(decoded.payload == original.payload,
           "Parser returned the wrong fragmented payload");
  }

  void testRejectsCorruptHeader()
  {
    rspframe::Frame frame;
    frame.type = rspframe::kModeReady;
    std::vector<std::uint8_t> encoded = rspframe::encode(frame);
    encoded[24] ^= 0x01;

    rspframe::Parser parser;
    parser.append(encoded.data(), encoded.size());
    rspframe::Frame decoded;
    bool rejected = false;
    try
    {
      parser.next(decoded);
    }
    catch (const std::runtime_error &)
    {
      rejected = true;
    }
    expect(rejected, "Parser accepted a frame with a corrupt header CRC");

    std::array<std::uint8_t, rspframe::kFixedHeaderSize> badLength{};
    const char magic[] = "RSPFRAME";
    for (std::size_t i = 0; i < sizeof(magic) - 1; ++i)
    {
      badLength[i] = static_cast<std::uint8_t>(magic[i]);
    }
    badLength[8] = rspframe::kVersion;
    badLength[9] = rspframe::kModeReady;
    badLength[12] = 0x10;
    badLength[13] = 0x01;
    std::size_t frameLength = 0;
    expect(rspframe::tryDecode(badLength.data(), badLength.size(), decoded,
                               frameLength) == rspframe::ProbeStatus::Invalid,
           "Decoder accepted an out-of-range header length");
  }
}

int main()
{
  try
  {
    testCrc32c();
    testRoundTripAndFragmentedParser();
    testRejectsCorruptHeader();
  }
  catch (const std::exception &error)
  {
    std::fprintf(stderr, "RSP frame protocol test failed: %s\n", error.what());
    return 1;
  }
  return 0;
}
