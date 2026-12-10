#include "client_session.h"

#include "command_handler.h"
#include "logger.h"
#include "rtl_sdr_legacy.h"
#include "rsp_frame_protocol.h"
#include "rsp_tcp_api.h"

#include <arpa/inet.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <optional>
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
    capabilities.capabilities =
        htonl(deviceInfo.capabilities | RSP_CAPABILITY_FRAMED_FEEDBACK);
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

  struct SampleCallbackContext
  {
    IQSampleQueue &queue;
    RSPReceiver &receiver;
  };

  void queueSamples(const short *iSamples, const short *qSamples,
                    unsigned int sampleCount, void *context) noexcept
  {
    auto *callbackContext = static_cast<SampleCallbackContext *>(context);
    callbackContext->queue.push(iSamples, qSamples, sampleCount,
                                callbackContext->receiver.systemGainTenthsDb());
  }

  std::vector<std::uint8_t> acknowledgementPayload(
      std::uint32_t requestId, std::uint8_t opcode,
      const CommandResult &result)
  {
    std::vector<std::uint8_t> payload(16, 0);
    rspframe::writeU32(payload.data(), requestId);
    payload[4] = opcode;
    payload[5] = static_cast<std::uint8_t>(result.status);
    rspframe::writeU32(
        payload.data() + 8, static_cast<std::uint32_t>(result.code));
    rspframe::writeU32(payload.data() + 12, result.detail);
    return payload;
  }

  rspframe::Frame modeReadyFrame()
  {
    rspframe::Frame frame;
    frame.type = rspframe::kModeReady;
    frame.sequence = 0;
    return frame;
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
    SampleCallbackContext sampleContext{mSampleQueue, mReceiver};
    mReceiver.setSampleCallback(queueSamples, &sampleContext);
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
    const bool framedSupported =
        mExtendedMode && deviceInfo.hardwareVersion != 0;
    if (sessionActive && framedSupported)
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

    bool framedMode = false;
    std::vector<std::uint8_t> rawCommandBuffer;
    rspframe::Parser commandParser;
    std::uint32_t lastRequestId = 0;
    std::uint32_t expectedCommandSequence = 0;
    std::uint32_t acknowledgementSequence = 0;
    auto sendFrame = [&](const rspframe::Frame &frame)
    {
      const std::vector<std::uint8_t> bytes = rspframe::encode(frame);
      return sendAll(clientSocket, bytes.data(), bytes.size(),
                     mShutdownRequested);
    };
    auto processInput = [&](const std::uint8_t *input, std::size_t length)
    {
      if (!framedMode)
      {
        rawCommandBuffer.insert(rawCommandBuffer.end(), input,
                                input + length);
        std::size_t offset = 0;
        while (rawCommandBuffer.size() - offset >= 5)
        {
          const std::uint8_t opcode = rawCommandBuffer[offset];
          const std::uint32_t parameter =
              rspframe::readU32(rawCommandBuffer.data() + offset + 1);
          offset += 5;

          if (framedSupported && opcode == 0x28 && parameter == 0)
          {
            continue;
          }
          if (framedSupported && opcode == 0x28 && parameter == 1)
          {
            if (offset != rawCommandBuffer.size())
            {
              throw std::runtime_error(
                  "Raw commands followed the framed-mode request");
            }
            rawCommandBuffer.clear();
            mSampleQueue.enterFramedMode();
            framedMode = true;
            return sendFrame(modeReadyFrame());
          }
          commandHandler.execute(opcode, parameter);
        }
        if (offset != 0)
        {
          rawCommandBuffer.erase(
              rawCommandBuffer.begin(),
              rawCommandBuffer.begin() + static_cast<std::ptrdiff_t>(offset));
        }
        return true;
      }

      commandParser.append(input, length);
      rspframe::Frame frame;
      while (commandParser.next(frame))
      {
        if (frame.type != rspframe::kCommand)
        {
          continue;
        }
        if (frame.payload.size() != 9)
        {
          throw std::runtime_error("Invalid framed command payload length");
        }
        if (frame.sequence != expectedCommandSequence++)
        {
          throw std::runtime_error("Invalid framed command sequence");
        }

        const std::uint32_t requestId = rspframe::readU32(frame.payload.data());
        const std::uint8_t opcode = frame.payload[4];
        const std::uint32_t parameter =
            rspframe::readU32(frame.payload.data() + 5);
        CommandResult result;
        if (requestId == 0 || requestId <= lastRequestId)
        {
          result.status = CommandStatus::Rejected;
          result.code = CommandResultCode::InvalidParameter;
        }
        else
        {
          lastRequestId = requestId;
          result = commandHandler.execute(opcode, parameter);
        }

        rspframe::Frame acknowledgement;
        acknowledgement.type = rspframe::kCommandAck;
        acknowledgement.sequence = acknowledgementSequence++;
        acknowledgement.payload =
            acknowledgementPayload(requestId, opcode, result);
        if (!sendFrame(acknowledgement))
        {
          return false;
        }
      }
      return true;
    };

    while (sessionActive &&
           !(mShutdownRequested && mShutdownRequested()) &&
           receiverIsHealthy())
    {
      pollfd clientPoll{};
      clientPoll.fd = clientSocket;
      clientPoll.events = POLLIN;
      const int pollResult = ::poll(&clientPoll, 1, 0);
      if (pollResult < 0)
      {
        if (errno != EINTR)
        {
          throw std::runtime_error(std::string("Client poll failed: ") +
                                   std::strerror(errno));
        }
      }
      else if (pollResult > 0)
      {
        if (clientPoll.revents & (POLLERR | POLLNVAL))
        {
          throw std::runtime_error("Client socket reported an error");
        }
        if (clientPoll.revents & (POLLIN | POLLHUP))
        {
          std::uint8_t input[8192];
          const ssize_t received =
              ::recv(clientSocket, input, sizeof(input), 0);
          if (received == 0)
          {
            sessionActive = false;
            break;
          }
          if (received < 0)
          {
            if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
            {
              throw std::runtime_error(
                  std::string("Client receive failed: ") +
                  std::strerror(errno));
            }
          }
          else
          {
            sessionActive = processInput(
                input, static_cast<std::size_t>(received));
          }
        }
      }

      IQSampleBatch batch;
      if (sessionActive &&
          mSampleQueue.pop(batch, std::chrono::milliseconds(100)))
      {
        if (framedMode)
        {
          rspframe::Frame frame;
          frame.type = rspframe::kIqData;
          frame.sequence = batch.sequence;
          frame.payload = std::move(batch.payload);
          if (batch.systemGainTenthsDb)
          {
            rspframe::Tlv systemGain;
            systemGain.type = rspframe::kSystemGainTlv;
            systemGain.value.resize(4);
            rspframe::writeU32(
                systemGain.value.data(),
                static_cast<std::uint32_t>(*batch.systemGainTenthsDb));
            frame.extensions.push_back(std::move(systemGain));
          }
          sessionActive = sendFrame(frame);
        }
        else
        {
          sessionActive = sendAll(clientSocket, batch.payload.data(),
                                  batch.payload.size(), mShutdownRequested);
        }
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
