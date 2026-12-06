#ifndef CLIENT_SESSION_H
#define CLIENT_SESSION_H

#include "iq_sample_queue.h"
#include "rsp_receiver.h"

#include <atomic>
#include <cstddef>
#include <functional>

class CommandHandler;

class ClientSession
{
public:
  ClientSession(RSPReceiver &receiver, const RspReceiverConfig &config,
                IQSampleQueue &sampleQueue,
                std::atomic<bool> &receiverHealthy, bool extendedMode,
                std::function<bool()> shutdownRequested = {});

  void run(int clientSocket);

private:
  static bool sendAll(int socket, const void *data, std::size_t length,
                      const std::function<bool()> &shutdownRequested);
  bool clientIsConnected(int socket, CommandHandler &commandHandler);

  RSPReceiver &mReceiver;
  const RspReceiverConfig &mConfig;
  IQSampleQueue &mSampleQueue;
  std::atomic<bool> &mReceiverHealthy;
  bool mExtendedMode;
  std::function<bool()> mShutdownRequested;
};

#endif
