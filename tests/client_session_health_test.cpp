#include "client_session.h"
#include "command_handler.h"
#include "logger.h"
#include "rsp_frame_protocol.h"
#include "rsp_tcp_api.h"

#include <arpa/inet.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <thread>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace
{
  class FailingReceiver final : public RSPReceiver
  {
  public:
    void open() override {}

    void start(const RspReceiverConfig &) override
    {
      std::array<short, 64> samples{};
      mSampleCallback(samples.data(), samples.data(),
                      static_cast<unsigned int>(samples.size()),
                      mSampleContext);
      mFailureThread = std::thread([this]
                                   {
                                     std::this_thread::sleep_for(
                                         std::chrono::milliseconds(100));
                                     mHealthy.store(false);
                                   });
    }

    void stop() override
    {
      if (mFailureThread.joinable())
      {
        mFailureThread.join();
      }
      mStopped.store(true);
    }

    void close() override { stop(); }
    bool isHealthy() const override { return mHealthy.load(); }

    void setFrequency(std::uint32_t) override {}
    void setSampleRate(std::uint32_t) override {}
    void setGain(const RspGainSettings &) override {}
    RspGainSettings setGainIndex(std::uint32_t) override { return {}; }
    void setFrequencyCorrection(std::int32_t) override {}
    void setAntenna(RspAntennaPort) override {}
    void setBiasT(bool) override {}
    void setReferenceOutput(bool) override {}
    void setHdrMode(bool) override {}
    void setNotches(std::uint32_t) override {}

    void setSampleCallback(RspSampleCallback callback,
                           void *context) override
    {
      mSampleCallback = callback;
      mSampleContext = context;
    }

    RspDeviceInfo deviceInfo() const override
    {
      return {"RSP1", 1, RSP_CAPABILITY_AGC, 1};
    }
    SampleRateSettings sampleRateSettings(std::uint32_t sampleRateHz) override
    {
      return {static_cast<double>(sampleRateHz), 1,
              bandwidthForSampleRate(sampleRateHz)};
    }

    void validateNotches(std::uint32_t) override {}

    bool stopped() const { return mStopped.load(); }

  private:
    std::atomic<bool> mHealthy{true};
    std::atomic<bool> mStopped{false};
    std::thread mFailureThread;
    RspSampleCallback mSampleCallback = nullptr;
    void *mSampleContext = nullptr;
  };

  class SessionTestReceiver final : public RSPReceiver
  {
  public:
    void open() override {}
    void start(const RspReceiverConfig &) override
    {
      std::array<short, 4> samples{100, 200, 300, 400};
      mSampleCallback(samples.data(), samples.data(), samples.size(),
                      mSampleContext);
    }
    void stop() override {}
    void close() override {}
    bool isHealthy() const override { return true; }
    void setFrequency(std::uint32_t value) override
    {
      if (value == 202000000)
      {
        throw std::runtime_error("Simulated receiver API failure");
      }
      mFrequency.store(value);
    }
    void setSampleRate(std::uint32_t) override {}
    void setGain(const RspGainSettings &) override {}
    RspGainSettings setGainIndex(std::uint32_t) override { return {}; }
    void setFrequencyCorrection(std::int32_t) override {}
    void setAntenna(RspAntennaPort) override {}
    void setBiasT(bool) override {}
    void setReferenceOutput(bool) override {}
    void setHdrMode(bool enabled) override
    {
      mHdrEnabled = enabled;
      ++mHdrUpdates;
    }
    void setNotches(std::uint32_t) override {}
    void setSampleCallback(RspSampleCallback callback, void *context) override
    {
      mSampleCallback = callback;
      mSampleContext = context;
    }
    RspDeviceInfo deviceInfo() const override
    {
      return mInfo;
    }
    std::optional<std::int32_t> systemGainTenthsDb() const noexcept override
    {
      return 723;
    }

    SampleRateSettings sampleRateSettings(std::uint32_t sampleRateHz) override
    {
      return {static_cast<double>(sampleRateHz), 1,
              bandwidthForSampleRate(sampleRateHz)};
    }
    void validateNotches(std::uint32_t) override {}

    void emitSamples()
    {
      std::array<short, 4> samples{500, 600, 700, 800};
      mSampleCallback(samples.data(), samples.data(), samples.size(),
                      mSampleContext);
    }
    std::uint32_t frequency() const { return mFrequency.load(); }
    bool hdrEnabled() const { return mHdrEnabled; }
    unsigned int hdrUpdates() const { return mHdrUpdates; }
    void setDeviceInfo(const RspDeviceInfo &info) { mInfo = info; }

  private:
    std::atomic<std::uint32_t> mFrequency{0};
    RspDeviceInfo mInfo{"RSP1", 1, RSP_CAPABILITY_AGC, 1};
    bool mHdrEnabled = false;
    unsigned int mHdrUpdates = 0;
    RspSampleCallback mSampleCallback = nullptr;
    void *mSampleContext = nullptr;
  };

  void receiveExact(int socket, std::uint8_t *buffer, std::size_t length)
  {
    std::size_t receivedTotal = 0;
    while (receivedTotal < length)
    {
      const ssize_t received =
          ::recv(socket, buffer + receivedTotal, length - receivedTotal, 0);
      if (received == 0)
      {
        throw std::runtime_error("Socket closed before all bytes arrived");
      }

      if (received < 0)
      {
        throw std::runtime_error("Failed to receive socket data");
      }
      receivedTotal += static_cast<std::size_t>(received);
    }
  }

  void sendExact(int socket, const std::uint8_t *buffer, std::size_t length)
  {
    std::size_t sentTotal = 0;
    while (sentTotal < length)
    {
      const ssize_t sent =
          ::send(socket, buffer + sentTotal, length - sentTotal, 0);
      if (sent <= 0)
      {
        throw std::runtime_error("Failed to send socket data");
      }
      sentTotal += static_cast<std::size_t>(sent);
    }
  }

  rspframe::Frame receiveFrame(int socket)
  {
    std::array<std::uint8_t, rspframe::kFixedHeaderSize> header{};
    receiveExact(socket, header.data(), header.size());
    const std::size_t headerLength =
        (static_cast<std::size_t>(header[12]) << 8) | header[13];
    const std::size_t payloadLength = rspframe::readU32(header.data() + 16);
    std::vector<std::uint8_t> bytes(header.begin(), header.end());
    bytes.resize(headerLength + payloadLength);
    receiveExact(socket, bytes.data() + header.size(),
                 bytes.size() - header.size());
    rspframe::Frame frame;
    std::size_t frameLength = 0;
    if (rspframe::tryDecode(bytes.data(), bytes.size(), frame, frameLength) !=
            rspframe::ProbeStatus::Complete ||
        frameLength != bytes.size())
    {
      throw std::runtime_error("Received malformed framed record");
    }
    return frame;
  }

  void verifyFramedFeedbackSession(RspSampleFormat sampleFormat)
  {
    if (Logger::instance().initialize(
            "/tmp/rsptcp-framed-feedback-test.log", false) != 0)
    {
      throw std::runtime_error("Failed to initialize test logger");
    }

    int sockets[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) < 0)
    {
      Logger::instance().shutdown();
      throw std::runtime_error("Failed to create framed test socket pair");
    }
    timeval receiveTimeout{3, 0};
    ::setsockopt(sockets[1], SOL_SOCKET, SO_RCVTIMEO, &receiveTimeout,
                 sizeof(receiveTimeout));

    SessionTestReceiver receiver;
    RspReceiverConfig config;
    config.sampleFormat = sampleFormat;
    IQSampleQueue sampleQueue(config.sampleFormat);
    std::atomic<bool> receiverHealthy{true};
    ClientSession session(receiver, config, sampleQueue, receiverHealthy, true);
    std::exception_ptr sessionError;
    std::thread sessionThread([&]
                              {
                                try
                                {
                                  session.run(sockets[0]);
                                }
                                catch (...)
                                {
                                  sessionError = std::current_exception();
                                }
                                ::close(sockets[0]);
                              });

    std::exception_ptr testError;
    try
    {
      std::array<std::uint8_t, 12> dongle{};
      std::array<std::uint8_t, 45> capabilities{};
      receiveExact(sockets[1], dongle.data(), dongle.size());
      receiveExact(sockets[1], capabilities.data(), capabilities.size());
      if ((rspframe::readU32(capabilities.data() + 8) &
           RSP_CAPABILITY_FRAMED_FEEDBACK) == 0)
      {
        throw std::runtime_error(
            "Server did not advertise framed feedback capability");
      }

      std::array<std::uint8_t, 16> rawIq{};
      const std::size_t rawIqBytes =
          sampleFormat == RspSampleFormat::Unsigned8 ? 8 : 16;
      receiveExact(sockets[1], rawIq.data(), rawIqBytes);
      std::vector<std::uint8_t> expectedFramedIq;
      if (sampleFormat == RspSampleFormat::Unsigned8)
      {
        expectedFramedIq = {135, 135, 137, 137, 138, 138, 140, 140};
      }
      else
      {
        const std::array<short, 8> samples{
            500, 500, 600, 600, 700, 700, 800, 800};
        expectedFramedIq.resize(sizeof(samples));
        std::memcpy(expectedFramedIq.data(), samples.data(), sizeof(samples));
      }

      std::array<std::uint8_t, 5> modeRequest{};
      modeRequest[0] = 0x28;
      rspframe::writeU32(modeRequest.data() + 1, 1);
      sendExact(sockets[1], modeRequest.data(), modeRequest.size());
      const rspframe::Frame ready = receiveFrame(sockets[1]);
      if (ready.type != rspframe::kModeReady || ready.sequence != 0 ||
          !ready.payload.empty())
      {
        throw std::runtime_error("Server sent an invalid MODE_READY frame");
      }

      rspframe::Frame command;
      command.type = rspframe::kCommand;
      command.sequence = 0;
      command.payload.resize(9);
      rspframe::writeU32(command.payload.data(), 1);
      command.payload[4] = 0x01;
      rspframe::writeU32(command.payload.data() + 5, 101000000);
      const auto encodedCommand = rspframe::encode(command);
      sendExact(sockets[1], encodedCommand.data(), encodedCommand.size());
      receiver.emitSamples();

      bool gotAcknowledgement = false;
      bool gotIqFrame = false;
      for (int i = 0; i < 3 && (!gotAcknowledgement || !gotIqFrame); ++i)
      {
        const rspframe::Frame frame = receiveFrame(sockets[1]);
        if (frame.type == rspframe::kCommandAck)
        {
          gotAcknowledgement =
              frame.sequence == 0 && frame.payload.size() == 16 &&
              rspframe::readU32(frame.payload.data()) == 1 &&
              frame.payload[4] == 0x01 && frame.payload[5] == 0 &&
              rspframe::readU32(frame.payload.data() + 8) == 0;
        }
        else if (frame.type == rspframe::kIqData)
        {
          gotIqFrame = frame.sequence == 0 &&
                       frame.payload.size() == rawIqBytes &&
                       frame.payload == expectedFramedIq &&
                       frame.extensions.size() == 1 &&
                       frame.extensions[0].type == rspframe::kSystemGainTlv &&
                       frame.extensions[0].value.size() == 4 &&
                       rspframe::readU32(
                           frame.extensions[0].value.data()) == 723;
        }
      }
      if (!gotAcknowledgement || !gotIqFrame ||
          receiver.frequency() != 101000000)
      {
        throw std::runtime_error(
            "Framed command acknowledgement or IQ data was incorrect");
      }

      command.sequence = 1;
      rspframe::writeU32(command.payload.data(), 1);
      rspframe::writeU32(command.payload.data() + 5, 102000000);
      const auto duplicateCommand = rspframe::encode(command);
      sendExact(sockets[1], duplicateCommand.data(), duplicateCommand.size());
      const rspframe::Frame duplicateAck = receiveFrame(sockets[1]);
      if (duplicateAck.type != rspframe::kCommandAck ||
          duplicateAck.sequence != 1 || duplicateAck.payload[5] != 1 ||
          rspframe::readU32(duplicateAck.payload.data() + 8) != 3 ||
          receiver.frequency() != 101000000)
      {
        throw std::runtime_error(
            "Server did not reject a reused request ID without applying it");
      }

      command.sequence = 2;
      rspframe::writeU32(command.payload.data(), 0);
      rspframe::writeU32(command.payload.data() + 5, 103000000);
      const auto zeroIdCommand = rspframe::encode(command);
      sendExact(sockets[1], zeroIdCommand.data(), zeroIdCommand.size());
      const rspframe::Frame zeroIdAck = receiveFrame(sockets[1]);
      if (zeroIdAck.type != rspframe::kCommandAck ||
          zeroIdAck.sequence != 2 || zeroIdAck.payload[5] != 1 ||
          rspframe::readU32(zeroIdAck.payload.data() + 8) != 3 ||
          receiver.frequency() != 101000000)
      {
        throw std::runtime_error(
            "Server did not reject a zero request ID without applying it");
      }

      command.sequence = 3;
      rspframe::writeU32(command.payload.data(), 2);
      command.payload[4] = 0xff;
      const auto unknownCommand = rspframe::encode(command);
      sendExact(sockets[1], unknownCommand.data(), unknownCommand.size());
      const rspframe::Frame unknownAck = receiveFrame(sockets[1]);
      if (unknownAck.type != rspframe::kCommandAck ||
          unknownAck.sequence != 3 || unknownAck.payload[5] != 1 ||
          rspframe::readU32(unknownAck.payload.data() + 8) != 1)
      {
        throw std::runtime_error(
            "Server did not acknowledge an unknown command as rejected");
      }

      command.sequence = 4;
      rspframe::writeU32(command.payload.data(), 3);
      command.payload[4] = 0x01;
      rspframe::writeU32(command.payload.data() + 5, 202000000);
      const auto failingCommand = rspframe::encode(command);
      sendExact(sockets[1], failingCommand.data(), failingCommand.size());
      const rspframe::Frame failedAck = receiveFrame(sockets[1]);
      if (failedAck.type != rspframe::kCommandAck ||
          failedAck.sequence != 4 || failedAck.payload[5] != 2 ||
          rspframe::readU32(failedAck.payload.data() + 8) != 5 ||
          receiver.frequency() != 101000000)
      {
        throw std::runtime_error(
            "Server did not acknowledge receiver errors as failed");
      }
    }
    catch (...)
    {
      testError = std::current_exception();
      ::shutdown(sockets[1], SHUT_RDWR);
    }
    ::close(sockets[1]);
    sessionThread.join();
    Logger::instance().shutdown();
    if (sessionError)
    {
      std::rethrow_exception(sessionError);
    }
    if (testError)
    {
      std::rethrow_exception(testError);
    }
  }

  void verifyHealthFailureStopsSession(bool extendedMode)
  {
    if (Logger::instance().initialize(
            "/tmp/rsptcp-client-session-health-test.log", false) != 0)
    {
      throw std::runtime_error("Failed to initialize test logger");
    }

    int sockets[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) < 0)
    {
      Logger::instance().shutdown();
      throw std::runtime_error("Failed to create test socket pair");
    }

    timeval receiveTimeout{3, 0};
    ::setsockopt(sockets[1], SOL_SOCKET, SO_RCVTIMEO, &receiveTimeout,
                 sizeof(receiveTimeout));

    FailingReceiver receiver;
    RspReceiverConfig config;
    IQSampleQueue sampleQueue(config.sampleFormat);
    std::atomic<bool> receiverHealthy{true};
    ClientSession session(receiver, config, sampleQueue, receiverHealthy,
                          extendedMode);
    std::exception_ptr sessionError;
    std::thread sessionThread([&]
                              {
                                try
                                {
                                  session.run(sockets[0]);
                                }
                                catch (...)
                                {
                                  sessionError = std::current_exception();
                                }
                                ::close(sockets[0]);
                              });

    std::exception_ptr testError;
    try
    {
      std::array<std::uint8_t, 12> header{};
      receiveExact(sockets[1], header.data(), header.size());
      if (std::memcmp(header.data(), "RTL0", 4) != 0)
      {
        throw std::runtime_error("Session did not send the RTL-TCP header");
      }

      if (extendedMode)
      {
        std::array<std::uint8_t, 45> capabilities{};
        receiveExact(sockets[1], capabilities.data(), capabilities.size());
        if (std::memcmp(capabilities.data(), "RSP0", 4) != 0)
        {
          throw std::runtime_error(
              "Session did not send RSP extended capabilities");
        }
        std::uint32_t versionNetwork = 0;
        std::memcpy(&versionNetwork, capabilities.data() + 4,
                    sizeof(versionNetwork));
        if (ntohl(versionNetwork) != RSP_CAPABILITIES_VERSION)
        {
          throw std::runtime_error(
              "Session sent an invalid RSP capabilities version");
        }
      }

      std::uint8_t data[4096];
      while (true)
      {
        const ssize_t received = ::recv(sockets[1], data, sizeof(data), 0);
        if (received == 0)
        {
          break;
        }
        if (received < 0)
        {
          throw std::runtime_error("Session did not close after receiver failure");
        }
      }
    }
    catch (...)
    {
      testError = std::current_exception();
      ::shutdown(sockets[1], SHUT_RDWR);
    }
    ::close(sockets[1]);
    sessionThread.join();
    Logger::instance().shutdown();

    if (sessionError)
    {
      std::rethrow_exception(sessionError);
    }
    if (testError)
    {
      std::rethrow_exception(testError);
    }
    if (receiverHealthy.load() || !receiver.stopped())
    {
      throw std::runtime_error(
          "Receiver failure was not propagated to session health");
    }
  }
}

void verifyDummyHdrCommand()
{
  SessionTestReceiver receiver;
  receiver.setDeviceInfo(
      {"Dummy RSPdx-R2", SDRPLAY_RSPdxR2_ID, RSP_CAPABILITY_AGC, 1});
  RspReceiverConfig config;
  CommandHandler handler(receiver, config, true);

  const CommandResult result =
      handler.execute(RSP_TCP_COMMAND_SET_HDR, 0);
  if (result.status != CommandStatus::Applied || receiver.hdrEnabled() ||
      receiver.hdrUpdates() != 1)
  {
    throw std::runtime_error(
        "HDR-off command was not applied to the dummy RSPdx-R2");
  }
}

int main()
{
  try
  {
    verifyDummyHdrCommand();
    verifyHealthFailureStopsSession(false);
    verifyHealthFailureStopsSession(true);
    verifyFramedFeedbackSession(RspSampleFormat::Unsigned8);
    verifyFramedFeedbackSession(RspSampleFormat::Signed16);
  }
  catch (const std::exception &error)
  {
    std::fprintf(stderr, "Client session health test failed: %s\n",
                 error.what());
    return 1;
  }
  return 0;
}
