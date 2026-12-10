#include "client_session.h"
#include "logger.h"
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

int main()
{
  try
  {
    verifyHealthFailureStopsSession(false);
    verifyHealthFailureStopsSession(true);
  }
  catch (const std::exception &error)
  {
    std::fprintf(stderr, "Client session health test failed: %s\n",
                 error.what());
    return 1;
  }
  return 0;
}
