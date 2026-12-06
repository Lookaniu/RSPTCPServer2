#ifndef IQ_SAMPLE_QUEUE_H
#define IQ_SAMPLE_QUEUE_H

#include "rsp_receiver.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

class IQSampleQueue
{
public:
  explicit IQSampleQueue(RspSampleFormat format);

  void reset();
  void close();
  void push(const short *iSamples, const short *qSamples,
            unsigned int sampleCount) noexcept;
  bool pop(std::vector<std::uint8_t> &packet,
           std::chrono::milliseconds timeout);

  static void sampleCallback(const short *iSamples, const short *qSamples,
                             unsigned int sampleCount, void *context) noexcept;

private:
  RspSampleFormat mFormat;
  std::mutex mMutex;
  std::condition_variable mReady;
  std::deque<std::vector<std::uint8_t>> mPackets;
  std::atomic<bool> mFailed{false};
  bool mClosed = false;
};

#endif
