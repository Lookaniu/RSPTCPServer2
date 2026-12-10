#include "client_session.h"

#include "command_handler.h"
#include "logger.h"
#include "rtl_sdr_legacy.h"
#include "rsp_tcp_api.h"

#include <arpa/inet.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <vector>

namespace
{
  static_assert(sizeof(rsp_extended_capabilities_t) == 45,
                "Unexpected RSP capabilities structure size");

  rsp_extended_capabilities_t extendedCapabilities(
      const RspDeviceInfo &deviceInfo, RspSampleFormat sampleFormat)
  {
    rsp_extended_capabilities_t capabilities{};
    std::memcpy(capabilities.magic, RSP_CAPABILITIES_MAGIC,
                sizeof(capabilities.magic));
    capabilities.version = htonl(RSP_CAPABILITIES_VERSION);
    capabilities.capabilities = htonl(deviceInfo.capabilities);
    capabilities.hardware_version = htonl(deviceInfo.hardwareVersion);
    capabilities.sample_format = htonl(
        sampleFormat == RspSampleFormat::Unsigned8
            ? RSP_TCP_SAMPLE_FORMAT_UINT8
            : RSP_TCP_SAMPLE_FORMAT_INT16);
    capabilities.antenna_input_count = deviceInfo.antennaInputCount;
    const std::size_t antennaNameLength =
        std::min(deviceInfo.thirdAntennaName.size(),
                 sizeof(capabilities.third_antenna_name) - 1);
    std::memcpy(capabilities.third_antenna_name,
                deviceInfo.thirdAntennaName.data(), antennaNameLength);
    capabilities.third_antenna_freq_limit =
        deviceInfo.thirdAntennaFreqLimitHz;
    capabilities.tuner_count = deviceInfo.tunerCount;
    capabilities.ifgr_min = deviceInfo.ifgrMin;
    capabilities.ifgr_max = deviceInfo.ifgrMax;
    return capabilities;
  }
}

ClientSession::ClientSession(RSPReceiver &receiver,
                             const RspReceiverConfig &config,
                             IQSampleQueue &sampleQueue,
                             std::atomic<bool> &receiverHealthy,
                             bool extendedMode,
                             std::function<bool()> shutdownRequested)
    : mReceiver(receiver), mConfig(config), mSampleQueue(sampleQueue),
      mReceiverHealthy(receiverHealthy), mExtendedMode(extendedMode),
      mShutdownRequested(std::move(shutdownRequested))
{
}

bool ClientSession::sendAll(
    int socket, const void *data, std::size_t length,
    const std::function<bool()> &shutdownRequested)
{
  const auto *bytes = static_cast<const std::uint8_t *>(data);
  std::size_t sent = 0;
  while (sent < length)
  {
    if (shutdownRequested && shutdownRequested())
    {
      return false;
    }
#ifdef MSG_NOSIGNAL
    constexpr int sendFlags = MSG_NOSIGNAL;
#else
    constexpr int sendFlags = 0;
#endif
    const ssize_t result =
        ::send(socket, bytes + sent, length - sent, sendFlags);
    if (result < 0)
    {
      if (errno == EINTR)
      {
        if (shutdownRequested && shutdownRequested())
        {
          return false;
        }
        continue;
      }
      throw std::runtime_error(std::string("Client send failed: ") +
                               std::strerror(errno));
    }
    if (result == 0)
    {
      throw std::runtime_error("Client disconnected while sending data");
    }
    sent += static_cast<std::size_t>(result);
  }
  return true;
}

bool ClientSession::clientIsConnected(int socket,
                                      CommandHandler &commandHandler)
{
  pollfd clientPoll{};
  clientPoll.fd = socket;
  clientPoll.events = POLLIN;

  const int pollResult = ::poll(&clientPoll, 1, 0);
  if (pollResult < 0)
  {
    if (errno == EINTR)
    {
      return true;
    }
    throw std::runtime_error(std::string("Client poll failed: ") +
                             std::strerror(errno));
  }
  if (pollResult == 0)
  {
    return true;
  }
  if (clientPoll.revents & (POLLERR | POLLNVAL))
  {
    throw std::runtime_error("Client socket reported an error");
  }
  if (clientPoll.revents & (POLLIN | POLLHUP))
  {
    std::uint8_t input[256];
    const ssize_t received = ::recv(socket, input, sizeof(input), 0);
    if (received == 0)
    {
      return false;
    }
    if (received < 0)
    {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
      {
        return true;
      }
      throw std::runtime_error(std::string("Client receive failed: ") +
                               std::strerror(errno));
    }
    commandHandler.process(input, static_cast<std::size_t>(received));
  }
  return true;
}

void ClientSession::run(int clientSocket)
{
  if (mShutdownRequested && mShutdownRequested())
  {
    return;
  }
  if (!mReceiverHealthy.load())
  {
    throw std::runtime_error(
        "Receiver is unavailable after a previous client session");
  }

  RtlTcpDongleInfo dongleInfo{{'R', 'T', 'L', '0'},
                              htonl(kRtlTcpR820tTuner),
                              htonl(kRtlTcpGainCount)};
#if defined(SO_NOSIGPIPE)
  const int suppressSigPipe = 1;
  if (::setsockopt(clientSocket, SOL_SOCKET, SO_NOSIGPIPE,
                   &suppressSigPipe, sizeof(suppressSigPipe)) < 0)
  {
    throw std::runtime_error(std::string("Cannot configure client socket: ") +
                             std::strerror(errno));
  }
#endif

  mSampleQueue.reset();
  try
  {
    CommandHandler commandHandler(mReceiver, mConfig, mExtendedMode);
    mReceiver.setSampleCallback(IQSampleQueue::sampleCallback, &mSampleQueue);
    mReceiver.start(mConfig);
    const auto receiverIsHealthy = [this]
    {
      const bool healthy = mReceiver.isHealthy();
      if (!healthy)
      {
        mReceiverHealthy.store(false);
      }
      return healthy;
    };
    if (!receiverIsHealthy())
    {
      throw std::runtime_error("Receiver reported a failure while starting");
    }

    bool sessionActive =
        sendAll(clientSocket, &dongleInfo, sizeof(dongleInfo),
                mShutdownRequested);
    const RspDeviceInfo deviceInfo = mReceiver.deviceInfo();
    if (sessionActive && mExtendedMode && deviceInfo.hardwareVersion != 0)
    {
      const rsp_extended_capabilities_t capabilities =
          extendedCapabilities(deviceInfo, mConfig.sampleFormat);
      sessionActive =
          sendAll(clientSocket, &capabilities, sizeof(capabilities),
                  mShutdownRequested);
      if (sessionActive)
      {
        loginfo("[SYS] Sending RSP extended capabilities structure");
      }
    }
    if (sessionActive)
    {
      loginfo("[SYS] Streaming IQ data to client");
    }

    std::vector<std::uint8_t> packet;
    while (sessionActive &&
           !(mShutdownRequested && mShutdownRequested()) &&
           receiverIsHealthy() &&
           clientIsConnected(clientSocket, commandHandler))
    {
      if (mSampleQueue.pop(packet, std::chrono::milliseconds(100)))
      {
        sessionActive =
            sendAll(clientSocket, packet.data(), packet.size(),
                    mShutdownRequested);
      }
    }
    bool receiverFailed = !receiverIsHealthy();
    if (receiverFailed)
    {
      logerr("[RSP] Receiver reported a failure; ending client session");
    }
    mReceiver.stop();
    if (!receiverFailed)
    {
      receiverFailed = !receiverIsHealthy();
      if (receiverFailed)
      {
        logerr("[RSP] Receiver reported a failure while stopping");
      }
    }
    mReceiver.setSampleCallback(nullptr, nullptr);
    mSampleQueue.close();
    if (receiverFailed)
    {
      loginfo("[SYS] Client session stopped after receiver failure");
    }
    else if (mShutdownRequested && mShutdownRequested())
    {
      loginfo("[SYS] Client session stopped for application shutdown");
    }
    else
    {
      loginfo("[SYS] Client disconnected; receiver waiting again.");
    }
  }
  catch (...)
  {
    mSampleQueue.close();
    if (!mReceiver.isHealthy())
    {
      mReceiverHealthy.store(false);
    }
    try
    {
      mReceiver.stop();
      mReceiver.setSampleCallback(nullptr, nullptr);
    }
    catch (const std::exception &error)
    {
      logerr("[RSP] Failed to stop receiver after client error: %s",
             error.what());
      mReceiverHealthy.store(false);
    }
    throw;
  }
}
