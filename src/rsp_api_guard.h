#ifndef RSP_API_GUARD_H
#define RSP_API_GUARD_H
#include <sdrplay_api.h>

#include <stdexcept>
#include <string>

class RSPApiError : public std::runtime_error
{
public:
  RSPApiError(const char *operation, sdrplay_api_ErrT error)
      : std::runtime_error(std::string(operation) +
                           " failed with SDRplay API error " +
                           std::to_string(static_cast<int>(error))),
        mCode(static_cast<int>(error))
  {
  }

  int code() const noexcept { return mCode; }

private:
  int mCode;
};

class RSPAPIGuard {
    protected:
    static void throwApiError(const char *operation, sdrplay_api_ErrT error)
  {
    throw RSPApiError(operation, error);
  }

  static void checkApiResult(const char *operation, sdrplay_api_ErrT error)
  {
    if (error != sdrplay_api_Success)
    {
      throwApiError(operation, error);
    }
  }
};

class ApiLockGuard : public RSPAPIGuard
  {
  public:
    ApiLockGuard()
    {
      checkApiResult("LockDeviceApi", sdrplay_api_LockDeviceApi());
    }

    ~ApiLockGuard()
    {
      if (mLocked)
      {
        const sdrplay_api_ErrT result = sdrplay_api_UnlockDeviceApi();
        if (result != sdrplay_api_Success)
        {
          std::fprintf(stderr, "Failed to unlock SDRplay device API (%d)\n",
                       static_cast<int>(result));
        }
      }
    }

    void unlock()
    {
      checkApiResult("UnlockDeviceApi", sdrplay_api_UnlockDeviceApi());
      mLocked = false;
    }

  private:
    bool mLocked = true;
  };

  class ApiOpenGuard : public RSPAPIGuard
  {
  public:
    ~ApiOpenGuard()
    {
      if (mActive)
      {
        const sdrplay_api_ErrT result = sdrplay_api_Close();
        if (result != sdrplay_api_Success)
        {
          std::fprintf(stderr, "Failed to close SDRplay API (%d)\n",
                       static_cast<int>(result));
        }
      }
    }

    void release() { mActive = false; }

  private:
    bool mActive = true;
  };

  class DeviceSelectionGuard
  {
  public:
    explicit DeviceSelectionGuard(sdrplay_api_DeviceT *device)
        : mDevice(device)
    {
    }

    ~DeviceSelectionGuard()
    {
      if (mActive)
      {
        const sdrplay_api_ErrT result = sdrplay_api_ReleaseDevice(mDevice);
        if (result != sdrplay_api_Success)
        {
          std::fprintf(stderr, "Failed to release SDRplay device (%d)\n",
                       static_cast<int>(result));
        }
      }
    }

    void release() { mActive = false; }

  private:
    sdrplay_api_DeviceT *mDevice;
    bool mActive = true;
  };


#endif
