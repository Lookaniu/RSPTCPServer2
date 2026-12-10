#ifndef IQ_SAMPLE_QUEUE_H
#define IQ_SAMPLE_QUEUE_H

#include "rsp_receiver.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

struct IQSampleBatch
{
  std::vector<std::uint8_t> payload;
  std::uint32_t sequence = 0;
  std::optional<std::int32_t> systemGainTenthsDb;
};

class IQSampleQueue
{
public:
  explicit IQSampleQueue(RspSampleFormat format);

  void reset();
  void enterFramedMode();
  void close();
  void push(const short *iSamples, const short *qSamples,
            unsigned int sampleCount,
            std::optional<std::int32_t> systemGainTenthsDb = std::nullopt) noexcept;
  bool pop(IQSampleBatch &batch,
           std::chrono::milliseconds timeout);

  static void sampleCallback(const short *iSamples, const short *qSamples,
                             unsigned int sampleCount, void *context) noexcept;

private:
  RspSampleFormat mFormat;
  std::mutex mMutex;
  std::condition_variable mReady;
  std::deque<IQSampleBatch> mPackets;
  std::atomic<bool> mFailed{false};
  bool mClosed = false;
  bool mFramedMode = false;
  std::uint32_t mNextSequence = 0;
};

#endif
