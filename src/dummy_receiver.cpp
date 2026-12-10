#include "dummy_receiver.h"

#include "rsp_tcp_api.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace
{
  constexpr std::uint32_t kMinFrequencyHz = 1000;
  constexpr std::uint32_t kMaxFrequencyHz = 2000000000;
  constexpr std::uint32_t kMinSampleRateHz = 2000000 / 64;
  constexpr std::uint32_t kMaxSampleRateHz = 10000000;
  constexpr std::uint32_t kMaxDecimation = 64;
  constexpr std::uint32_t kSupportedNotches =
      RSP_TCP_NOTCH_DAB | RSP_TCP_NOTCH_BROADCAST;
  constexpr unsigned int kSamplesPerBuffer = 1024;
  constexpr double kToneFrequencyHz = 1000.0;
  constexpr double kToneAmplitude = 7000.0;
}

DummyReceiver::DummyReceiver()
{
  mInfo.model = "Dummy RSPdx-R2";
  mInfo.hardwareVersion = SDRPLAY_RSPdxR2_ID;
  mInfo.capabilities =
      RSP_CAPABILITY_AGC | RSP_CAPABILITY_BIAS_T |
      RSP_CAPABILITY_DAB_NOTCH | RSP_CAPABILITY_BROADCAST_NOTCH |
      RSP_CAPABILITY_REF_IN;
  mInfo.tunerCount = 1;
  mInfo.antennaInputCount = 3;
  mInfo.thirdAntennaName = "Antenna C";
  mInfo.thirdAntennaFreqLimitHz = 200000000;
}

DummyReceiver::~DummyReceiver()
{
  try
  {
    close();
  }
  catch (const std::exception &error)
  {
    std::fprintf(stderr, "Failed to close dummy receiver: %s\n", error.what());
  }
}

void DummyReceiver::open()
{
  std::lock_guard<std::mutex> lock(mMutex);
  if (mOpened)
  {
    throw std::logic_error("Dummy receiver is already open");
  }
  mOpened = true;
}

void DummyReceiver::start(const RspReceiverConfig &config)
{
  const SampleRateSettings rate = sampleRateSettings(config.sampleRateHz);
  validateNotches(config.notches);
  if (config.frequencyHz < kMinFrequencyHz ||
      config.frequencyHz > kMaxFrequencyHz)
  {
    throw std::invalid_argument(
        "Dummy receiver frequency must be from 1 kHz to 2 GHz");
  }
  if (config.hdrEnabled &&
      (config.frequencyHz < 1000 || config.frequencyHz >= 2000000))
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 HDR mode requires an RF frequency from 1 kHz to below 2 MHz");
  }
  if (config.referenceOutputEnabled)
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 does not support reference-clock output");
  }
  if (config.antenna != RspAntennaPort::A &&
      config.antenna != RspAntennaPort::B &&
      config.antenna != RspAntennaPort::HiZ)
  {
    throw std::invalid_argument("Invalid dummy receiver antenna");
  }
  if (config.antenna == RspAntennaPort::HiZ &&
      config.frequencyHz >= 200000000)
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 antenna C is only available below 200 MHz");
  }

  std::lock_guard<std::mutex> lock(mMutex);
  requireOpen();
  if (mStarted)
  {
    throw std::logic_error("Dummy receiver is already started");
  }

  mConfig = config;
  mHdrEnabled = config.hdrEnabled;
  mSampleRateHz.store(config.sampleRateHz);
  mStopRequested.store(false);
  mWorker = std::thread(&DummyReceiver::generateSamples, this);
  mStarted = true;
}

void DummyReceiver::stop()
{
  {
    std::lock_guard<std::mutex> lock(mMutex);
    if (!mStarted)
    {
      return;
    }
    mStopRequested.store(true);
  }

  if (mWorker.joinable())
  {
    mWorker.join();
  }

  std::lock_guard<std::mutex> lock(mMutex);
  mStarted = false;
}

void DummyReceiver::close()
{
  stop();

  std::lock_guard<std::mutex> lock(mMutex);
  mOpened = false;
}

bool DummyReceiver::isHealthy() const { return true; }

void DummyReceiver::setFrequency(std::uint32_t frequencyHz)
{
  if (frequencyHz < kMinFrequencyHz ||
      frequencyHz > kMaxFrequencyHz)
  {
    throw std::invalid_argument(
        "Dummy receiver frequency must be from 1 kHz to 2 GHz");
  }
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  if (mHdrEnabled && (frequencyHz < 1000 || frequencyHz >= 2000000))
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 HDR mode requires an RF frequency from 1 kHz to below 2 MHz");
  }
  if (mConfig.antenna == RspAntennaPort::HiZ &&
      frequencyHz >= 200000000)
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 antenna C is only available below 200 MHz");
  }
  mConfig.frequencyHz = frequencyHz;
}

void DummyReceiver::setSampleRate(std::uint32_t sampleRateHz)
{
  sampleRateSettings(sampleRateHz);
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  mConfig.sampleRateHz = sampleRateHz;
  mSampleRateHz.store(sampleRateHz);
}

void DummyReceiver::setGain(const RspGainSettings &gain)
{
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  mConfig.gain = gain;
}

RspGainSettings DummyReceiver::setGainIndex(std::uint32_t index)
{
  if (index >= 29)
  {
    throw std::invalid_argument("Invalid dummy receiver gain index");
  }
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  mConfig.gain.gainIndex = static_cast<int>(index);
  return mConfig.gain;
}

void DummyReceiver::setFrequencyCorrection(std::int32_t ppm)
{
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  mFrequencyCorrectionPpm = ppm;
}

void DummyReceiver::setAntenna(RspAntennaPort antenna)
{
  if (antenna != RspAntennaPort::A && antenna != RspAntennaPort::B &&
      antenna != RspAntennaPort::HiZ)
  {
    throw std::invalid_argument("Invalid dummy receiver antenna");
  }
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  if (antenna == RspAntennaPort::HiZ &&
      mConfig.frequencyHz >= 200000000)
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 antenna C is only available below 200 MHz");
  }
  mConfig.antenna = antenna;
}

void DummyReceiver::setBiasT(bool enabled)
{
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  mConfig.biasTEnabled = enabled;
}

void DummyReceiver::setReferenceOutput(bool enabled)
{
  std::lock_guard<std::mutex> lock(mMutex);
  requireOpen();
  if (enabled)
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 does not support reference-clock output");
  }
  mConfig.referenceOutputEnabled = false;
}

void DummyReceiver::setHdrMode(bool enabled)
{
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  if (enabled &&
      (mConfig.frequencyHz < 1000 || mConfig.frequencyHz >= 2000000))
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 HDR mode requires an RF frequency from 1 kHz to below 2 MHz");
  }
  mHdrEnabled = enabled;
  mConfig.hdrEnabled = enabled;
}

void DummyReceiver::setNotches(std::uint32_t notches)
{
  validateNotches(notches);
  std::lock_guard<std::mutex> lock(mMutex);
  requireStarted();
  mConfig.notches = notches;
}

void DummyReceiver::setSampleCallback(RspSampleCallback callback,
                                      void *context)
{
  std::lock_guard<std::mutex> lock(mMutex);
  if (mStarted)
  {
    throw std::logic_error(
        "Set the dummy receiver sample callback before starting");
  }
  mSampleCallback = callback;
  mSampleContext = context;
}

RspDeviceInfo DummyReceiver::deviceInfo() const
{
  return mInfo;
}

SampleRateSettings DummyReceiver::sampleRateSettings(
    std::uint32_t sampleRateHz)
{
  if (sampleRateHz < kMinSampleRateHz || sampleRateHz > kMaxSampleRateHz)
  {
    throw std::invalid_argument("Unsupported dummy receiver sample rate");
  }

  unsigned int decimation = 1;
  while (sampleRateHz * decimation < 2000000 &&
         decimation < kMaxDecimation)
  {
    decimation *= 2;
  }

  return {static_cast<double>(sampleRateHz) * decimation, decimation,
          bandwidthForSampleRate(sampleRateHz)};
}

void DummyReceiver::validateNotches(std::uint32_t notches)
{
  if (notches & ~kSupportedNotches)
  {
    throw std::invalid_argument(
        "Dummy RSPdx-R2 supports only DAB and broadcast notches");
  }
}

void DummyReceiver::generateSamples()
{
  std::array<short, kSamplesPerBuffer> iSamples{};
  std::array<short, kSamplesPerBuffer> qSamples{};
  double phase = 0.0;
  auto nextBufferTime = std::chrono::steady_clock::now();

  while (!mStopRequested.load())
  {
    const std::uint32_t sampleRateHz = mSampleRateHz.load();
    const double phaseStep =
        2.0 * std::acos(-1.0) * kToneFrequencyHz / sampleRateHz;
    for (unsigned int i = 0; i < kSamplesPerBuffer; ++i)
    {
      iSamples[i] = static_cast<short>(kToneAmplitude * std::cos(phase));
      qSamples[i] = static_cast<short>(kToneAmplitude * std::sin(phase));
      phase += phaseStep;
      if (phase >= 2.0 * std::acos(-1.0))
      {
        phase -= 2.0 * std::acos(-1.0);
      }
    }

    if (mSampleCallback)
    {
      mSampleCallback(iSamples.data(), qSamples.data(), kSamplesPerBuffer,
                      mSampleContext);
    }

    const auto bufferDuration = std::chrono::duration<double>(
        static_cast<double>(kSamplesPerBuffer) / sampleRateHz);
    nextBufferTime +=
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            bufferDuration);
    std::this_thread::sleep_until(nextBufferTime);
  }
}

void DummyReceiver::requireOpen() const
{
  if (!mOpened)
  {
    throw std::logic_error("Dummy receiver is not open");
  }
}

void DummyReceiver::requireStarted() const
{
  requireOpen();
  if (!mStarted)
  {
    throw std::logic_error("Dummy receiver is not started");
  }
}
