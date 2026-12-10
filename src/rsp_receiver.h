#ifndef RSP_RECEIVER_H
#define RSP_RECEIVER_H

#include "rsp_api_guard.h"

#include <cstdint>
#include <optional>
#include <string>



using RspSampleCallback =
    void (*)(const short *iSamples, const short *qSamples,
             unsigned int sampleCount, void *context);

// Invoked on the SDRplay callback thread; callbacks must not throw.

enum class RspAntennaPort : std::uint8_t
{
  A,
  B,
  HiZ
};

enum class RspSampleFormat : std::uint8_t
{
  Unsigned8,
  Signed16
};

struct RspGainSettings
{
  bool agcEnabled = true;
  int agcSetPointDbfs = -30;
  int ifGainReductionDb = 59;
  int lnaState = 26;
  int gainIndex = 0;
};

struct RspReceiverConfig
{
  std::uint32_t frequencyHz = 100000000;
  std::uint32_t sampleRateHz = 2000000;
  RspAntennaPort antenna = RspAntennaPort::A;
  RspSampleFormat sampleFormat = RspSampleFormat::Unsigned8;
  RspGainSettings gain;
  std::uint32_t notches = 0;
  bool biasTEnabled = false;
  bool referenceOutputEnabled = false;
  bool hdrEnabled = false;
};

struct RspDeviceInfo
{
  std::string model;
  std::uint32_t hardwareVersion = 0;
  std::uint32_t capabilities = 0;
  std::uint8_t tunerCount = 0;
  std::uint8_t antennaInputCount = 1;
  std::string thirdAntennaName;
  std::int32_t thirdAntennaFreqLimitHz = 0;
  std::uint8_t ifgrMin = 20;
  std::uint8_t ifgrMax = 59;
};

struct SampleRateSettings
{
  double deviceRateHz;
  unsigned int decimation;
  sdrplay_api_Bw_MHzT bandwidth;
};



class RSPReceiver : public RSPAPIGuard
{
public:
  virtual ~RSPReceiver() = default;

  virtual void open() = 0;
  virtual void start(const RspReceiverConfig &config) = 0;
  virtual void stop() = 0;
  virtual void close() = 0;
  virtual bool isHealthy() const = 0;

  virtual void setFrequency(std::uint32_t frequencyHz) = 0;
  virtual void setSampleRate(std::uint32_t sampleRateHz) = 0;
  virtual void setGain(const RspGainSettings &gain) = 0;
  virtual RspGainSettings setGainIndex(std::uint32_t index) = 0;
  virtual void setFrequencyCorrection(std::int32_t ppm) = 0;
  virtual void setAntenna(RspAntennaPort antenna) = 0;
  virtual void setBiasT(bool enabled) = 0;
  virtual void setReferenceOutput(bool enabled) = 0;
  virtual void setHdrMode(bool enabled) = 0;
  virtual void setNotches(std::uint32_t notches) = 0;
  virtual void setSampleCallback(RspSampleCallback callback,
                                 void *context) = 0;

  virtual RspDeviceInfo deviceInfo() const = 0;
  virtual std::optional<std::int32_t> systemGainTenthsDb() const noexcept
  {
    return std::nullopt;
  }

  virtual SampleRateSettings sampleRateSettings(std::uint32_t sampleRateHz) = 0;
  virtual void validateNotches(std::uint32_t notches) = 0;

  static sdrplay_api_Bw_MHzT bandwidthForSampleRate(std::uint32_t sampleRateHz)
{
  if (sampleRateHz >= 8000000)
    return sdrplay_api_BW_8_000;
  if (sampleRateHz >= 7000000)
    return sdrplay_api_BW_7_000;
  if (sampleRateHz >= 6000000)
    return sdrplay_api_BW_6_000;
  if (sampleRateHz >= 5000000)
    return sdrplay_api_BW_5_000;
  if (sampleRateHz >= 1536000)
    return sdrplay_api_BW_1_536;
  if (sampleRateHz >= 600000)
    return sdrplay_api_BW_0_600;
  if (sampleRateHz >= 300000)
    return sdrplay_api_BW_0_300;
  return sdrplay_api_BW_0_200;
}
};

#endif
