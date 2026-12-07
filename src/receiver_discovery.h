#ifndef RECEIVER_DISCOVERY_H
#define RECEIVER_DISCOVERY_H

#include <cstdint>

class ReceiverDiscovery
{
public:
  struct Selection
  {
    int hardwareVersion;
    std::uint32_t modelIndex;
  };

  static Selection discover(std::uint32_t deviceIndex);
};

#endif
