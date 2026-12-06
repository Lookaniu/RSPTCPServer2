#include "iq_sample_queue.h"

#include "rtl_sdr_legacy.h"

#include <cstring>
#include <stdexcept>
#include <utility>

IQSampleQueue::IQSampleQueue(RspSampleFormat format) : mFormat(format) {}

void IQSampleQueue::reset()
{
  std::lock_guard<std::mutex> lock(mMutex);
  mPackets.clear();
  mClosed = false;
  mFailed.store(false);
}

void IQSampleQueue::close()
{
  {
    std::lock_guard<std::mutex> lock(mMutex);
    mClosed = true;
    mPackets.clear();
  }
  mReady.notify_all();
}

void IQSampleQueue::push(const short *iSamples, const short *qSamples,
                         unsigned int sampleCount) noexcept
{
  try
  {
    if (!iSamples || !qSamples)
    {
      mFailed.store(true);
      mReady.notify_one();
      return;
    }

    const std::size_t bytesPerComplexSample =
        mFormat == RspSampleFormat::Unsigned8 ? 2 : 4;
    std::vector<std::uint8_t> packet(static_cast<std::size_t>(sampleCount) *
                                     bytesPerComplexSample);

    if (mFormat == RspSampleFormat::Unsigned8)
    {
      for (unsigned int i = 0; i < sampleCount; ++i)
      {
        packet[2 * i] = static_cast<std::uint8_t>(
            ((static_cast<int>(iSamples[i]) * 4) >> 8) + 128);
        packet[2 * i + 1] = static_cast<std::uint8_t>(
            ((static_cast<int>(qSamples[i]) * 4) >> 8) + 128);
      }
    }
    else
    {
      for (unsigned int i = 0; i < sampleCount; ++i)
      {
        std::memcpy(packet.data() + 4 * i, &iSamples[i], sizeof(short));
        std::memcpy(packet.data() + 4 * i + sizeof(short), &qSamples[i],
                    sizeof(short));
      }
    }

    {
      std::lock_guard<std::mutex> lock(mMutex);
      if (mClosed)
      {
        return;
      }
      if (mPackets.size() == kMaxQueuedSampleBuffers)
      {
        mPackets.pop_front();
      }
      mPackets.push_back(std::move(packet));
    }
    mReady.notify_one();
  }
  catch (...)
  {
    mFailed.store(true);
    mReady.notify_one();
  }
}

bool IQSampleQueue::pop(std::vector<std::uint8_t> &packet,
                        std::chrono::milliseconds timeout)
{
  std::unique_lock<std::mutex> lock(mMutex);
  mReady.wait_for(lock, timeout, [this]
                  {
                    return mFailed.load() || mClosed || !mPackets.empty();
                  });
  if (mFailed.load())
  {
    throw std::runtime_error("Failed to queue incoming IQ samples");
  }
  if (mPackets.empty())
  {
    return false;
  }
  packet = std::move(mPackets.front());
  mPackets.pop_front();
  return true;
}

void IQSampleQueue::sampleCallback(const short *iSamples,
                                   const short *qSamples,
                                   unsigned int sampleCount,
                                   void *context) noexcept
{
  static_cast<IQSampleQueue *>(context)->push(iSamples, qSamples, sampleCount);
}
