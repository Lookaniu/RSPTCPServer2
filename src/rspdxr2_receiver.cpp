#include "rspdxr2_receiver.h"
#include "rsp_api_guard.h"
#include "api_handler.h"
#include "logger.h"
#include "rsp_tcp_api.h"

#include <sdrplay_api.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>

namespace rspdxr2
{
  constexpr std::size_t kMaxDevices = SDRPLAY_MAX_DEVICES;
  constexpr std::uint32_t kMinFrequencyHz = 1000;
  constexpr std::uint32_t kMaxFrequencyHz = 2000000000;
  constexpr std::uint32_t kMinHdrFrequencyHz = kMinFrequencyHz;
  constexpr std::uint32_t kMaxHdrFrequencyHz = 2000000;
  constexpr std::uint32_t kMinSampleRateHz = 2000000 / 64;
  constexpr std::uint32_t kMaxSampleRateHz = 10000000;
  constexpr std::uint32_t kMaxDecimation = 64;
  constexpr std::uint32_t kDabNotch = RSP_TCP_NOTCH_DAB;
  constexpr std::uint32_t kBroadcastNotch = RSP_TCP_NOTCH_BROADCAST;

  std::uint32_t gainBand(std::uint32_t frequencyHz)
  {
    if (frequencyHz < 60000000)
      return 0;
    if (frequencyHz < 120000000)
      return 1;
    if (frequencyHz < 250000000)
      return 2;
    if (frequencyHz < 420000000)
      return 3;
    if (frequencyHz < 1000000000)
      return 4;
    return 5;
  }

  const uint8_t am_gains_lnastates[] = {
      18, 18, 18, 18, 18, 18, 17, 16, 14, 13, 12, 11, 10, 9, 7,
      6, 5, 5, 5, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t am_gains_ifgains[] = {
      59, 55, 52, 48, 45, 41, 41, 40, 43, 42, 42, 41, 41, 40, 42,
      42, 47, 44, 40, 43, 42, 42, 41, 38, 34, 31, 27, 24, 20};
  const uint8_t vhf_gains_lnastates[] = {
      26, 26, 26, 26, 26, 25, 23, 22, 20, 19, 17, 16, 14, 13, 11,
      10, 8, 7, 5, 5, 5, 3, 2, 0, 0, 0, 0, 0, 0};
  const uint8_t vhf_gains_ifgains[] = {
      59, 55, 50, 46, 41, 40, 42, 40, 42, 40, 42, 41, 42, 41, 43,
      41, 43, 41, 49, 45, 40, 42, 40, 42, 38, 33, 29, 24, 20};
  const uint8_t band3_gains_lnastates[] = {
      26, 26, 26, 26, 26, 25, 23, 22, 20, 19, 17, 16, 14, 13, 11,
      10, 8, 7, 5, 5, 5, 3, 2, 0, 0, 0, 0, 0, 0};
  const uint8_t band3_gains_ifgains[] = {
      59, 55, 50, 46, 41, 40, 42, 40, 42, 40, 42, 41, 42, 41, 43,
      41, 43, 41, 49, 45, 40, 42, 40, 42, 38, 33, 29, 24, 20};
  const uint8_t bandx_gains_lnastates[] = {
      27, 27, 27, 27, 27, 26, 24, 23, 21, 20, 18, 17, 15, 14, 12,
      11, 9, 8, 6, 6, 5, 3, 2, 0, 0, 0, 0, 0, 0};
  const uint8_t bandx_gains_ifgains[] = {
      59, 55, 50, 46, 41, 40, 42, 40, 42, 40, 42, 41, 42, 41, 43,
      41, 43, 41, 46, 42, 40, 42, 40, 42, 38, 33, 29, 24, 20};
  const uint8_t band45_gains_lnastates[] = {
      20, 20, 20, 20, 20, 20, 18, 17, 16, 14, 13, 12, 11, 9, 8,
      7, 7, 5, 4, 3, 2, 0, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t band45_gains_ifgains[] = {
      59, 55, 51, 48, 44, 40, 42, 42, 41, 43, 42, 41, 41, 43, 42,
      44, 40, 43, 42, 41, 40, 46, 43, 39, 35, 31, 28, 24, 20};
  const uint8_t lband_gains_lnastates[] = {
      18, 18, 18, 18, 18, 18, 16, 15, 14, 13, 11, 10, 9, 8, 7,
      6, 6, 6, 5, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t lband_gains_ifgains[] = {
      59, 55, 52, 48, 44, 40, 43, 42, 41, 41, 43, 42, 41, 41, 40,
      48, 45, 41, 40, 42, 42, 41, 42, 39, 35, 31, 27, 24, 20};
  const uint8_t hiz_gains_lnastates[] = {
      18, 18, 18, 18, 18, 18, 17, 16, 14, 13, 12, 11, 10, 9, 7,
      6, 5, 5, 5, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t hiz_gains_ifgains[] = {
      59, 55, 52, 48, 45, 41, 41, 40, 43, 42, 42, 41, 41, 40, 42,
      42, 47, 44, 40, 43, 42, 42, 41, 38, 34, 31, 27, 24, 20};
}

class RSPDXR2Receiver::Impl
{
public:
  explicit Impl(std::uint32_t deviceIndex)
      : mDeviceIndex(deviceIndex)
  {
    mInfo.model = "RSPdx-R2";
    mInfo.capabilities =
        RSP_CAPABILITY_AGC | RSP_CAPABILITY_BIAS_T |
        RSP_CAPABILITY_DAB_NOTCH | RSP_CAPABILITY_BROADCAST_NOTCH |
        RSP_CAPABILITY_REF_IN;
    mInfo.tunerCount = 1;
    mInfo.antennaInputCount = 3;
    mInfo.thirdAntennaName = "Antenna C";
    mInfo.thirdAntennaFreqLimitHz = 200000000;
  }

  ~Impl()
  {
    try
    {
      close();
    }
    catch (const std::exception &error)
    {
      std::fprintf(stderr, "Failed to close RSPdx-R2 receiver: %s\n",
                   error.what());
    }
  }

  void open()
  {
    if (mApiOpened)
    {
      throw std::logic_error("RSPdx-R2 receiver is already open");
    }

    checkApiResult("Open", mApi.open());
    ApiOpenGuard openGuard;
    ApiLockGuard lockGuard;

    float apiVersion = 0.0f;
    checkApiResult("ApiVersion", mApi.apiVersion(&apiVersion));
    if (apiVersion != SDRPLAY_API_VERSION)
    {
      throw std::runtime_error("SDRplay API header and runtime versions differ");
    }

    unsigned int deviceCount = static_cast<unsigned int>(mDevices.size());
    checkApiResult("GetDevices",
                   mApi.getDevices(mDevices.data(), &deviceCount,
                                    static_cast<unsigned int>(mDevices.size())));
    if (deviceCount > mDevices.size())
    {
      throw std::runtime_error("SDRplay returned an invalid device count");
    }

    sdrplay_api_DeviceT *selectedDevice = nullptr;
    std::uint32_t matchingDeviceIndex = 0;
    for (unsigned int i = 0; i < deviceCount; ++i)
    {
      if (mDevices[i].hwVer == SDRPLAY_RSPdxR2_ID &&
          matchingDeviceIndex++ == mDeviceIndex)
      {
        selectedDevice = &mDevices[i];
        break;
      }
    }

    if (!selectedDevice)
    {
      throw std::runtime_error("Requested RSPdx-R2 device was not found");
    }

    checkApiResult("SelectDevice", mApi.selectDevice(selectedDevice));
    DeviceSelectionGuard selectionGuard(selectedDevice);
    lockGuard.unlock();

    sdrplay_api_DeviceParamsT *deviceParams = nullptr;
    checkApiResult("GetDeviceParams",
                   mApi.getDeviceParams(selectedDevice->dev, &deviceParams));
    if (!deviceParams || !deviceParams->devParams || !deviceParams->rxChannelA)
    {
      throw std::runtime_error("SDRplay returned incomplete device parameters");
    }

    mDevice = selectedDevice;
    mDeviceParams = deviceParams;
    mChannelParams = deviceParams->rxChannelA;
    mInfo.hardwareVersion = static_cast<std::uint32_t>(selectedDevice->hwVer);
    mApiOpened = true;

    selectionGuard.release();
    openGuard.release();
  }

  void validateNotches(std::uint32_t notches)
  {
    if (notches & ~(rspdxr2::kDabNotch | rspdxr2::kBroadcastNotch))
    {
      throw std::invalid_argument(
          "RSPdx-R2 supports only DAB and broadcast notches");
    }
  }

  void start(const RspReceiverConfig &config)
  {
    requireOpen();
    if (mStarted)
    {
      throw std::logic_error("RSPdx-R2 receiver is already started");
    }
    if (config.frequencyHz < rspdxr2::kMinFrequencyHz ||
        config.frequencyHz > rspdxr2::kMaxFrequencyHz)
    {
      throw std::invalid_argument(
          "RSPdx-R2 frequency must be from 1 kHz to 2 GHz");
    }
    if (config.hdrEnabled &&
        (config.frequencyHz < rspdxr2::kMinHdrFrequencyHz ||
         config.frequencyHz >= rspdxr2::kMaxHdrFrequencyHz))
    {
      throw std::invalid_argument(
          "RSPdx-R2 HDR mode requires an RF frequency from 1 kHz to below 2 MHz");
    }
    if (config.referenceOutputEnabled)
    {
      throw std::invalid_argument(
          "RSPdx-R2 does not support reference-clock output");
    }
    validateNotches(config.notches);
    if (config.antenna == RspAntennaPort::HiZ &&
        config.frequencyHz >= 200000000)
    {
      throw std::invalid_argument(
          "RSPdx-R2 antenna C is only available below 200 MHz");
    }

    const SampleRateSettings rate = sampleRateSettings(config.sampleRateHz);
    mDeviceFailed = false;
    mHasSystemGain.store(false);
    mConfig = config;
    mConfig.gain = gainSettingsForIndex(config.gain.gainIndex);
    mLnaState = mConfig.gain.lnaState;

    mDeviceParams->devParams->fsFreq.fsHz = rate.deviceRateHz;
    mChannelParams->tunerParams.rfFreq.rfHz = config.frequencyHz;
    mChannelParams->tunerParams.bwType = rate.bandwidth;
    mChannelParams->tunerParams.ifType = sdrplay_api_IF_Zero;
    mChannelParams->tunerParams.gain.gRdB = mConfig.gain.ifGainReductionDb;
    mChannelParams->tunerParams.gain.LNAstate = mConfig.gain.lnaState;
    mChannelParams->ctrlParams.dcOffset.DCenable = 1;
    mChannelParams->ctrlParams.dcOffset.IQenable = 1;
    mChannelParams->ctrlParams.decimation.enable = rate.decimation > 1;
    mChannelParams->ctrlParams.decimation.decimationFactor = rate.decimation;
    mChannelParams->ctrlParams.decimation.wideBandSignal = 1;
    mDeviceParams->devParams->rspDxParams.hdrEnable = config.hdrEnabled;

    mCallbacks.StreamACbFn = &Impl::streamCallback;
    mCallbacks.StreamBCbFn = &Impl::streamCallback;
    mCallbacks.EventCbFn = &Impl::eventCallback;

    mStopping = false;
    checkApiResult("Init", mApi.init(mDevice, &mCallbacks, this));
    mStarted = true;

    try
    {
      if (rate.decimation > 1)
      {
        checkUpdateResult(
            "Update decimation",
            mApi.update(mDevice, mDevice->tuner,
                         sdrplay_api_Update_Ctrl_Decimation,
                         sdrplay_api_Update_Ext1_None));
      }
      setGain(mConfig.gain);
      setBiasT(config.biasTEnabled);
      setAntenna(config.antenna);
      setNotches(config.notches);
      if (config.hdrEnabled)
      {
        setHdrMode(true);
      }
    }
    catch (const std::exception &)
    {
      mStopping = true;
      const sdrplay_api_ErrT result = mApi.uninit(mDevice);
      if (result == sdrplay_api_Success)
      {
        mStarted = false;
      }
      else
      {
        std::fprintf(stderr,
                     "Failed to clean up after RSPdx-R2 start failure (%d)\n",
                     static_cast<int>(result));
      }
      throw;
    }
  }

  void stop()
  {
    if (!mStarted)
    {
      return;
    }

    mStopping = true;
    checkApiResult("Uninit", mApi.uninit(mDevice));
    mStarted = false;
  }

  void close()
  {
    stop();

    if (mDevice)
    {
      checkApiResult("ReleaseDevice", mApi.releaseDevice(mDevice));
      mDevice = nullptr;
      mDeviceParams = nullptr;
      mChannelParams = nullptr;
    }

    if (mApiOpened)
    {
      checkApiResult("Close", mApi.close());
      mApiOpened = false;
    }
  }

  bool isHealthy() const { return !mDeviceFailed.load(); }

  void setFrequency(std::uint32_t frequencyHz)
  {
    requireStarted();
    if (frequencyHz < rspdxr2::kMinFrequencyHz ||
        frequencyHz > rspdxr2::kMaxFrequencyHz)
    {
      throw std::invalid_argument(
          "RSPdx-R2 frequency must be from 1 kHz to 2 GHz");
    }
    if (mConfig.hdrEnabled &&
        (frequencyHz < rspdxr2::kMinHdrFrequencyHz ||
         frequencyHz >= rspdxr2::kMaxHdrFrequencyHz))
    {
      throw std::invalid_argument(
          "RSPdx-R2 HDR mode requires an RF frequency from 1 kHz to below 2 MHz");
    }
    if (mConfig.antenna == RspAntennaPort::HiZ &&
        frequencyHz >= 200000000)
    {
      throw std::invalid_argument(
          "RSPdx-R2 antenna C is only available below 200 MHz");
    }
    if (frequencyHz == mConfig.frequencyHz)
    {
      return;
    }

    const bool gainBandChanged =
        rspdxr2::gainBand(mConfig.frequencyHz) !=
        rspdxr2::gainBand(frequencyHz);
    RspGainSettings targetGain = mConfig.gain;
    if (gainBandChanged)
    {
      targetGain =
          gainSettingsForIndex(mConfig.gain.gainIndex, frequencyHz);
      applyGainSettings(targetGain);
    }

    sdrplay_api_ReasonForUpdateT updateReasons =
        sdrplay_api_Update_Tuner_Frf;
    if (gainBandChanged)
    {
      updateReasons = static_cast<sdrplay_api_ReasonForUpdateT>(
          updateReasons | sdrplay_api_Update_Ctrl_Agc |
          sdrplay_api_Update_Tuner_Gr);
    }

    mRfChanged = false;
    mChannelParams->tunerParams.rfFreq.rfHz = frequencyHz;
    loginfo("[RSP] Updating frequency to %u Hz",
            static_cast<unsigned int>(frequencyHz));
    checkUpdateResult("Update frequency",
                      mApi.update(mDevice, mDevice->tuner, updateReasons,
                                  sdrplay_api_Update_Ext1_None));

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!mRfChanged && std::chrono::steady_clock::now() < deadline)
    {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!mRfChanged)
    {
      throw std::runtime_error("RSPdx-R2 frequency update timed out");
    }

    mConfig.frequencyHz = frequencyHz;
    if (gainBandChanged)
    {
      mConfig.gain = targetGain;
      mLnaState = targetGain.lnaState;
    }
  }

  void setSampleRate(std::uint32_t sampleRateHz)
  {
    requireStarted();
    const SampleRateSettings rate = sampleRateSettings(sampleRateHz);

    mDeviceParams->devParams->fsFreq.fsHz = rate.deviceRateHz;
    mChannelParams->tunerParams.bwType = rate.bandwidth;
    mChannelParams->ctrlParams.decimation.enable = rate.decimation > 1;
    mChannelParams->ctrlParams.decimation.decimationFactor = rate.decimation;
    mChannelParams->ctrlParams.decimation.wideBandSignal = 1;
    checkUpdateResult(
        "Update sample rate",
        mApi.update(mDevice, mDevice->tuner,
                     static_cast<sdrplay_api_ReasonForUpdateT>(
                         sdrplay_api_Update_Dev_Fs |
                         sdrplay_api_Update_Ctrl_Decimation),
                     sdrplay_api_Update_Ext1_None));
    checkUpdateResult("Update bandwidth",
                      mApi.update(mDevice, mDevice->tuner,
                                   sdrplay_api_Update_Tuner_BwType,
                                   sdrplay_api_Update_Ext1_None));
    mConfig.sampleRateHz = sampleRateHz;
  }

  void setGain(const RspGainSettings &gain)
  {
    requireStarted();
    applyGainSettings(gain);
    checkUpdateResult(
        "Update gain",
        mApi.update(mDevice, mDevice->tuner,
                     static_cast<sdrplay_api_ReasonForUpdateT>(
                         sdrplay_api_Update_Ctrl_Agc |
                         sdrplay_api_Update_Tuner_Gr),
                     sdrplay_api_Update_Ext1_None));
    mConfig.gain = gain;
    mLnaState = gain.lnaState;
  }

  void applyGainSettings(const RspGainSettings &gain)
  {
    mChannelParams->ctrlParams.agc.enable =
        gain.agcEnabled ? sdrplay_api_AGC_CTRL_EN : sdrplay_api_AGC_DISABLE;
    mChannelParams->ctrlParams.agc.setPoint_dBfs = gain.agcSetPointDbfs;
    mChannelParams->ctrlParams.agc.attack_ms = 500;
    mChannelParams->ctrlParams.agc.decay_ms = 500;
    mChannelParams->ctrlParams.agc.decay_delay_ms = 200;
    mChannelParams->ctrlParams.agc.decay_threshold_dB = 5;
    mChannelParams->tunerParams.gain.gRdB = gain.ifGainReductionDb;
    mChannelParams->tunerParams.gain.LNAstate = gain.lnaState;
  }

  RspGainSettings setGainIndex(std::uint32_t index)
  {
    requireStarted();
    if (index >= 29)
    {
      throw std::invalid_argument("Invalid RSPdx-R2 gain index");
    }
    RspGainSettings gain = gainSettingsForIndex(static_cast<int>(index));
    setGain(gain);
    return gain;
  }

  RspGainSettings gainSettingsForIndex(int index) const
  {
    return gainSettingsForIndex(index, mConfig.frequencyHz);
  }

  RspGainSettings gainSettingsForIndex(int index,
                                       std::uint32_t frequencyHz) const
  {
    if (index < 0 || index >= 29)
    {
      throw std::invalid_argument("Invalid RSPdx-R2 gain index");
    }
    const std::uint8_t *ifGainReductions = nullptr;
    const std::uint8_t *lnaStates = nullptr;
    if (frequencyHz < 60000000)
    {
      ifGainReductions = mConfig.antenna == RspAntennaPort::HiZ
                             ? rspdxr2::hiz_gains_ifgains
                             : rspdxr2::am_gains_ifgains;
      lnaStates = mConfig.antenna == RspAntennaPort::HiZ
                      ? rspdxr2::hiz_gains_lnastates
                      : rspdxr2::am_gains_lnastates;
    }
    else if (frequencyHz < 120000000)
    {
      ifGainReductions = rspdxr2::vhf_gains_ifgains;
      lnaStates = rspdxr2::vhf_gains_lnastates;
    }
    else if (frequencyHz < 250000000)
    {
      ifGainReductions = rspdxr2::band3_gains_ifgains;
      lnaStates = rspdxr2::band3_gains_lnastates;
    }
    else if (frequencyHz < 420000000)
    {
      ifGainReductions = rspdxr2::bandx_gains_ifgains;
      lnaStates = rspdxr2::bandx_gains_lnastates;
    }
    else if (frequencyHz < 1000000000)
    {
      ifGainReductions = rspdxr2::band45_gains_ifgains;
      lnaStates = rspdxr2::band45_gains_lnastates;
    }
    else
    {
      ifGainReductions = rspdxr2::lband_gains_ifgains;
      lnaStates = rspdxr2::lband_gains_lnastates;
    }

    RspGainSettings gain = mConfig.gain;
    gain.gainIndex = index;
    gain.ifGainReductionDb = ifGainReductions[index];
    gain.lnaState = lnaStates[index];
    return gain;
  }

  void setFrequencyCorrection(std::int32_t ppm)
  {
    requireStarted();
    mDeviceParams->devParams->ppm = static_cast<double>(ppm);
    checkUpdateResult(
        "Update frequency correction",
        mApi.update(mDevice, mDevice->tuner, sdrplay_api_Update_Dev_Ppm,
                     sdrplay_api_Update_Ext1_None));
  }

  void setAntenna(RspAntennaPort antenna)
  {
    requireStarted();
    sdrplay_api_RspDx_AntennaSelectT selectedAntenna;
    switch (antenna)
    {
    case RspAntennaPort::A:
      selectedAntenna = sdrplay_api_RspDx_ANTENNA_A;
      break;
    case RspAntennaPort::B:
      selectedAntenna = sdrplay_api_RspDx_ANTENNA_B;
      break;
    case RspAntennaPort::HiZ:
      if (mConfig.frequencyHz >= 200000000)
      {
        throw std::invalid_argument(
            "RSPdx-R2 antenna C is only available below 200 MHz");
      }
      selectedAntenna = sdrplay_api_RspDx_ANTENNA_C;
      break;
    default:
      throw std::invalid_argument("Invalid RSPdx-R2 antenna");
    }

    mDeviceParams->devParams->rspDxParams.antennaSel = selectedAntenna;
    checkUpdateResult("Update antenna",
                      mApi.update(mDevice, mDevice->tuner,
                                   sdrplay_api_Update_None,
                                   sdrplay_api_Update_RspDx_AntennaControl));
    mConfig.antenna = antenna;
  }

  void setBiasT(bool enabled)
  {
    requireStarted();
    mDeviceParams->devParams->rspDxParams.biasTEnable = enabled;
    checkUpdateResult("Update Bias-T",
                      mApi.update(mDevice, mDevice->tuner,
                                   sdrplay_api_Update_None,
                                   sdrplay_api_Update_RspDx_BiasTControl));
    mConfig.biasTEnabled = enabled;
  }

  void setReferenceOutput(bool enabled)
  {
    requireOpen();
    if (enabled)
    {
      throw std::invalid_argument(
          "RSPdx-R2 does not support reference-clock output");
    }
    mConfig.referenceOutputEnabled = false;
  }

  void setHdrMode(bool enabled)
  {
    requireStarted();
    if (enabled &&
        (mConfig.frequencyHz < rspdxr2::kMinHdrFrequencyHz ||
         mConfig.frequencyHz >= rspdxr2::kMaxHdrFrequencyHz))
    {
      throw std::invalid_argument(
          "RSPdx-R2 HDR mode requires an RF frequency from 1 kHz to below 2 MHz");
    }
    mDeviceParams->devParams->rspDxParams.hdrEnable = enabled;
    checkUpdateResult(
        "Update HDR mode",
        mApi.update(mDevice, mDevice->tuner, sdrplay_api_Update_None,
                     sdrplay_api_Update_RspDx_HdrEnable));
    mConfig.hdrEnabled = enabled;
    loginfo("[RSP] HDR mode %s", enabled ? "enabled" : "disabled");
  }

  void setNotches(std::uint32_t notches)
  {
    requireStarted();
    validateNotches(notches);

    mDeviceParams->devParams->rspDxParams.rfDabNotchEnable =
        (notches & rspdxr2::kDabNotch) != 0;
    mDeviceParams->devParams->rspDxParams.rfNotchEnable =
        (notches & rspdxr2::kBroadcastNotch) != 0;
    checkUpdateResult(
        "Update notches",
        mApi.update(
            mDevice, mDevice->tuner, sdrplay_api_Update_None,
            static_cast<sdrplay_api_ReasonForUpdateExtension1T>(
                sdrplay_api_Update_RspDx_RfDabNotchControl |
                sdrplay_api_Update_RspDx_RfNotchControl)));
    mConfig.notches = notches;
    loginfo("[RSP] Notch filters set: DAB=%u, broadcast=%u",
            static_cast<unsigned int>(
               (notches & rspdxr2::kDabNotch) != 0),
            static_cast<unsigned int>(
               (notches & rspdxr2::kBroadcastNotch) != 0));
  }

  void setSampleCallback(RspSampleCallback callback, void *context)
  {
    if (mStarted)
    {
      throw std::logic_error(
          "Set the RSPdx-R2 sample callback before starting the receiver");
    }
    mSampleCallback = callback;
    mSampleContext = context;
  }

  RspDeviceInfo deviceInfo() const { return mInfo; }
  std::optional<std::int32_t> systemGainTenthsDb() const noexcept
  {
    if (!mHasSystemGain.load())
    {
      return std::nullopt;
    }
    return mSystemGainTenthsDb.load();
  }

  SampleRateSettings sampleRateSettings(std::uint32_t sampleRateHz)
  {
    if (sampleRateHz < rspdxr2::kMinSampleRateHz || sampleRateHz > rspdxr2::kMaxSampleRateHz)
    {
      throw std::invalid_argument("Unsupported RSPdx-R2 sample rate");
    }

    unsigned int decimation = 1;
    while (sampleRateHz * decimation < 2000000 &&
           decimation < rspdxr2::kMaxDecimation)
    {
      decimation *= 2;
    }

    return {static_cast<double>(sampleRateHz) * decimation, decimation,
            bandwidthForSampleRate(sampleRateHz)};
  }

private:
  void requireOpen() const
  {
    if (!mApiOpened || !mDevice || !mDeviceParams || !mChannelParams)
    {
      throw std::logic_error("RSPdx-R2 receiver is not open");
    }
  }

  void requireStarted() const
  {
    requireOpen();
    if (!mStarted)
    {
      throw std::logic_error("RSPdx-R2 receiver is not started");
    }
    if (mDeviceFailed.load())
    {
      throw std::runtime_error("RSPdx-R2 device reported a failure");
    }
  }

  void checkUpdateResult(const char *operation, sdrplay_api_ErrT result)
  {
    if (result == sdrplay_api_ServiceNotResponding)
    {
      mDeviceFailed = true;
    }
    checkApiResult(operation, result);
  }

  static void streamCallback(short *iSamples, short *qSamples,
                             sdrplay_api_StreamCbParamsT *params, unsigned int count,
                             unsigned int, void *context)
  {
    Impl *receiver = static_cast<Impl *>(context);
    if (receiver && params && params->rfChanged)
    {
      receiver->mRfChanged = true;
    }
    if (receiver && receiver->mSampleCallback)
    {
      receiver->mSampleCallback(iSamples, qSamples, count,
                                receiver->mSampleContext);
    }
  }

  static void eventCallback(sdrplay_api_EventT event,
                            sdrplay_api_TunerSelectT tuner,
                            sdrplay_api_EventParamsT *params, void *context)
  {
    Impl *receiver = static_cast<Impl *>(context);
    if (!receiver)
    {
      return;
    }

    switch (event)
    {
    case sdrplay_api_GainChange:
      if (params && params->gainParams.gRdB < 200)
      {
        const double currentGain = params->gainParams.currGain;
        if (std::isfinite(currentGain) &&
            currentGain >= std::numeric_limits<std::int32_t>::min() / 10.0 &&
            currentGain <= std::numeric_limits<std::int32_t>::max() / 10.0)
        {
          receiver->mSystemGainTenthsDb.store(
              static_cast<std::int32_t>(std::lround(currentGain * 10.0)));
          receiver->mHasSystemGain.store(true);
        }
        loginfo("[RSP] IF Gain (GR): %u dB, LNA GR: %u dB, LNA State: %u, "
                "System Gain: %0.1f dB",
                static_cast<unsigned int>(params->gainParams.gRdB),
                static_cast<unsigned int>(params->gainParams.lnaGRdB),
                static_cast<unsigned int>(receiver->mLnaState.load()),
                params->gainParams.currGain);
      }
      break;
    case sdrplay_api_PowerOverloadChange:
    {
      if (receiver->mStopping.load())
      {
        break;
      }

      const sdrplay_api_ErrT result = receiver->mApi.update(
          receiver->mDevice, tuner,
          sdrplay_api_Update_Ctrl_OverloadMsgAck,
          sdrplay_api_Update_Ext1_None);
      if (result != sdrplay_api_Success &&
          !(result == sdrplay_api_NotInitialised &&
            receiver->mStopping.load()))
      {
        receiver->mDeviceFailed = true;
        logerr("[RSP] Failed to acknowledge ADC overload (%d)",
               static_cast<int>(result));
      }

      if (params &&
          params->powerOverloadParams.powerOverloadChangeType ==
              sdrplay_api_Overload_Detected)
      {
        loginfo("[RSP] ADC Overload detected");
      }
      else if (params &&
               params->powerOverloadParams.powerOverloadChangeType ==
                   sdrplay_api_Overload_Corrected)
      {
        loginfo("[RSP] ADC Overload corrected");
      }
      break;
    }
    case sdrplay_api_DeviceRemoved:
      receiver->mDeviceFailed = true;
      logerr("[RSP] Device removed");
      break;
    case sdrplay_api_RspDuoModeChange:
      loginfo("[RSP] RSPduo mode changed");
      break;
    case sdrplay_api_DeviceFailure:
      receiver->mDeviceFailed = true;
      logerr("[RSP] Device failure");
      break;
    }
  }

  std::uint32_t mDeviceIndex;
  ApiHandler mApi;
  std::array<sdrplay_api_DeviceT, rspdxr2::kMaxDevices> mDevices{};
  sdrplay_api_DeviceT *mDevice = nullptr;
  sdrplay_api_DeviceParamsT *mDeviceParams = nullptr;
  sdrplay_api_RxChannelParamsT *mChannelParams = nullptr;
  sdrplay_api_CallbackFnsT mCallbacks{};
  RspSampleCallback mSampleCallback = nullptr;
  void *mSampleContext = nullptr;
  RspReceiverConfig mConfig;
  RspDeviceInfo mInfo;
  bool mApiOpened = false;
  bool mStarted = false;
  std::atomic<int> mLnaState{0};
  std::atomic<std::int32_t> mSystemGainTenthsDb{0};
  std::atomic<bool> mHasSystemGain{false};
  std::atomic<bool> mDeviceFailed{false};
  std::atomic<bool> mRfChanged{false};
  std::atomic<bool> mStopping{false};
};

RSPDXR2Receiver::RSPDXR2Receiver(std::uint32_t deviceIndex)
    : mImpl(new Impl(deviceIndex))
{
}

RSPDXR2Receiver::~RSPDXR2Receiver() = default;

void RSPDXR2Receiver::open() { mImpl->open(); }
void RSPDXR2Receiver::start(const RspReceiverConfig &config)
{
  mImpl->start(config);
}
void RSPDXR2Receiver::stop() { mImpl->stop(); }
void RSPDXR2Receiver::close() { mImpl->close(); }
bool RSPDXR2Receiver::isHealthy() const { return mImpl->isHealthy(); }
void RSPDXR2Receiver::setFrequency(std::uint32_t frequencyHz)
{
  mImpl->setFrequency(frequencyHz);
}
void RSPDXR2Receiver::setSampleRate(std::uint32_t sampleRateHz)
{
  mImpl->setSampleRate(sampleRateHz);
}
void RSPDXR2Receiver::setGain(const RspGainSettings &gain)
{
  mImpl->setGain(gain);
}
RspGainSettings RSPDXR2Receiver::setGainIndex(std::uint32_t index)
{
  return mImpl->setGainIndex(index);
}
void RSPDXR2Receiver::setFrequencyCorrection(std::int32_t ppm)
{
  mImpl->setFrequencyCorrection(ppm);
}
void RSPDXR2Receiver::setAntenna(RspAntennaPort antenna)
{
  mImpl->setAntenna(antenna);
}
void RSPDXR2Receiver::setBiasT(bool enabled) { mImpl->setBiasT(enabled); }
void RSPDXR2Receiver::setReferenceOutput(bool enabled)
{
  mImpl->setReferenceOutput(enabled);
}
void RSPDXR2Receiver::setHdrMode(bool enabled)
{
  mImpl->setHdrMode(enabled);
}
void RSPDXR2Receiver::setNotches(std::uint32_t notches)
{
  mImpl->setNotches(notches);
}
void RSPDXR2Receiver::setSampleCallback(RspSampleCallback callback,
                                        void *context)
{
  mImpl->setSampleCallback(callback, context);
}
RspDeviceInfo RSPDXR2Receiver::deviceInfo() const
{
  return mImpl->deviceInfo();
}
std::optional<std::int32_t> RSPDXR2Receiver::systemGainTenthsDb() const noexcept
{
  return mImpl->systemGainTenthsDb();
}

SampleRateSettings RSPDXR2Receiver::sampleRateSettings(std::uint32_t sampleRateHz)
{
  return mImpl->sampleRateSettings(sampleRateHz);
}

void RSPDXR2Receiver::validateNotches(std::uint32_t notches)
{
  mImpl->validateNotches(notches);
}