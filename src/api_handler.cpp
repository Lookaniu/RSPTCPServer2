#include "api_handler.h"

sdrplay_api_ErrT ApiHandler::open()
{
  return sdrplay_api_Open();
}

sdrplay_api_ErrT ApiHandler::close()
{
  return sdrplay_api_Close();
}

sdrplay_api_ErrT ApiHandler::apiVersion(float *version)
{
  return sdrplay_api_ApiVersion(version);
}

sdrplay_api_ErrT ApiHandler::lockDeviceApi()
{
  return sdrplay_api_LockDeviceApi();
}

sdrplay_api_ErrT ApiHandler::unlockDeviceApi()
{
  return sdrplay_api_UnlockDeviceApi();
}

sdrplay_api_ErrT ApiHandler::getDevices(sdrplay_api_DeviceT *devices,
                                        unsigned int *count,
                                        unsigned int maxCount)
{
  return sdrplay_api_GetDevices(devices, count, maxCount);
}

sdrplay_api_ErrT ApiHandler::selectDevice(sdrplay_api_DeviceT *device)
{
  return sdrplay_api_SelectDevice(device);
}

sdrplay_api_ErrT ApiHandler::releaseDevice(sdrplay_api_DeviceT *device)
{
  return sdrplay_api_ReleaseDevice(device);
}

sdrplay_api_ErrT ApiHandler::getDeviceParams(
    sdrplay_api_DeviceT *device,
    sdrplay_api_DeviceParamsT **params)
{
  return sdrplay_api_GetDeviceParams(device, params);
}

sdrplay_api_ErrT ApiHandler::init(sdrplay_api_DeviceT *device,
                                  sdrplay_api_CallbackFnsT *callbacks,
                                  void *context)
{
  return sdrplay_api_Init(device->dev, callbacks, context);
}

sdrplay_api_ErrT ApiHandler::uninit(sdrplay_api_DeviceT *device)
{
  return sdrplay_api_Uninit(device->dev);
}

sdrplay_api_ErrT ApiHandler::update(
    sdrplay_api_DeviceT *device,
    sdrplay_api_TunerSelectT tuner,
    sdrplay_api_ReasonForUpdateT reason,
    sdrplay_api_ReasonForUpdateExtension1T reasonExtension)
{
  return sdrplay_api_Update(device->dev, tuner, reason, reasonExtension);
}
