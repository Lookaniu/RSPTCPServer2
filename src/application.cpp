#include "application.h"
#include "client_session.h"
#include "dummy_receiver.h"
#include "iq_sample_queue.h"
#include "logger.h"
#include "network_server.h"
#include "receiver_discovery.h"
#include "rsp1_receiver.h"
#include "rsp2_receiver.h"
#include "rspdxr2_receiver.h"

#include "rsp_tcp_api.h"
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cerrno>
#include <exception>
#include <getopt.h>
#include <memory>
#include <stdio.h>
#include <unistd.h>

extern "C" int rsp_tcp_server_run(int argc, char **argv);

namespace
{
  volatile std::sig_atomic_t gShutdownSignal = 0;
  constexpr std::uint32_t kMinFrequencyHz = 1000;
  constexpr std::uint32_t kMaxFrequencyHz = 2000000000;
  constexpr std::uint32_t kMinHdrFrequencyHz = kMinFrequencyHz;
  constexpr std::uint32_t kMaxHdrFrequencyHz = 2000000;

  extern "C" void applicationSignalHandler(int signalNumber)
  {
    gShutdownSignal = signalNumber;
  }

  class SignalHandlerGuard
  {
  public:
    SignalHandlerGuard()
    {
      struct sigaction action{};
      action.sa_handler = applicationSignalHandler;
      sigemptyset(&action.sa_mask);
      action.sa_flags = 0;

      for (int signalNumber : mSignals)
      {
        if (::sigaction(signalNumber, &action, &mPrevious[mInstalled]) < 0)
        {
          const int error = errno;
          restore();
          throw std::runtime_error(std::string("Cannot install signal handler: ") +
                                   std::strerror(error));
        }
        ++mInstalled;
      }
    }

    ~SignalHandlerGuard() { restore(); }

    SignalHandlerGuard(const SignalHandlerGuard &) = delete;
    SignalHandlerGuard &operator=(const SignalHandlerGuard &) = delete;

  private:
    void restore() noexcept
    {
      while (mInstalled > 0)
      {
        --mInstalled;
        if (::sigaction(mSignals[mInstalled], &mPrevious[mInstalled],
                        nullptr) < 0)
        {
          std::fprintf(stderr, "Cannot restore signal handler: %s\n",
                       std::strerror(errno));
        }
      }
    }

    const int mSignals[3] = {SIGINT, SIGTERM, SIGQUIT};
    struct sigaction mPrevious[3]{};
    std::size_t mInstalled = 0;
  };
}

Application::Application(int argc, char **argv)
    : mArgC(argc), mArgV(argv)
{
  mExitApp = false;

  ParseArguments();
}

double Application::atofs(char *s)
{
  char last;
  int len;
  double suff = 1.0;
  len = strlen(s);
  last = s[len - 1];
  s[len - 1] = '\0';
  switch (last)
  {
  case 'g':
  case 'G':
    suff *= 1e3;
    /* fall-through */
  case 'm':
  case 'M':
    suff *= 1e3;
    /* fall-through */
  case 'k':
  case 'K':
    suff *= 1e3;
    suff *= atof(s);
    s[len - 1] = last;
    return suff;
  }
  s[len - 1] = last;
  return atof(s);
}

void Application::ParseArguments()
{
  static const struct option longOptions[] = {
      {"dummy-receiver", no_argument, nullptr, 1000},
      {"legacy-server", no_argument, nullptr, 'L'},
      {nullptr, 0, nullptr, 0}};
  int opt = 0;

  while ((opt = getopt_long(mArgC, mArgV,
                            "a:p:f:b:s:n:d:P:l:TvADBFRENHhL",
                            longOptions, nullptr)) != -1)
  {
    switch (opt)
    {
    case 1000:
      mAppConfig.useDummyReceiver = true;
      break;
    case 'd': // Device number
      mAppConfig.device = atoi(optarg) - 1;
      break;
    case 'b': // Bit depth (8/16)
      mAppConfig.bitDepth = atoi(optarg);
      break;
    case 'P': // Antenna (0/1/2)
      mRcvInitialConfig.antenna = static_cast<RspAntennaPort>(atoi(optarg));
      break;
    case 'f':
      mRcvInitialConfig.frequencyHz = (uint32_t)atofs(optarg);
      break;
    case 's':
      mRcvInitialConfig.sampleRateHz = (uint32_t)atofs(optarg);
      break;
    case 'a': // IP adress (127.0.0.1)
      mAppConfig.ipAddr = optarg;
      break;
    case 'p': // IP Port (1234)
      mAppConfig.port = atoi(optarg);
      break;
    case 'n':
      // llbuf_num = atoi(optarg);
      break;
    case 'l':
      mAppConfig.logFile = optarg;
      break;
    case 'T':
      mRcvInitialConfig.biasTEnabled = true;
      break;
    case 'R':
      mRcvInitialConfig.referenceOutputEnabled = true;
      break;
    case 'H':
      mRcvInitialConfig.hdrEnabled = true;
      break;
    case 'v':
      mAppConfig.verbose = true;
      break;
    case 'E':
      mAppConfig.extendedMode = true;
      break;
    case 'N':
      mAppConfig.useNetworkServer = true;
      break;
    case 'L':
      mAppConfig.useNetworkServer = false;
      break;
    case 'A':
      mRcvInitialConfig.notches |= RSP_TCP_NOTCH_AM;
      break;
    case 'D':
      mRcvInitialConfig.notches |= RSP_TCP_NOTCH_DAB;
      break;
    case 'B':
      mRcvInitialConfig.notches |= RSP_TCP_NOTCH_BROADCAST;
      break;
    case 'F':
      mRcvInitialConfig.notches |= RSP_TCP_NOTCH_RF;
      break;
    case 'h':
    default:
      return PrintUsage();
    }
  }
}

void Application::PrintUsage()
{
  printf(SERVER_NAME
         ", TCP I/Q data server for SDRPlay receivers, "
         "version " SERVER_VERSION "\n\n"
         "Usage:\n"
         "\t" SERVER_NAME " [OPTIONS]\n\n"
         "Options:\n"
         "\t-a listen address\n"
         "\t-p listen port (default: 1234)\n"
         "\t-n max number of linked list buffers to keep (default: 500)\n"
         "\t-l log file path (default: rsptcpsrv2.log)\n"
         "\t-v Verbose output (debug) enable (default: disabled)\n"
         "\t-E RSP extended mode enable (default: rtl_tcp compatible mode)\n"
         "\t-N Use the NetworkServer implementation (default; compatibility flag)\n"
         "\t-L, --legacy-server Use the legacy rsp_tcp.c implementation\n"
         "\t===============================================================================\n"
         "\t-d RSP device to use (default: 1, first found)\n"
         "\t-P Antenna Port select* (0/1/2, default: 0, Port A)\n"
         "\t-T Bias-T enable* (default: disabled)\n"
         "\t-R Refclk output enable* (default: disabled)\n"
         "\t-H HDR mode enable* (NetworkServer only; RF frequency 1 kHz to below 2 MHz)\n"
         "\t-f frequency to tune to [Hz]\n"
         "\t-s samplerate in Hz (default: 2000000 Hz)\n"
         "\t===============================================================================\n"
         "\t-A AM notch enable (default: disabled)\n"
         "\t-B Broadcast notch enable (default: disabled)\n"
         "\t-D DAB notch enable (default: disabled)\n"
         "\t-F RF notch enable (default: disabled)\n"
         "\t-b Sample bit-depth (8/16 default: 8)\n"
         "\t-h This help\n"
         "\t===============================================================================\n"
         "\t--dummy-receiver Use synthetic IQ samples (NetworkServer only)\n"
        );

  mExitApp = true;
}

bool Application::ValidateConfig()
{
  if (mAppConfig.bitDepth != 8 && mAppConfig.bitDepth != 16)
  {
    logerr("[RSP] Sample bit-depth must be 8 or 16\n");
    return false;
  }
  if (!mAppConfig.useDummyReceiver && mAppConfig.device < 0)
  {
    logerr("[RSP] Device number must be greater than zero\n");
    return false;
  }
  if (mRcvInitialConfig.frequencyHz < kMinFrequencyHz ||
      mRcvInitialConfig.frequencyHz > kMaxFrequencyHz)
  {
    logerr("[RSP] Frequency must be from 1 kHz to 2 GHz");
    return false;
  }
  if (mRcvInitialConfig.hdrEnabled &&
      (mRcvInitialConfig.frequencyHz < kMinHdrFrequencyHz ||
       mRcvInitialConfig.frequencyHz >= kMaxHdrFrequencyHz))
  {
    logerr("[RSP] HDR mode requires an RF frequency from 1 kHz to below 2 MHz");
    return false;
  }
  return true;
}

int Application::run()
{
  if (true == mExitApp)
  {
    return 0;
  }

  if (Logger::instance().initialize(mAppConfig.logFile, mAppConfig.verbose) != 0)
  {
    fprintf(stderr, "Could not create log instance\n");
    return 1;
  }

  loginfo(SERVER_NAME " version %s\n\n", SERVER_VERSION);

  if (mAppConfig.useDummyReceiver && !mAppConfig.useNetworkServer)
  {
    logerr("[RSP] --dummy-receiver cannot be used with --legacy-server");
    Logger::instance().shutdown();
    return 1;
  }

  if (mRcvInitialConfig.hdrEnabled && !mAppConfig.useNetworkServer)
  {
    logerr("[RSP] HDR startup option requires the NetworkServer path");
    Logger::instance().shutdown();
    return 1;
  }

  if (mAppConfig.useNetworkServer && !ValidateConfig())
  {
    Logger::instance().shutdown();
    return 1;
  }

  int result = 0;
  if (mAppConfig.useNetworkServer)
  {
    try
    {
      gShutdownSignal = 0;
      SignalHandlerGuard signalHandlerGuard;
      loginfo("[SYS] Using the new NetworkServer implementation");
      RspReceiverConfig receiverConfig = mRcvInitialConfig;
      receiverConfig.sampleFormat =
          mAppConfig.bitDepth == 16 ? RspSampleFormat::Signed16
                                    : RspSampleFormat::Unsigned8;
      IQSampleQueue sampleQueue(receiverConfig.sampleFormat);
      std::atomic<bool> receiverHealthy{true};
      std::unique_ptr<RSPReceiver> receiver;
      if (mAppConfig.useDummyReceiver)
      {
        loginfo("[SYS] Using the dummy receiver");
        receiver.reset(new DummyReceiver());
        receiver->open();
      }
      else
      {
        const std::uint32_t deviceIndex =
            static_cast<std::uint32_t>(mAppConfig.device);
        const ReceiverDiscovery::Selection selection =
            ReceiverDiscovery::discover(deviceIndex);
        switch (selection.hardwareVersion)
        {
        case SDRPLAY_RSP1_ID:
          receiver.reset(new RSP1Receiver(selection.modelIndex));
          loginfo("[SYS] Using RSP1 receiver");
          break;
        case SDRPLAY_RSP2_ID:
          receiver.reset(new RSP2Receiver(selection.modelIndex));
          loginfo("[SYS] Using RSP2 receiver");
          break;
        case SDRPLAY_RSPdxR2_ID:
          receiver.reset(new RSPDXR2Receiver(selection.modelIndex));
          loginfo("[SYS] Using RSPdx-R2 receiver");
          break;
        default:
          throw std::runtime_error(
              "The selected SDRplay device model is not supported by the "
              "NetworkServer receiver");
        }
        receiver->open();
      }
      receiver->setReferenceOutput(mRcvInitialConfig.referenceOutputEnabled);
      const auto shutdownRequested = [] { return gShutdownSignal != 0; };
      ClientSession clientSession(*receiver, receiverConfig, sampleQueue,
                                   receiverHealthy, mAppConfig.extendedMode,
                                   shutdownRequested);

      NetworkServer networkServer(
          mAppConfig.ipAddr, mAppConfig.port,
          [&clientSession](int clientSocket)
          {
            clientSession.run(clientSocket);
          });
      networkServer.run(shutdownRequested);
      if (gShutdownSignal != 0)
      {
        loginfo("[SYS] Shutdown requested by signal %d",
                static_cast<int>(gShutdownSignal));
      }
      receiver->close();
    }
    catch (const std::exception &error)
    {
      logerr("[RSP] NetworkServer receiver failed: %s", error.what());
      result = 1;
    }
  }
  else
  {
    optind = 1;
    result = rsp_tcp_server_run(mArgC, mArgV);
  }

  loginfo("bye!");
  Logger::instance().shutdown();

  return result;
}
