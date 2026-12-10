#ifndef RSPDXR2_RECEIVER_H
#define RSPDXR2_RECEIVER_H

#include "rsp_receiver.h"

#include <cstdint>
#include <memory>

class RSPDXR2Receiver final : public RSPReceiver
{
public:
  explicit RSPDXR2Receiver(std::uint32_t deviceIndex = 0);
  ~RSPDXR2Receiver() override;

  RSPDXR2Receiver(const RSPDXR2Receiver &) = delete;
  RSPDXR2Receiver &operator=(const RSPDXR2Receiver &) = delete;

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

  SampleRateSettings sampleRateSettings(std::uint32_t sampleRateHz) override;
  void validateNotches(std::uint32_t notches) override;

  RspDeviceInfo deviceInfo() const override;
  std::optional<std::int32_t> systemGainTenthsDb() const noexcept override;

private:
  class Impl;
  std::unique_ptr<Impl> mImpl;
};

#endif
