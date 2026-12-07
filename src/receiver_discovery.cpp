#include "receiver_discovery.h"

#include "api_handler.h"
#include "rsp_api_guard.h"

#include <array>
#include <stdexcept>

class ReceiverDiscoveryApi : private RSPAPIGuard
{
public:
  static ReceiverDiscovery::Selection discover(std::uint32_t deviceIndex)
  {
    ApiHandler api;
    checkApiResult("Open", api.open());
    ApiOpenGuard openGuard;
    ApiLockGuard lockGuard;

    float apiVersion = 0.0f;
    checkApiResult("ApiVersion", api.apiVersion(&apiVersion));
    if (apiVersion != SDRPLAY_API_VERSION)
    {
      throw std::runtime_error(
          "SDRplay API header and runtime versions differ");
    }

    std::array<sdrplay_api_DeviceT, SDRPLAY_MAX_DEVICES> devices{};
    unsigned int deviceCount = static_cast<unsigned int>(devices.size());
    checkApiResult("GetDevices",
                   api.getDevices(devices.data(), &deviceCount,
                                  static_cast<unsigned int>(devices.size())));
    if (deviceCount > devices.size())
    {
      throw std::runtime_error("SDRplay returned an invalid device count");
    }
    if (deviceIndex >= deviceCount)
    {
      throw std::runtime_error(
          "Requested SDRplay device number is not present in the available "
          "device list");
    }

    const int hardwareVersion = devices[deviceIndex].hwVer;
    std::uint32_t modelIndex = 0;
    for (std::uint32_t i = 0; i < deviceIndex; ++i)
    {
      if (devices[i].hwVer == hardwareVersion)
      {
        ++modelIndex;
      }
    }
    return {hardwareVersion, modelIndex};
  }
};

ReceiverDiscovery::Selection
ReceiverDiscovery::discover(std::uint32_t deviceIndex)
{
  return ReceiverDiscoveryApi::discover(deviceIndex);
}
