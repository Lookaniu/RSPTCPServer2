#include "rsp1_receiver.h"
#include "api_handler.h"
#include "rsp_api_guard.h"
#include "logger.h"
#include "rsp_tcp_api.h"

#include <sdrplay_api.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>

namespace rsp1
{
  constexpr std::size_t kMaxDevices = SDRPLAY_MAX_DEVICES;
  constexpr std::uint32_t kMinFrequencyHz = 10000;
  constexpr std::uint32_t kMaxFrequencyHz = 2000000000;
  constexpr std::uint32_t kMinSampleRateHz = 2000000 / 64;
  constexpr std::uint32_t kMaxSampleRateHz = 10000000;
  constexpr std::uint32_t kMaxDecimation = 64;

  const std::uint8_t amLna[] = {
      8,8,8,8,8,8,7,7,7,7,7,6,5,5,4,4,4,2,2,1,0,0,0,0,0,0,0,0,0};
  const std::uint8_t amIf[] = {
      59,55,52,48,44,41,56,52,49,45,41,44,45,41,48,44,40,45,42,43,
      49,46,42,38,35,31,27,24,20};
  const std::uint8_t band45Lna[] = {
      5,5,5,5,5,5,5,4,4,4,4,4,4,4,3,3,2,2,1,0,0,0,0,0,0,0,0,0,0};
  const std::uint8_t band45If[] = {
      59,56,53,50,48,45,42,58,55,52,49,47,44,41,43,40,44,41,42,46,
      43,40,37,34,31,29,26,23,20};
  const std::uint8_t lbandLna[] = {
      4,4,4,4,4,4,4,4,3,3,3,3,3,3,3,2,2,1,1,0,0,0,0,0,0,0,0,0,0};
  const std::uint8_t lbandIf[] = {
      59,56,54,51,48,45,43,40,56,54,51,48,45,43,40,43,41,44,41,44,
      42,39,36,34,31,28,25,23,20};

  std::uint32_t gainBand(std::uint32_t frequencyHz)
  {
    if (frequencyHz < 60000000) return 0;
    if (frequencyHz < 120000000) return 1;
    if (frequencyHz < 250000000) return 2;
    if (frequencyHz < 420000000) return 3;
    if (frequencyHz < 600000000) return 4;
    return 5;
  }
}

class RSP1Receiver::Impl
{
public:
  explicit Impl(std::uint32_t deviceIndex) : mDeviceIndex(deviceIndex)
  {
    mInfo.model = "RSP1";
    mInfo.capabilities = RSP_CAPABILITY_AGC;
    mInfo.tunerCount = 1;
  }

  ~Impl()
  {
    try { close(); }
    catch (const std::exception &error)
    {
      std::fprintf(stderr, "Failed to close RSP1 receiver: %s\n", error.what());
    }
  }

  void open()
  {
    if (mApiOpened) throw std::logic_error("RSP1 receiver is already open");

    checkApiResult("Open", mApi.open());
    ApiOpenGuard openGuard;
    ApiLockGuard lockGuard;

    float apiVersion = 0.0f;
    checkApiResult("ApiVersion", mApi.apiVersion(&apiVersion));
    if (apiVersion != SDRPLAY_API_VERSION)
      throw std::runtime_error("SDRplay API header and runtime versions differ");

    unsigned int deviceCount = static_cast<unsigned int>(mDevices.size());
    checkApiResult("GetDevices", mApi.getDevices(mDevices.data(), &deviceCount,
                                                   static_cast<unsigned int>(mDevices.size())));
    if (deviceCount > mDevices.size())
      throw std::runtime_error("SDRplay returned an invalid device count");

    sdrplay_api_DeviceT *selected = nullptr;
    std::uint32_t match = 0;
    for (unsigned int i = 0; i < deviceCount; ++i)
    {
      if (mDevices[i].hwVer == SDRPLAY_RSP1_ID &&
          match++ == mDeviceIndex)
      {
        selected = &mDevices[i];
        break;
      }
    }
    if (!selected) throw std::runtime_error("Requested RSP1 device was not found");

    checkApiResult("SelectDevice", mApi.selectDevice(selected));
    DeviceSelectionGuard selectionGuard(selected);
    lockGuard.unlock();

    sdrplay_api_DeviceParamsT *deviceParams = nullptr;
    checkApiResult("GetDeviceParams", mApi.getDeviceParams(selected->dev, &deviceParams));
    if (!deviceParams || !deviceParams->devParams || !deviceParams->rxChannelA)
      throw std::runtime_error("SDRplay returned incomplete device parameters");

    mDevice = selected;
    mDeviceParams = deviceParams;
    mChannelParams = deviceParams->rxChannelA;
    mInfo.hardwareVersion = static_cast<std::uint32_t>(selected->hwVer);
    mApiOpened = true;
    selectionGuard.release();
    openGuard.release();
  }

  void validateNotches(std::uint32_t notches)
  {
    if (notches != 0)
      throw std::invalid_argument("RSP1 does not support notch filters");
  }

  void start(const RspReceiverConfig &config)
  {
    requireOpen();
    if (mStarted) throw std::logic_error("RSP1 receiver is already started");
    if (config.frequencyHz < rsp1::kMinFrequencyHz ||
        config.frequencyHz > rsp1::kMaxFrequencyHz)
      throw std::invalid_argument("RSP1 frequency must be from 10 kHz to 2 GHz");
    if (config.hdrEnabled)
      throw std::invalid_argument("RSP1 does not support HDR mode");
    validateNotches(config.notches);
    if (config.antenna != RspAntennaPort::A)
      throw std::invalid_argument("RSP1 only supports Antenna A");
    if (config.biasTEnabled)
      throw std::invalid_argument("RSP1 does not support Bias-T");
    if (config.referenceOutputEnabled)
      throw std::invalid_argument("RSP1 does not support reference clock output");

    const SampleRateSettings rate = sampleRateSettings(config.sampleRateHz);
    mDeviceFailed = false;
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
    setAntennaParameters(config.antenna);

    mCallbacks.StreamACbFn = &Impl::streamCallback;
    mCallbacks.StreamBCbFn = &Impl::streamCallback;
    mCallbacks.EventCbFn = &Impl::eventCallback;
    mStopping = false;
    checkApiResult("Init", mApi.init(mDevice, &mCallbacks, this));
    mStarted = true;

    try
    {
      setGain(mConfig.gain);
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
                     "Failed to clean up after RSP1 start failure (%d)\n",
                     static_cast<int>(result));
      }
      throw;
    }
  }

  void stop()
  {
    if (!mStarted) return;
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
    if (frequencyHz < rsp1::kMinFrequencyHz ||
        frequencyHz > rsp1::kMaxFrequencyHz)
      throw std::invalid_argument("RSP1 frequency must be from 10 kHz to 2 GHz");
    if (mConfig.antenna == RspAntennaPort::HiZ && frequencyHz >= 30000000)
      throw std::invalid_argument("RSP1 AM Hi-Z port is only available below 30 MHz");
    if (frequencyHz == mConfig.frequencyHz) return;

    const bool gainBandChanged =
        rsp1::gainBand(mConfig.frequencyHz) != rsp1::gainBand(frequencyHz);
    RspGainSettings targetGain = mConfig.gain;
    if (gainBandChanged)
    {
      targetGain = gainSettingsForIndex(mConfig.gain.gainIndex, frequencyHz);
      applyGainSettings(targetGain);
    }

    sdrplay_api_ReasonForUpdateT reasons = sdrplay_api_Update_Tuner_Frf;
    if (gainBandChanged)
    {
      reasons = static_cast<sdrplay_api_ReasonForUpdateT>(
          reasons | sdrplay_api_Update_Ctrl_Agc | sdrplay_api_Update_Tuner_Gr);
    }
    mRfChanged = false;
    mChannelParams->tunerParams.rfFreq.rfHz = frequencyHz;
    checkUpdateResult("Update frequency",
                      mApi.update(mDevice, mDevice->tuner, reasons,
                                  sdrplay_api_Update_Ext1_None));
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(500);
    while (!mRfChanged && std::chrono::steady_clock::now() < deadline)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (!mRfChanged) throw std::runtime_error("RSP1 frequency update timed out");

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
    checkUpdateResult("Update sample rate",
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

  void setGain(const RspGainSettings &gain)
  {
    requireStarted();
    applyGainSettings(gain);
    checkUpdateResult("Update gain",
                      mApi.update(mDevice, mDevice->tuner,
                                  static_cast<sdrplay_api_ReasonForUpdateT>(
                                      sdrplay_api_Update_Ctrl_Agc |
                                      sdrplay_api_Update_Tuner_Gr),
                                  sdrplay_api_Update_Ext1_None));
    mConfig.gain = gain;
    mLnaState = gain.lnaState;
  }

  RspGainSettings setGainIndex(std::uint32_t index)
  {
    requireStarted();
    if (index >= 29) throw std::invalid_argument("Invalid RSP1 gain index");
    RspGainSettings gain = gainSettingsForIndex(index);
    setGain(gain);
    return gain;
  }

  RspGainSettings gainSettingsForIndex(std::uint32_t index) const
  {
    return gainSettingsForIndex(index, mConfig.frequencyHz);
  }

  RspGainSettings gainSettingsForIndex(std::uint32_t index,
                                       std::uint32_t frequencyHz) const
  {
    if (index >= 29) throw std::invalid_argument("Invalid RSP1 gain index");
    RspGainSettings gain = mConfig.gain;
    gain.gainIndex = index;
    if (frequencyHz < 60000000)
    {
      gain.ifGainReductionDb = rsp1::amIf[index];
      gain.lnaState = rsp1::amLna[index];
    }
    else if (frequencyHz < 420000000)
    {
      gain.ifGainReductionDb = rsp1::amIf[index];
      gain.lnaState = rsp1::amLna[index];
    }
    else if (frequencyHz < 600000000)
    {
      gain.ifGainReductionDb = rsp1::band45If[index];
      gain.lnaState = rsp1::band45Lna[index];
    }
    else
    {
      gain.ifGainReductionDb = rsp1::lbandIf[index];
      gain.lnaState = rsp1::lbandLna[index];
    }
    return gain;
  }

  void setFrequencyCorrection(std::int32_t ppm)
  {
    requireStarted();
    mDeviceParams->devParams->ppm = static_cast<double>(ppm);
    checkUpdateResult("Update frequency correction",
                      mApi.update(mDevice, mDevice->tuner,
                                  sdrplay_api_Update_Dev_Ppm,
                                  sdrplay_api_Update_Ext1_None));
  }

  void setAntennaParameters(RspAntennaPort antenna)
  {
    if (antenna != RspAntennaPort::A)
      throw std::invalid_argument("RSP1 only supports Antenna A");

    mChannelParams->rsp2TunerParams.amPortSel = sdrplay_api_Rsp2_AMPORT_2;
    mChannelParams->rsp2TunerParams.antennaSel = sdrplay_api_Rsp2_ANTENNA_A;
  }

  void setAntenna(RspAntennaPort antenna)
  {
    requireStarted();
    if (antenna != RspAntennaPort::A)
      throw std::invalid_argument("RSP1 only supports Antenna A");
  }

  void setBiasT(bool enabled)
  {
    requireStarted();
    throw std::invalid_argument("RSP1 does not support Bias-T");
  }

  void setReferenceOutput(bool enabled)
  {
    requireOpen();
    throw std::invalid_argument("RSP1 does not support reference clock output");
  }

  void setHdrMode(bool enabled)
  {
    if (enabled) throw std::invalid_argument("RSP1 does not support HDR mode");
  }

  void setNotches(std::uint32_t notches)
  {
    requireStarted();
    validateNotches(notches);
    mConfig.notches = notches;
  }

  void setSampleCallback(RspSampleCallback callback, void *context)
  {
    if (mStarted)
      throw std::logic_error("Set the RSP1 sample callback before starting the receiver");
    mSampleCallback = callback;
    mSampleContext = context;
  }

  RspDeviceInfo deviceInfo() const { return mInfo; }

  SampleRateSettings sampleRateSettings(std::uint32_t sampleRateHz)
  {
    if (sampleRateHz < rsp1::kMinSampleRateHz ||
        sampleRateHz > rsp1::kMaxSampleRateHz)
      throw std::invalid_argument("Unsupported RSP1 sample rate");
    unsigned int decimation = 1;
    while (sampleRateHz * decimation < 2000000 &&
           decimation < rsp1::kMaxDecimation)
      decimation *= 2;
    return {static_cast<double>(sampleRateHz) * decimation, decimation,
            bandwidthForSampleRate(sampleRateHz)};
  }

private:
  void requireOpen() const
  {
    if (!mApiOpened || !mDevice || !mDeviceParams || !mChannelParams)
      throw std::logic_error("RSP1 receiver is not open");
  }
  void requireStarted() const
  {
    requireOpen();
    if (!mStarted) throw std::logic_error("RSP1 receiver is not started");
    if (mDeviceFailed.load()) throw std::runtime_error("RSP1 device reported a failure");
  }
  void checkUpdateResult(const char *operation, sdrplay_api_ErrT result)
  {
    if (result == sdrplay_api_ServiceNotResponding) mDeviceFailed = true;
    checkApiResult(operation, result);
  }
  static void streamCallback(short *iSamples, short *qSamples,
                             sdrplay_api_StreamCbParamsT *params,
                             unsigned int count, unsigned int, void *context)
  {
    Impl *receiver = static_cast<Impl *>(context);
    if (receiver && params && params->rfChanged) receiver->mRfChanged = true;
    if (receiver && receiver->mSampleCallback)
      receiver->mSampleCallback(iSamples, qSamples, count, receiver->mSampleContext);
  }
  static void eventCallback(sdrplay_api_EventT event,
                            sdrplay_api_TunerSelectT tuner,
                            sdrplay_api_EventParamsT *params, void *context)
  {
    Impl *receiver = static_cast<Impl *>(context);
    if (!receiver) return;
    switch (event)
    {
    case sdrplay_api_PowerOverloadChange:
      if (receiver->mStopping.load()) break;
      if (receiver->mApi.update(receiver->mDevice, tuner,
                                sdrplay_api_Update_Ctrl_OverloadMsgAck,
                                sdrplay_api_Update_Ext1_None) != sdrplay_api_Success)
        receiver->mDeviceFailed = true;
      break;
    case sdrplay_api_DeviceRemoved:
      receiver->mDeviceFailed = true;
      logerr("[RSP] RSP1 device removed");
      break;
    case sdrplay_api_DeviceFailure:
      receiver->mDeviceFailed = true;
      logerr("[RSP] RSP1 device failure");
      break;
    default:
      break;
    }
  }

  std::uint32_t mDeviceIndex;
  ApiHandler mApi;
  std::array<sdrplay_api_DeviceT, rsp1::kMaxDevices> mDevices{};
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
  std::atomic<bool> mDeviceFailed{false};
  std::atomic<bool> mRfChanged{false};
  std::atomic<bool> mStopping{false};
};

RSP1Receiver::RSP1Receiver(std::uint32_t deviceIndex) : mImpl(new Impl(deviceIndex)) {}
RSP1Receiver::~RSP1Receiver() = default;
void RSP1Receiver::open() { mImpl->open(); }
void RSP1Receiver::start(const RspReceiverConfig &config) { mImpl->start(config); }
void RSP1Receiver::stop() { mImpl->stop(); }
void RSP1Receiver::close() { mImpl->close(); }
bool RSP1Receiver::isHealthy() const { return mImpl->isHealthy(); }
void RSP1Receiver::setFrequency(std::uint32_t frequencyHz) { mImpl->setFrequency(frequencyHz); }
void RSP1Receiver::setSampleRate(std::uint32_t sampleRateHz) { mImpl->setSampleRate(sampleRateHz); }
void RSP1Receiver::setGain(const RspGainSettings &gain) { mImpl->setGain(gain); }
RspGainSettings RSP1Receiver::setGainIndex(std::uint32_t index) { return mImpl->setGainIndex(index); }
void RSP1Receiver::setFrequencyCorrection(std::int32_t ppm) { mImpl->setFrequencyCorrection(ppm); }
void RSP1Receiver::setAntenna(RspAntennaPort antenna) { mImpl->setAntenna(antenna); }
void RSP1Receiver::setBiasT(bool enabled) { mImpl->setBiasT(enabled); }
void RSP1Receiver::setReferenceOutput(bool enabled) { mImpl->setReferenceOutput(enabled); }
void RSP1Receiver::setHdrMode(bool enabled) { mImpl->setHdrMode(enabled); }
void RSP1Receiver::setNotches(std::uint32_t notches) { mImpl->setNotches(notches); }
void RSP1Receiver::setSampleCallback(RspSampleCallback callback, void *context)
{
  mImpl->setSampleCallback(callback, context);
}
SampleRateSettings RSP1Receiver::sampleRateSettings(std::uint32_t sampleRateHz)
{
  return mImpl->sampleRateSettings(sampleRateHz);
}
void RSP1Receiver::validateNotches(std::uint32_t notches) { mImpl->validateNotches(notches); }
RspDeviceInfo RSP1Receiver::deviceInfo() const { return mImpl->deviceInfo(); }