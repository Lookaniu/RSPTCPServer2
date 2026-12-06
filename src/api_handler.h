#ifndef API_HANDLER_H
#define API_HANDLER_H

#include <cstdint>
#include <memory>

#include <sdrplay_api.h>

class ApiHandler
{
public:
  sdrplay_api_ErrT open();
  sdrplay_api_ErrT close();
  sdrplay_api_ErrT apiVersion(float *version);
  sdrplay_api_ErrT lockDeviceApi();
  sdrplay_api_ErrT unlockDeviceApi();
  sdrplay_api_ErrT getDevices(sdrplay_api_DeviceT *devices,
                              unsigned int *count,
                              unsigned int maxCount);
  sdrplay_api_ErrT selectDevice(sdrplay_api_DeviceT *device);
  sdrplay_api_ErrT releaseDevice(sdrplay_api_DeviceT *device);
  sdrplay_api_ErrT getDeviceParams(
      sdrplay_api_DeviceT *device,
      sdrplay_api_DeviceParamsT **params);
  sdrplay_api_ErrT init(sdrplay_api_DeviceT *device,
                        sdrplay_api_CallbackFnsT *callbacks,
                        void *context);
  sdrplay_api_ErrT uninit(sdrplay_api_DeviceT *device);
  sdrplay_api_ErrT update(
      sdrplay_api_DeviceT *device,
      sdrplay_api_TunerSelectT tuner,
      sdrplay_api_ReasonForUpdateT reason,
      sdrplay_api_ReasonForUpdateExtension1T reasonExtension);
};

#endif
