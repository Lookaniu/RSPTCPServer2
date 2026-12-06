#ifndef DUMMY_RECEIVER_H
#define DUMMY_RECEIVER_H

#include "rsp_receiver.h"

#include <atomic>
#include <mutex>
#include <thread>

class DummyReceiver final : public RSPReceiver
{
public:
  DummyReceiver();
  ~DummyReceiver() override;

  DummyReceiver(const DummyReceiver &) = delete;
  DummyReceiver &operator=(const DummyReceiver &) = delete;

  void open() override;
  void start(const RspReceiverConfig &config) override;
  void stop() override;
  void close() override;
  bool isHealthy() const override;

  void setFrequency(std::uint32_t frequencyHz) override;
  void setSampleRate(std::uint32_t sampleRateHz) override;
  void setGain(const RspGainSettings &gain) override;
  RspGainSettings setGainIndex(std::uint32_t index) override;
  void setFrequencyCorrection(std::int32_t ppm) override;
  void setAntenna(RspAntennaPort antenna) override;
  void setBiasT(bool enabled) override;
  void setReferenceOutput(bool enabled) override;
  void setHdrMode(bool enabled) override;
  void setNotches(std::uint32_t notches) override;
  void setSampleCallback(RspSampleCallback callback, void *context) override;

  RspDeviceInfo deviceInfo() const override;
  SampleRateSettings sampleRateSettings(std::uint32_t sampleRateHz) override;
  void validateNotches(std::uint32_t notches) override;

private:
  void generateSamples();
  void requireOpen() const;
  void requireStarted() const;

  mutable std::mutex mMutex;
  std::atomic<bool> mStopRequested{false};
  std::atomic<std::uint32_t> mSampleRateHz{0};
  std::thread mWorker;
  RspSampleCallback mSampleCallback = nullptr;
  void *mSampleContext = nullptr;
  RspReceiverConfig mConfig;
  RspDeviceInfo mInfo;
  bool mOpened = false;
  bool mStarted = false;
  bool mHdrEnabled = false;
  std::int32_t mFrequencyCorrectionPpm = 0;
};

#endif
