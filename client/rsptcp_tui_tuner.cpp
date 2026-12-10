#include <arpa/inet.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <netdb.h>
#include <ncurses.h>
#include <optional>
#include <poll.h>
#include <portaudio.h>
#include "rsp_frame_protocol.h"
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

constexpr std::size_t kDongleInfoSize = 12;
constexpr std::size_t kCapabilitiesSize = 45;
constexpr std::size_t kFftSize = 256;
constexpr std::size_t kMaxSpectrumSamples = 4096;
constexpr double kSpectrumFloorDbfs = -140.0;
constexpr std::uint32_t kMaxFrequencyHz = 2000000000;
constexpr std::uint32_t kMinSampleRateHz = 31250;
constexpr std::uint32_t kMaxSampleRateHz = 10000000;
constexpr std::uint32_t kDefaultFrequencyHz = 100000000;
constexpr std::uint32_t kDefaultSampleRateHz = 2000000;
constexpr std::uint32_t kAudioOutputRateHz = 48000;
constexpr double kAudioLowpassHz = 5000.0;
constexpr std::uint32_t kDefaultGainIndex = 0;
constexpr std::int32_t kDefaultAgcSetpointDbfs = -30;
constexpr std::int32_t kDefaultFrequencyCorrectionPpm = 0;

constexpr std::uint8_t kSetFrequency = 0x01;
constexpr std::uint8_t kSetSampleRate = 0x02;
constexpr std::uint8_t kSetGainMode = 0x03;
constexpr std::uint8_t kSetGain = 0x04;
constexpr std::uint8_t kSetFrequencyCorrection = 0x05;
constexpr std::uint8_t kSetGainIndex = 0x0D;
constexpr std::uint8_t kSetLegacyBiasT = 0x0E;
constexpr std::uint8_t kSetAntenna = 0x1F;
constexpr std::uint8_t kSetLnaState = 0x20;
constexpr std::uint8_t kSetIfGainReduction = 0x21;
constexpr std::uint8_t kSetAgc = 0x22;
constexpr std::uint8_t kSetAgcSetpoint = 0x23;
constexpr std::uint8_t kSetNotch = 0x24;
constexpr std::uint8_t kSetBiasT = 0x25;
constexpr std::uint8_t kSetReferenceOutput = 0x26;
constexpr std::uint8_t kSetHdr = 0x27;

constexpr std::uint32_t kCapabilityBiasT = 1U << 0;
constexpr std::uint32_t kCapabilityReferenceOutput = 1U << 1;
constexpr std::uint32_t kCapabilityBroadcastNotch = 1U << 3;
constexpr std::uint32_t kCapabilityDabNotch = 1U << 4;
constexpr std::uint32_t kCapabilityAmNotch = 1U << 5;
constexpr std::uint32_t kCapabilityRfNotch = 1U << 6;
constexpr std::uint32_t kCapabilityAgc = 1U << 7;
constexpr std::uint32_t kCapabilityFramedFeedback = 1U << 8;
constexpr short kColorHeader = 1;
constexpr short kColorInfo = 2;
constexpr short kColorValue = 3;
constexpr short kColorNotice = 4;
constexpr short kColorError = 5;
constexpr short kColorSpectrumLow = 6;
constexpr short kColorSpectrumMid = 7;
constexpr short kColorSpectrumHigh = 8;
constexpr short kColorSpectrumPeak = 9;
volatile std::sig_atomic_t gExitRequested = 0;
bool gColorsAvailable = false;

void requestExit(int)
{
  gExitRequested = 1;
}

void colorOn(short pair, bool bold = false)
{
  if (gColorsAvailable)
  {
    attron(COLOR_PAIR(pair));
  }
  if (bold)
  {
    attron(A_BOLD);
  }
}

void colorOff(short pair, bool bold = false)
{
  if (bold)
  {
    attroff(A_BOLD);
  }
  if (gColorsAvailable)
  {
    attroff(COLOR_PAIR(pair));
  }
}

struct ServerInfo
{
  bool extended = false;
  std::uint32_t tunerType = 0;
  std::uint32_t gainCount = 0;
  std::uint32_t version = 0;
  std::uint32_t capabilities = 0;
  bool framedFeedback = false;
  std::uint32_t hardwareVersion = 0;
  std::uint32_t sampleFormat = 0;
  std::uint8_t antennaCount = 0;
  std::string thirdAntennaName;
  std::int32_t thirdAntennaFrequencyLimitHz = 0;
  std::uint8_t tunerCount = 0;
  std::uint8_t ifgrMin = 0;
  std::uint8_t ifgrMax = 0;
  std::string model;
};

struct ProgramOptions
{
  std::string host = "127.0.0.1";
  std::string port = "1234";
  std::uint32_t legacySampleFormat = 1;
  bool sampleFormatSpecified = false;
};

struct RequestedState
{
  std::optional<std::uint32_t> frequencyHz;
  std::optional<std::uint32_t> sampleRateHz;
  std::optional<std::uint32_t> antenna;
  std::optional<std::uint32_t> lnaState;
  std::optional<std::int32_t> ifgrDb;
  std::optional<bool> agcEnabled;
  std::optional<std::int32_t> agcSetpointDbfs;
  std::optional<std::uint32_t> notchMask;
  std::optional<bool> biasTEnabled;
  std::optional<bool> referenceOutputEnabled;
  std::optional<bool> hdrEnabled;
  std::optional<std::int32_t> frequencyCorrectionPpm;
  std::optional<std::uint32_t> gainIndex;
  std::optional<std::uint32_t> rtlGainTenthsDb;
  std::optional<bool> rtlAutomaticGain;
};

class SocketHandle
{
public:
  explicit SocketHandle(int socket) : mSocket(socket) {}
  ~SocketHandle()
  {
    if (mSocket >= 0)
    {
      ::close(mSocket);
    }
  }

  SocketHandle(const SocketHandle &) = delete;
  SocketHandle &operator=(const SocketHandle &) = delete;

  int get() const { return mSocket; }

private:
  int mSocket;
};

struct AddrInfoDeleter
{
  void operator()(addrinfo *address) const
  {
    if (address)
    {
      ::freeaddrinfo(address);
    }
  }
};

class NcursesSession
{
public:
  NcursesSession()
  {
    if (!::initscr())
    {
      throw std::runtime_error("Cannot initialize ncurses");
    }
    mActive = true;
    ::cbreak();
    ::noecho();
    ::keypad(stdscr, TRUE);
    ::timeout(100);
    ::curs_set(0);
    if (::has_colors() && ::start_color() != ERR)
    {
      const short background =
          ::use_default_colors() == ERR ? COLOR_BLACK : -1;
      gColorsAvailable =
          ::init_pair(kColorHeader, COLOR_CYAN, background) != ERR &&
          ::init_pair(kColorInfo, COLOR_BLUE, background) != ERR &&
          ::init_pair(kColorValue, COLOR_GREEN, background) != ERR &&
          ::init_pair(kColorNotice, COLOR_YELLOW, background) != ERR &&
          ::init_pair(kColorError, COLOR_RED, background) != ERR &&
          ::init_pair(kColorSpectrumLow, COLOR_CYAN, background) != ERR &&
          ::init_pair(kColorSpectrumMid, COLOR_GREEN, background) != ERR &&
          ::init_pair(kColorSpectrumHigh, COLOR_YELLOW, background) != ERR &&
          ::init_pair(kColorSpectrumPeak, COLOR_RED, background) != ERR;
    }
    std::signal(SIGINT, requestExit);
    std::signal(SIGTERM, requestExit);
    std::signal(SIGHUP, requestExit);
  }

  ~NcursesSession()
  {
    if (mActive)
    {
      ::curs_set(1);
      ::endwin();
    }
  }

  NcursesSession(const NcursesSession &) = delete;
  NcursesSession &operator=(const NcursesSession &) = delete;

private:
  bool mActive = false;
};

short waitForSocket(int socket, short events, int timeoutMs)
{
  pollfd descriptor{};
  descriptor.fd = socket;
  descriptor.events = events;
  while (true)
  {
    const int result = ::poll(&descriptor, 1, timeoutMs);
    if (result < 0 && errno == EINTR)
    {
      continue;
    }
    if (result < 0)
    {
      throw std::runtime_error(std::string("Socket poll failed: ") +
                               std::strerror(errno));
    }
    if (result == 0)
    {
      throw std::runtime_error("Timed out waiting for server");
    }
    if (descriptor.revents & POLLNVAL)
    {
      throw std::runtime_error("Socket became invalid");
    }
    if (descriptor.revents & POLLERR)
    {
      int socketError = 0;
      socklen_t errorLength = sizeof(socketError);
      if (::getsockopt(socket, SOL_SOCKET, SO_ERROR, &socketError,
                       &errorLength) == 0 &&
          socketError != 0)
      {
        throw std::runtime_error(std::string("Socket error: ") +
                                 std::strerror(socketError));
      }
      throw std::runtime_error("Socket reported an error");
    }
    return descriptor.revents;
  }
}

SocketHandle connectToServer(const std::string &host, const std::string &port)
{
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo *rawAddresses = nullptr;
  const int lookup =
      ::getaddrinfo(host.c_str(), port.c_str(), &hints, &rawAddresses);
  if (lookup != 0)
  {
    throw std::runtime_error(std::string("Cannot resolve host: ") +
                             ::gai_strerror(lookup));
  }
  std::unique_ptr<addrinfo, AddrInfoDeleter> addresses(rawAddresses);

  std::string lastError = "No address was available";
  for (addrinfo *address = addresses.get(); address; address = address->ai_next)
  {
    const int socket =
        ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (socket < 0)
    {
      lastError = std::string("Cannot create socket: ") + std::strerror(errno);
      continue;
    }

#if defined(SO_NOSIGPIPE)
    const int suppressSigPipe = 1;
    if (::setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &suppressSigPipe,
                     sizeof(suppressSigPipe)) < 0)
    {
      lastError = std::string("Cannot configure socket: ") +
                  std::strerror(errno);
      ::close(socket);
      continue;
    }
#endif

    const int originalFlags = ::fcntl(socket, F_GETFL, 0);
    if (originalFlags < 0 ||
        ::fcntl(socket, F_SETFL, originalFlags | O_NONBLOCK) < 0)
    {
      lastError = std::string("Cannot configure socket: ") +
                  std::strerror(errno);
      ::close(socket);
      continue;
    }

    int result = ::connect(socket, address->ai_addr, address->ai_addrlen);
    if (result < 0 && errno == EINPROGRESS)
    {
      try
      {
        waitForSocket(socket, POLLOUT, 5000);
        int socketError = 0;
        socklen_t errorLength = sizeof(socketError);
        if (::getsockopt(socket, SOL_SOCKET, SO_ERROR, &socketError,
                         &errorLength) < 0)
        {
          throw std::runtime_error(std::string("Cannot check connection: ") +
                                   std::strerror(errno));
        }
        if (socketError != 0)
        {
          throw std::runtime_error(std::string("Cannot connect: ") +
                                   std::strerror(socketError));
        }
        result = 0;
      }
      catch (const std::exception &error)
      {
        lastError = error.what();
        ::close(socket);
        continue;
      }
    }
    else if (result < 0)
    {
      lastError = std::string("Cannot connect: ") + std::strerror(errno);
      ::close(socket);
      continue;
    }
    return SocketHandle(socket);
  }
  throw std::runtime_error(lastError);
}

void receiveExact(int socket, std::uint8_t *destination, std::size_t length,
                  int timeoutMs)
{
  std::size_t receivedTotal = 0;
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(timeoutMs);
  while (receivedTotal < length)
  {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline)
    {
      throw std::runtime_error("Timed out reading server handshake");
    }
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    const short events = waitForSocket(
        socket, POLLIN, static_cast<int>(std::max<std::int64_t>(1, remaining)));
    if (!(events & POLLIN))
    {
      if (events & POLLHUP)
      {
        throw std::runtime_error("Server closed during handshake");
      }
      continue;
    }
    const ssize_t received =
        ::recv(socket, destination + receivedTotal, length - receivedTotal, 0);
    if (received == 0)
    {
      throw std::runtime_error("Server closed during handshake");
    }
    if (received < 0)
    {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
      {
        continue;
      }
      throw std::runtime_error(std::string("Handshake receive failed: ") +
                               std::strerror(errno));
    }
    receivedTotal += static_cast<std::size_t>(received);
  }
}

std::uint32_t readNetworkU32(const std::uint8_t *data)
{
  std::uint32_t value = 0;
  std::memcpy(&value, data, sizeof(value));
  return ntohl(value);
}

std::int32_t signedParameter(std::uint32_t parameter)
{
  std::int32_t value = 0;
  std::memcpy(&value, &parameter, sizeof(value));
  return value;
}

std::int32_t decodeThirdAntennaLimit(const std::uint8_t *data)
{
  const auto little = static_cast<std::int32_t>(
      static_cast<std::uint32_t>(data[0]) |
      (static_cast<std::uint32_t>(data[1]) << 8) |
      (static_cast<std::uint32_t>(data[2]) << 16) |
      (static_cast<std::uint32_t>(data[3]) << 24));
  const auto big = static_cast<std::int32_t>(
      (static_cast<std::uint32_t>(data[0]) << 24) |
      (static_cast<std::uint32_t>(data[1]) << 16) |
      (static_cast<std::uint32_t>(data[2]) << 8) |
      static_cast<std::uint32_t>(data[3]));
  if (little == 30000000 || little == 200000000)
  {
    return little;
  }
  if (big == 30000000 || big == 200000000)
  {
    return big;
  }
  return little;
}

std::string modelName(std::uint32_t hardwareVersion)
{
  switch (hardwareVersion)
  {
  case 1:
    return "RSP1";
  case 255:
    return "RSP1A";
  case 2:
    return "RSP2/RSP2pro";
  case 3:
    return "RSPduo";
  case 4:
    return "RSPdx";
  case 6:
    return "RSP1B";
  case 7:
    return "RSPdx-R2";
  default:
    return {};
  }
}

ServerInfo readServerInfo(int socket, std::vector<std::uint8_t> &iqPrefix,
                          std::uint32_t legacySampleFormat)
{
  std::uint8_t dongle[kDongleInfoSize]{};
  receiveExact(socket, dongle, sizeof(dongle), 10000);
  if (std::memcmp(dongle, "RTL0", 4) != 0)
  {
    throw std::runtime_error("Invalid server header (expected RTL0)");
  }

  ServerInfo info;
  info.tunerType = readNetworkU32(dongle + 4);
  info.gainCount = readNetworkU32(dongle + 8);

  std::uint8_t capabilities[kCapabilitiesSize]{};
  receiveExact(socket, capabilities, 4, 10000);
  if (std::memcmp(capabilities, "RSP0", 4) != 0)
  {
    info.sampleFormat = legacySampleFormat;
    info.model = "RTL legacy";
    iqPrefix.assign(capabilities, capabilities + 4);
    return info;
  }
  info.extended = true;
  receiveExact(socket, capabilities + 4, sizeof(capabilities) - 4, 10000);

  info.version = readNetworkU32(capabilities + 4);
  info.capabilities = readNetworkU32(capabilities + 8);
  info.framedFeedback =
      (info.capabilities & kCapabilityFramedFeedback) != 0;
  info.hardwareVersion = readNetworkU32(capabilities + 16);
  info.sampleFormat = readNetworkU32(capabilities + 20);
  info.antennaCount = capabilities[24];
  const char *name = reinterpret_cast<const char *>(capabilities + 25);
  const std::size_t nameLength = strnlen(name, 13);
  info.thirdAntennaName.assign(name, nameLength);
  info.thirdAntennaFrequencyLimitHz =
      decodeThirdAntennaLimit(capabilities + 38);
  info.tunerCount = capabilities[42];
  info.ifgrMin = capabilities[43];
  info.ifgrMax = capabilities[44];
  info.model = modelName(info.hardwareVersion);

  if (info.version != 1)
  {
    throw std::runtime_error("Unsupported RSP capability version");
  }
  if (info.sampleFormat != 1 && info.sampleFormat != 2)
  {
    throw std::runtime_error("Unsupported IQ sample format");
  }
  if (info.model.empty())
  {
    throw std::runtime_error("Unknown RSP hardware version; controls disabled");
  }
  return info;
}

void sendAll(int socket, const std::uint8_t *data, std::size_t length)
{
  std::size_t sentTotal = 0;
  while (sentTotal < length)
  {
    waitForSocket(socket, POLLOUT, 2000);
#ifdef MSG_NOSIGNAL
    constexpr int sendFlags = MSG_NOSIGNAL;
#else
    constexpr int sendFlags = 0;
#endif
    const ssize_t sent =
        ::send(socket, data + sentTotal, length - sentTotal, sendFlags);
    if (sent < 0)
    {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
      {
        continue;
      }
      throw std::runtime_error(std::string("Socket send failed: ") +
                               std::strerror(errno));
    }
    if (sent == 0)
    {
      throw std::runtime_error("Server closed while sending command");
    }
    sentTotal += static_cast<std::size_t>(sent);
  }
}

void sendCommand(int socket, std::uint8_t opcode, std::uint32_t parameter)
{
  std::uint8_t frame[5];
  frame[0] = opcode;
  const std::uint32_t networkParameter = htonl(parameter);
  std::memcpy(frame + 1, &networkParameter, sizeof(networkParameter));
  sendAll(socket, frame, sizeof(frame));
}

struct CommandAcknowledgement
{
  std::uint32_t requestId = 0;
  std::uint8_t opcode = 0;
  std::uint8_t status = 0;
  std::uint32_t resultCode = 0;
  std::uint32_t detail = 0;
};

class CommandTransport
{
public:
  CommandTransport(int socket, bool framed) : mSocket(socket), mFramed(framed) {}

  bool usesFraming() const { return mFramed; }

  void requestFramedMode()
  {
    if (!mFramed)
    {
      return;
    }
    ::sendCommand(mSocket, 0x28, 1);
  }

  void waitForModeReady()
  {
    if (!mFramed)
    {
      return;
    }
    std::unique_lock<std::mutex> lock(mMutex);
    if (!mChanged.wait_for(lock, std::chrono::seconds(10), [this]
                           { return mModeReady || mFailed; }))
    {
      throw std::runtime_error("Timed out waiting for framed-mode acknowledgement");
    }
    if (mFailed)
    {
      throw std::runtime_error(mFailure);
    }
  }

  void modeReadyReceived()
  {
    std::lock_guard<std::mutex> lock(mMutex);
    if (!mFramed || mModeReady)
    {
      throw std::runtime_error("Unexpected MODE_READY frame");
    }
    mModeReady = true;
    mChanged.notify_all();
  }

  void acknowledge(const rspframe::Frame &frame)
  {
    if (frame.payload.size() != 16 || frame.payload[6] != 0 ||
        frame.payload[7] != 0)
    {
      throw std::runtime_error("Malformed command acknowledgement payload");
    }
    std::lock_guard<std::mutex> lock(mMutex);
    if (!mWaitingForAck || frame.sequence != mExpectedAckSequence++)
    {
      throw std::runtime_error("Unexpected command acknowledgement sequence");
    }
    CommandAcknowledgement acknowledgement;
    acknowledgement.requestId = rspframe::readU32(frame.payload.data());
    acknowledgement.opcode = frame.payload[4];
    acknowledgement.status = frame.payload[5];
    acknowledgement.resultCode = rspframe::readU32(frame.payload.data() + 8);
    acknowledgement.detail = rspframe::readU32(frame.payload.data() + 12);
    if (acknowledgement.requestId != mPendingRequestId ||
        acknowledgement.opcode != mPendingOpcode ||
        acknowledgement.status > 2)
    {
      throw std::runtime_error("Command acknowledgement does not match request");
    }
    mAcknowledgement = acknowledgement;
    mChanged.notify_all();
  }

  std::optional<CommandAcknowledgement> sendCommand(
      std::uint8_t opcode, std::uint32_t parameter)
  {
    if (!mFramed)
    {
      ::sendCommand(mSocket, opcode, parameter);
      return std::nullopt;
    }

    rspframe::Frame frame;
    std::uint32_t requestId = 0;
    frame.type = rspframe::kCommand;
    {
      std::lock_guard<std::mutex> lock(mMutex);
      if (!mModeReady || mFailed)
      {
        throw std::runtime_error(
            mFailed ? mFailure : "Framed mode is not ready");
      }
      if (mWaitingForAck || mNextRequestId == 0)
      {
        throw std::runtime_error(
            "Cannot send command while another acknowledgement is pending");
      }
      requestId = mNextRequestId++;
      mPendingRequestId = requestId;
      mPendingOpcode = opcode;
      mWaitingForAck = true;
      mAcknowledgement.reset();
      frame.sequence = mNextCommandSequence++;
    }
    frame.payload.resize(9);
    rspframe::writeU32(frame.payload.data(), requestId);
    frame.payload[4] = opcode;
    rspframe::writeU32(frame.payload.data() + 5, parameter);

    try
    {
      const auto bytes = rspframe::encode(frame);
      sendAll(mSocket, bytes.data(), bytes.size());
    }
    catch (...)
    {
      std::lock_guard<std::mutex> lock(mMutex);
      mWaitingForAck = false;
      throw;
    }

    std::unique_lock<std::mutex> lock(mMutex);
    if (!mChanged.wait_for(lock, std::chrono::seconds(5), [this]
                           { return mAcknowledgement.has_value() || mFailed; }))
    {
      mWaitingForAck = false;
      throw std::runtime_error("Timed out waiting for command acknowledgement");
    }
    if (mFailed)
    {
      mWaitingForAck = false;
      throw std::runtime_error(mFailure);
    }
    mWaitingForAck = false;
    return std::exchange(mAcknowledgement, std::nullopt);
  }

  void fail(const std::string &message)
  {
    std::lock_guard<std::mutex> lock(mMutex);
    mFailed = true;
    mFailure = message;
    mChanged.notify_all();
  }

private:
  int mSocket;
  bool mFramed;
  std::mutex mMutex;
  std::condition_variable mChanged;
  bool mModeReady = false;
  bool mFailed = false;
  bool mWaitingForAck = false;
  std::string mFailure;
  std::uint32_t mNextRequestId = 1;
  std::uint32_t mNextCommandSequence = 0;
  std::uint32_t mExpectedAckSequence = 0;
  std::uint32_t mPendingRequestId = 0;
  std::uint8_t mPendingOpcode = 0;
  std::optional<CommandAcknowledgement> mAcknowledgement;
};

class SystemGainState
{
public:
  struct Snapshot
  {
    std::optional<std::int32_t> gainTenthsDb;
    std::uint64_t droppedIqBatches = 0;
  };

  void update(std::optional<std::int32_t> value, std::uint32_t sequence)
  {
    std::lock_guard<std::mutex> lock(mMutex);
    mValue = value;
    if (mHaveSequence)
    {
      const std::uint32_t missing = sequence - mExpectedSequence;
      if (sequence != mExpectedSequence && missing >= 0x80000000U)
      {
        throw std::runtime_error("IQ frame sequence moved backwards");
      }
      mDroppedIqBatches += missing;
    }
    else
    {
      mDroppedIqBatches += sequence;
      mHaveSequence = true;
    }
    mExpectedSequence = sequence + 1;
  }

  Snapshot get() const
  {
    std::lock_guard<std::mutex> lock(mMutex);
    return {mValue, mDroppedIqBatches};
  }

private:
  mutable std::mutex mMutex;
  std::optional<std::int32_t> mValue;
  std::uint32_t mExpectedSequence = 0;
  std::uint64_t mDroppedIqBatches = 0;
  bool mHaveSequence = false;
};

class AudioSampleQueue
{
public:
  void push(float sample)
  {
    const std::uint64_t write = mWriteIndex.load(std::memory_order_relaxed);
    const std::uint64_t read = mReadIndex.load(std::memory_order_acquire);
    if (write - read >= mSamples.size())
    {
      return;
    }
    mSamples[write % mSamples.size()] = sample;
    mWriteIndex.store(write + 1, std::memory_order_release);
  }

  float pop()
  {
    const std::uint64_t read = mReadIndex.load(std::memory_order_relaxed);
    if (read == mWriteIndex.load(std::memory_order_acquire))
    {
      return 0.0F;
    }
    const float sample = mSamples[read % mSamples.size()];
    mReadIndex.store(read + 1, std::memory_order_release);
    return sample;
  }

  void clear()
  {
    mReadIndex.store(mWriteIndex.load(std::memory_order_acquire),
                     std::memory_order_release);
  }

private:
  std::array<float, 16384> mSamples{};
  std::atomic<std::uint64_t> mWriteIndex{0};
  std::atomic<std::uint64_t> mReadIndex{0};
};

class BiquadLowpass
{
public:
  void configure(double sampleRate, double cutoff, double q)
  {
    const double omega = 2.0 * std::acos(-1.0) * cutoff / sampleRate;
    const double cosine = std::cos(omega);
    const double alpha = std::sin(omega) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    mB0 = (1.0 - cosine) * 0.5 / a0;
    mB1 = (1.0 - cosine) / a0;
    mB2 = mB0;
    mA1 = -2.0 * cosine / a0;
    mA2 = (1.0 - alpha) / a0;
    reset();
  }

  double process(double input)
  {
    const double output =
        mB0 * input + mB1 * mInput1 + mB2 * mInput2 -
        mA1 * mOutput1 - mA2 * mOutput2;
    mInput2 = mInput1;
    mInput1 = input;
    mOutput2 = mOutput1;
    mOutput1 = output;
    return output;
  }

private:
  void reset()
  {
    mInput1 = 0.0;
    mInput2 = 0.0;
    mOutput1 = 0.0;
    mOutput2 = 0.0;
  }

  double mB0 = 0.0;
  double mB1 = 0.0;
  double mB2 = 0.0;
  double mA1 = 0.0;
  double mA2 = 0.0;
  double mInput1 = 0.0;
  double mInput2 = 0.0;
  double mOutput1 = 0.0;
  double mOutput2 = 0.0;
};

class AmDemodulator
{
public:
  AmDemodulator(AudioSampleQueue &output, std::uint32_t inputRate)
      : mOutput(output), mInputRate(inputRate)
  {
  }

  void setEnabled(bool enabled)
  {
    mEnabled.store(enabled, std::memory_order_release);
  }

  bool enabled() const
  {
    return mEnabled.load(std::memory_order_acquire);
  }

  void setInputRate(std::uint32_t inputRate)
  {
    mInputRate.store(inputRate, std::memory_order_release);
  }

  void process(const std::complex<double> &sample)
  {
    if (!mEnabled.load(std::memory_order_acquire))
    {
      mWasEnabled = false;
      return;
    }

    const std::uint32_t inputRate =
        mInputRate.load(std::memory_order_acquire);
    if (inputRate == 0)
    {
      return;
    }
    if (!mWasEnabled || inputRate != mConfiguredInputRate)
    {
      configure(inputRate);
    }

    const double inPhase =
        mRfLowpassI2.process(mRfLowpassI1.process(sample.real()));
    const double quadrature =
        mRfLowpassQ2.process(mRfLowpassQ1.process(sample.imag()));
    const double envelope = std::hypot(inPhase, quadrature);
    const double dcFree =
        mDcAlpha * (mPreviousDcFree + envelope - mPreviousEnvelope);
    mPreviousEnvelope = envelope;
    mPreviousDcFree = dcFree;
    double audio = mLowpassA.process(dcFree);
    audio = mLowpassB.process(audio);

    mResamplePhase += kAudioOutputRateHz;
    while (mResamplePhase >= inputRate)
    {
      mResamplePhase -= inputRate;
      mOutput.push(static_cast<float>(
          std::clamp(audio * kAudioGain, -1.0, 1.0)));
    }
  }

private:
  void configure(std::uint32_t inputRate)
  {
    const double rate = inputRate;
    const double cutoff = std::min(kAudioLowpassHz, rate * 0.2);
    mDcAlpha = std::exp(-2.0 * std::acos(-1.0) * 35.0 / rate);
    mPreviousEnvelope = 0.0;
    mPreviousDcFree = 0.0;
    mRfLowpassI1.configure(rate, cutoff, 0.5411961);
    mRfLowpassI2.configure(rate, cutoff, 1.306563);
    mRfLowpassQ1.configure(rate, cutoff, 0.5411961);
    mRfLowpassQ2.configure(rate, cutoff, 1.306563);
    mLowpassA.configure(rate, cutoff, 0.5411961);
    mLowpassB.configure(rate, cutoff, 1.306563);
    mResamplePhase = 0;
    mConfiguredInputRate = inputRate;
    mWasEnabled = true;
  }

  static constexpr double kAudioGain = 12.0;
  AudioSampleQueue &mOutput;
  std::atomic<bool> mEnabled{false};
  std::atomic<std::uint32_t> mInputRate;
  std::uint32_t mConfiguredInputRate = 0;
  std::uint64_t mResamplePhase = 0;
  double mDcAlpha = 0.0;
  double mPreviousEnvelope = 0.0;
  double mPreviousDcFree = 0.0;
  bool mWasEnabled = false;
  BiquadLowpass mRfLowpassI1;
  BiquadLowpass mRfLowpassI2;
  BiquadLowpass mRfLowpassQ1;
  BiquadLowpass mRfLowpassQ2;
  BiquadLowpass mLowpassA;
  BiquadLowpass mLowpassB;
};

class AudioOutput
{
public:
  explicit AudioOutput(AudioSampleQueue &samples) : mSamples(samples) {}

  ~AudioOutput()
  {
    if (mStream)
    {
      ::Pa_AbortStream(mStream);
      ::Pa_CloseStream(mStream);
    }
    if (mInitialized)
    {
      ::Pa_Terminate();
    }
  }

  AudioOutput(const AudioOutput &) = delete;
  AudioOutput &operator=(const AudioOutput &) = delete;

  void start()
  {
    if (mStream)
    {
      return;
    }
    if (!mInitialized)
    {
      const PaError result = ::Pa_Initialize();
      if (result != paNoError)
      {
        throw std::runtime_error(std::string("PortAudio initialization failed: ") +
                                 ::Pa_GetErrorText(result));
      }
      mInitialized = true;
    }
    PaError result = ::Pa_OpenDefaultStream(
        &mStream, 0, 1, paFloat32, kAudioOutputRateHz, 512,
        &AudioOutput::callback, this);
    if (result != paNoError)
    {
      mStream = nullptr;
      throw std::runtime_error(std::string("Cannot open audio output: ") +
                               ::Pa_GetErrorText(result));
    }
    mSamples.clear();
    result = ::Pa_StartStream(mStream);
    if (result != paNoError)
    {
      ::Pa_CloseStream(mStream);
      mStream = nullptr;
      throw std::runtime_error(std::string("Cannot start audio output: ") +
                               ::Pa_GetErrorText(result));
    }
  }

  void stop()
  {
    if (!mStream)
    {
      return;
    }
    const PaError stopResult = ::Pa_StopStream(mStream);
    const PaError closeResult = ::Pa_CloseStream(mStream);
    mStream = nullptr;
    mSamples.clear();
    if (stopResult != paNoError)
    {
      throw std::runtime_error(std::string("Cannot stop audio output: ") +
                               ::Pa_GetErrorText(stopResult));
    }
    if (closeResult != paNoError)
    {
      throw std::runtime_error(std::string("Cannot close audio output: ") +
                               ::Pa_GetErrorText(closeResult));
    }
  }

private:
  static int callback(const void *, void *output, unsigned long frameCount,
                      const PaStreamCallbackTimeInfo *, PaStreamCallbackFlags,
                      void *userData)
  {
    auto *audio = static_cast<AudioOutput *>(userData);
    auto *destination = static_cast<float *>(output);
    for (unsigned long i = 0; i < frameCount; ++i)
    {
      destination[i] = audio->mSamples.pop();
    }
    return paContinue;
  }

  AudioSampleQueue &mSamples;
  PaStream *mStream = nullptr;
  bool mInitialized = false;
};

class SpectrumBuffer
{
public:
  explicit SpectrumBuffer(std::uint32_t sampleFormat)
      : mBytesPerPair(sampleFormat == 1 ? 2 : 4)
  {
  }

  void consume(const std::uint8_t *bytes, std::size_t length,
               AmDemodulator &amDemodulator)
  {
    std::lock_guard<std::mutex> lock(mMutex);
    for (std::size_t i = 0; i < length; ++i)
    {
      mPending.push_back(bytes[i]);
      if (mPending.size() != mBytesPerPair)
      {
        continue;
      }
      std::complex<double> sample;
      if (mBytesPerPair == 2)
      {
        const double inPhase =
            (static_cast<int>(mPending[0]) - 128) / 128.0;
        const double quadrature =
            (static_cast<int>(mPending[1]) - 128) / 128.0;
        sample = {inPhase, quadrature};
      }
      else
      {
        std::int16_t inPhase = 0;
        std::int16_t quadrature = 0;
        std::memcpy(&inPhase, mPending.data(), sizeof(inPhase));
        std::memcpy(&quadrature, mPending.data() + sizeof(inPhase),
                    sizeof(quadrature));
        sample = {inPhase / 32768.0, quadrature / 32768.0};
      }
      mPending.clear();
      amDemodulator.process(sample);
      mSamples[mNextSample] = sample;
      mNextSample = (mNextSample + 1) % kMaxSpectrumSamples;
      mSampleCount = std::min(mSampleCount + 1, kMaxSpectrumSamples);
    }
  }

  std::optional<std::array<double, kFftSize>> powerSpectrum() const
  {
    std::array<std::complex<double>, kFftSize> values{};
    {
      std::lock_guard<std::mutex> lock(mMutex);
      if (mSampleCount < kFftSize)
      {
        return std::nullopt;
      }
      const std::size_t first =
          (mNextSample + kMaxSpectrumSamples - kFftSize) %
          kMaxSpectrumSamples;
      for (std::size_t i = 0; i < kFftSize; ++i)
      {
        const std::size_t sampleIndex =
            (first + i) % kMaxSpectrumSamples;
        const double window =
            0.5 - 0.5 * std::cos(2.0 * std::acos(-1.0) * i /
                                 static_cast<double>(kFftSize - 1));
        values[i] = mSamples[sampleIndex] * window;
      }
    }

    fft(values);
    std::array<double, kFftSize> result{};
    const double normalization = static_cast<double>(kFftSize) * 0.25;
    for (std::size_t i = 0; i < kFftSize; ++i)
    {
      const std::size_t shifted = (i + kFftSize / 2) % kFftSize;
      const double magnitude = std::abs(values[i]) / normalization;
      const double db = 20.0 * std::log10(std::max(magnitude, 1e-7));
      result[shifted] = std::clamp(db, kSpectrumFloorDbfs, 0.0);
    }
    return result;
  }

private:
  static void fft(std::array<std::complex<double>, kFftSize> &values)
  {
    for (std::size_t i = 1, j = 0; i < kFftSize; ++i)
    {
      std::size_t bit = kFftSize >> 1;
      for (; j & bit; bit >>= 1)
      {
        j ^= bit;
      }
      j ^= bit;
      if (i < j)
      {
        std::swap(values[i], values[j]);
      }
    }

    for (std::size_t length = 2; length <= kFftSize; length <<= 1)
    {
      const double angle = -2.0 * std::acos(-1.0) / length;
      const std::complex<double> root(std::cos(angle), std::sin(angle));
      for (std::size_t start = 0; start < kFftSize; start += length)
      {
        std::complex<double> factor(1.0, 0.0);
        for (std::size_t i = 0; i < length / 2; ++i)
        {
          const auto even = values[start + i];
          const auto odd = values[start + i + length / 2] * factor;
          values[start + i] = even + odd;
          values[start + i + length / 2] = even - odd;
          factor *= root;
        }
      }
    }
  }

  const std::size_t mBytesPerPair;
  mutable std::mutex mMutex;
  std::array<std::complex<double>, kMaxSpectrumSamples> mSamples{};
  std::size_t mNextSample = 0;
  std::size_t mSampleCount = 0;
  std::vector<std::uint8_t> mPending;
};

void receiveStream(int socket, SpectrumBuffer &spectrum,
                   AmDemodulator &amDemodulator,
                   std::atomic<bool> &running, std::mutex &errorMutex,
                   std::string &error, const ServerInfo &info,
                   CommandTransport &commands, SystemGainState &systemGain)
{
  std::array<std::uint8_t, 8192> buffer{};
  auto lastReceive = std::chrono::steady_clock::now();
  std::vector<std::uint8_t> transitionBuffer;
  rspframe::Parser frameParser;
  bool framedMode = !info.framedFeedback;

  auto processFrame = [&](const rspframe::Frame &frame)
  {
    if (frame.type == rspframe::kIqData)
    {
      std::optional<std::int32_t> gain;
      bool gainFound = false;
      for (const rspframe::Tlv &extension : frame.extensions)
      {
        if (extension.type != rspframe::kSystemGainTlv)
        {
          continue;
        }
        if (gainFound || extension.value.size() != 4)
        {
          throw std::runtime_error("Malformed SYSTEM_GAIN frame metadata");
        }
        const std::uint32_t encoded = rspframe::readU32(extension.value.data());
        std::int64_t signedValue = encoded;
        if ((encoded & 0x80000000U) != 0)
        {
          signedValue -= (1LL << 32);
        }
        gain = static_cast<std::int32_t>(signedValue);
        gainFound = true;
      }
      systemGain.update(gain, frame.sequence);
      spectrum.consume(frame.payload.data(), frame.payload.size(),
                       amDemodulator);
    }
    else if (frame.type == rspframe::kCommandAck)
    {
      commands.acknowledge(frame);
    }
    else if (frame.type == rspframe::kModeReady)
    {
      throw std::runtime_error("Unexpected duplicate MODE_READY frame");
    }
  };

  auto processFramedBytes = [&](const std::uint8_t *data, std::size_t length)
  {
    frameParser.append(data, length);
    rspframe::Frame frame;
    while (frameParser.next(frame))
    {
      processFrame(frame);
    }
  };

  auto consumeTransitionBytes = [&](const std::uint8_t *data,
                                    std::size_t length)
  {
    transitionBuffer.insert(transitionBuffer.end(), data, data + length);
    constexpr std::array<std::uint8_t, 8> marker{
        'R', 'S', 'P', 'F', 'R', 'A', 'M', 'E'};
    while (!framedMode)
    {
      const auto markerAt =
          std::search(transitionBuffer.begin(), transitionBuffer.end(),
                      marker.begin(), marker.end());
      if (markerAt == transitionBuffer.end())
      {
        const std::size_t keep = std::min(marker.size() - 1,
                                          transitionBuffer.size());
        const std::size_t commit = transitionBuffer.size() - keep;
        if (commit != 0)
        {
          spectrum.consume(transitionBuffer.data(), commit, amDemodulator);
          transitionBuffer.erase(
              transitionBuffer.begin(),
              transitionBuffer.begin() + static_cast<std::ptrdiff_t>(commit));
        }
        return;
      }
      if (markerAt != transitionBuffer.begin())
      {
        const std::size_t rawLength = static_cast<std::size_t>(
            std::distance(transitionBuffer.begin(), markerAt));
        spectrum.consume(transitionBuffer.data(), rawLength, amDemodulator);
        transitionBuffer.erase(
            transitionBuffer.begin(),
            transitionBuffer.begin() + static_cast<std::ptrdiff_t>(rawLength));
      }

      rspframe::Frame candidate;
      std::size_t candidateLength = 0;
      const rspframe::ProbeStatus probe = rspframe::tryDecode(
          transitionBuffer.data(), transitionBuffer.size(), candidate,
          candidateLength);
      if (probe == rspframe::ProbeStatus::NeedMore)
      {
        return;
      }
      if (probe == rspframe::ProbeStatus::Complete &&
          candidate.type == rspframe::kModeReady &&
          candidate.sequence == 0 && candidate.payload.empty())
      {
        transitionBuffer.erase(
            transitionBuffer.begin(),
            transitionBuffer.begin() +
                static_cast<std::ptrdiff_t>(candidateLength));
        framedMode = true;
        commands.modeReadyReceived();
        if (!transitionBuffer.empty())
        {
          processFramedBytes(transitionBuffer.data(),
                             transitionBuffer.size());
          transitionBuffer.clear();
        }
        return;
      }

      spectrum.consume(transitionBuffer.data(), 1, amDemodulator);
      transitionBuffer.erase(transitionBuffer.begin());
    }
  };

  try
  {
    while (running.load())
    {
      pollfd descriptor{};
      descriptor.fd = socket;
      descriptor.events = POLLIN;
      const int ready = ::poll(&descriptor, 1, 500);
      if (ready < 0)
      {
        if (errno == EINTR)
        {
          continue;
        }
        throw std::runtime_error(std::string("Stream poll failed: ") +
                                 std::strerror(errno));
      }
      if (ready == 0)
      {
        if (std::chrono::steady_clock::now() - lastReceive >=
            std::chrono::seconds(3))
        {
          throw std::runtime_error("No IQ samples received for 3 seconds");
        }
        continue;
      }
      if (descriptor.revents & (POLLERR | POLLNVAL))
      {
        throw std::runtime_error("Server stream socket failed");
      }
      if (!(descriptor.revents & POLLIN))
      {
        if (descriptor.revents & POLLHUP)
        {
          throw std::runtime_error("Server disconnected");
        }
        continue;
      }
      const ssize_t received =
          ::recv(socket, buffer.data(), buffer.size(), 0);
      if (received == 0)
      {
        throw std::runtime_error("Server disconnected");
      }
      if (received < 0)
      {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
        {
          continue;
        }
        throw std::runtime_error(std::string("Stream receive failed: ") +
                                 std::strerror(errno));
      }
      lastReceive = std::chrono::steady_clock::now();
      if (info.framedFeedback && !framedMode)
      {
        consumeTransitionBytes(buffer.data(),
                               static_cast<std::size_t>(received));
      }
      else if (framedMode && info.framedFeedback)
      {
        processFramedBytes(buffer.data(), static_cast<std::size_t>(received));
      }
      else
      {
        spectrum.consume(buffer.data(), static_cast<std::size_t>(received),
                         amDemodulator);
      }
    }
  }
  catch (const std::exception &exception)
  {
    if (running.exchange(false))
    {
      std::lock_guard<std::mutex> lock(errorMutex);
      error = exception.what();
    }
    commands.fail(exception.what());
  }
}

class StreamWorker
{
public:
  StreamWorker(int socket, SpectrumBuffer &spectrum,
               AmDemodulator &amDemodulator,
               std::atomic<bool> &running, std::mutex &errorMutex,
               std::string &error, const ServerInfo &info,
               CommandTransport &commands, SystemGainState &systemGain)
      : mSocket(socket), mRunning(running),
        mThread(receiveStream, socket, std::ref(spectrum),
                std::ref(amDemodulator), std::ref(running),
                std::ref(errorMutex), std::ref(error), std::cref(info),
                std::ref(commands), std::ref(systemGain))
  {
  }

  ~StreamWorker()
  {
    mRunning.store(false);
    ::shutdown(mSocket, SHUT_RDWR);
    if (mThread.joinable())
    {
      mThread.join();
    }
  }

  StreamWorker(const StreamWorker &) = delete;
  StreamWorker &operator=(const StreamWorker &) = delete;

private:
  int mSocket;
  std::atomic<bool> &mRunning;
  std::thread mThread;
};

std::string showBool(const std::optional<bool> &value)
{
  if (!value)
  {
    return "unknown";
  }
  return *value ? "ON (requested)" : "OFF (requested)";
}

std::string showRequested(const std::optional<std::uint32_t> &value)
{
  return value ? std::to_string(*value) + " (requested)" : "unknown";
}

std::string showRequested(const std::optional<std::int32_t> &value)
{
  return value ? std::to_string(*value) + " (requested)" : "unknown";
}

std::string showRequestedMask(const std::optional<std::uint32_t> &value)
{
  if (!value)
  {
    return "unknown";
  }
  std::ostringstream mask;
  mask << "0x" << std::hex << *value << " (requested)";
  return mask.str();
}

std::string capabilityNames(const ServerInfo &info)
{
  std::ostringstream result;
  bool first = true;
  const auto add = [&result, &first](const char *name)
  {
    if (!first)
    {
      result << ' ';
    }
    result << name;
    first = false;
  };
  if (info.capabilities & (1U << 7))
    add("AGC");
  if (info.capabilities & kCapabilityBiasT)
    add("Bias-T");
  if (info.capabilities & kCapabilityReferenceOutput)
    add("Ref-Out");
  if (info.capabilities & (1U << 2))
    add("Ref-In");
  if (info.capabilities & kCapabilityBroadcastNotch)
    add("Broadcast");
  if (info.capabilities & kCapabilityDabNotch)
    add("DAB");
  if (info.capabilities & kCapabilityAmNotch)
    add("AM");
  if (info.capabilities & kCapabilityRfNotch)
    add("RF-notch");
  if (info.framedFeedback)
    add("Framed-ACK/IQ-metadata");
  return first ? "none" : result.str();
}

void drawSpectrum(int row, int columns, SpectrumBuffer &spectrum,
                  std::optional<std::uint32_t> sampleRate,
                  std::array<double, kFftSize> &averaged,
                  bool &hasAverage)
{
  const auto power = spectrum.powerSpectrum();
  if (!power)
  {
    colorOn(kColorInfo);
    mvaddnstr(row, 2, "Waiting for IQ samples...", columns - 4);
    colorOff(kColorInfo);
    return;
  }
  for (std::size_t i = 0; i < kFftSize; ++i)
  {
    if (!hasAverage)
    {
      averaged[i] = (*power)[i];
    }
    else
    {
      averaged[i] = averaged[i] * 0.75 + (*power)[i] * 0.25;
    }
  }
  hasAverage = true;

  const double spectrumPeak =
      *std::max_element(averaged.begin(), averaged.end());
  const bool belowFloor = spectrumPeak <= kSpectrumFloorDbfs + 0.5;
  const double displayFloor =
      belowFloor ? kSpectrumFloorDbfs
                 : std::max(kSpectrumFloorDbfs, spectrumPeak - 60.0);
  const double displayCeiling =
      belowFloor ? kSpectrumFloorDbfs + 1.0
                 : std::min(0.0, spectrumPeak + 3.0);
  if (belowFloor)
  {
    colorOn(kColorInfo);
    mvprintw(row - 1, 2, "Auto scale: below %.0f dBFS", displayFloor);
    colorOff(kColorInfo);
  }
  else
  {
    colorOn(kColorInfo);
    mvprintw(row - 1, 2, "Auto scale: %.0f..%.0f dBFS", displayFloor,
             displayCeiling);
    colorOff(kColorInfo);
  }

  const int width = std::max(1, columns - 4);
  static constexpr char levels[] = " .:-=+*#@";
  for (int column = 0; column < width; ++column)
  {
    const std::size_t first =
        static_cast<std::size_t>(column) * kFftSize / width;
    const std::size_t last = std::max(
        first + 1,
        static_cast<std::size_t>(column + 1) * kFftSize / width);
    double peak = -100.0;
    for (std::size_t bin = first; bin < std::min(last, kFftSize); ++bin)
    {
      peak = std::max(peak, averaged[bin]);
    }
    const int level =
        belowFloor
            ? 2
            : std::clamp(static_cast<int>(
                             (peak - displayFloor) * 8.0 /
                             (displayCeiling - displayFloor)),
                         0, 8);
    const short pair = level <= 2   ? kColorSpectrumLow
                       : level <= 4 ? kColorSpectrumMid
                       : level <= 6 ? kColorSpectrumHigh
                                    : kColorSpectrumPeak;
    colorOn(pair, true);
    mvaddch(row, column + 2, levels[level]);
    colorOff(pair, true);
  }

  const auto peakIterator =
      std::max_element(averaged.begin(), averaged.end());
  const std::size_t peakBin =
      static_cast<std::size_t>(peakIterator - averaged.begin());
  const double offsetHz =
      (static_cast<double>(peakBin) / kFftSize - 0.5) *
      sampleRate.value_or(0);
  std::ostringstream summary;
  if (sampleRate)
  {
    summary << "Span +/-" << std::fixed << std::setprecision(3)
            << *sampleRate / 2000000.0 << " MHz";
  }
  else
  {
    summary << "Span unknown";
  }
  if (belowFloor)
  {
    summary << "   Peak below " << std::fixed << std::setprecision(0)
            << kSpectrumFloorDbfs << " dBFS (IQ near zero)";
  }
  else
  {
    summary << "   Peak " << std::fixed << std::setprecision(1)
            << *peakIterator << " dBFS at " << std::showpos
            << offsetHz / 1000.0 << " kHz";
  }
  colorOn(belowFloor ? kColorNotice : kColorValue);
  mvaddnstr(row + 1, 2, summary.str().c_str(), columns - 4);
  colorOff(belowFloor ? kColorNotice : kColorValue);
}

std::string askText(const std::string &prompt)
{
  ::echo();
  ::curs_set(1);
  move(LINES - 1, 0);
  clrtoeol();
  mvaddnstr(LINES - 1, 0, prompt.c_str(), COLS - 1);
  ::refresh();
  char input[128]{};
  ::timeout(-1);
  const int result = ::getnstr(input, static_cast<int>(sizeof(input) - 1));
  ::timeout(100);
  ::noecho();
  ::curs_set(0);
  if (result == ERR)
  {
    return {};
  }
  return input;
}

std::int64_t parseInteger(const std::string &text, const char *name,
                          std::int64_t minimum, std::int64_t maximum,
                          int base = 10)
{
  if (text.empty())
  {
    throw std::invalid_argument(std::string("Missing ") + name);
  }
  errno = 0;
  char *end = nullptr;
  const long long value = std::strtoll(text.c_str(), &end, base);
  if (errno != 0 || !end || *end != '\0' || value < minimum ||
      value > maximum)
  {
    throw std::invalid_argument(std::string("Invalid ") + name);
  }
  return value;
}

std::int64_t askInteger(const std::string &prompt, const char *name,
                        std::int64_t minimum, std::int64_t maximum,
                        int base = 10)
{
  return parseInteger(askText(prompt), name, minimum, maximum, base);
}

std::string antennaName(const ServerInfo &info,
                        const std::optional<std::uint32_t> &antenna)
{
  if (!antenna)
  {
    return "unknown";
  }
  if (*antenna == 0)
  {
    return info.model == "RSPduo" ? "Tuner 1 / Ant A" : "Antenna A";
  }
  if (*antenna == 1)
  {
    return info.model == "RSPduo" ? "Tuner 2 / Ant B" : "Antenna B";
  }
  if (*antenna == 2)
  {
    return info.thirdAntennaName.empty() ? "Input 2" : info.thirdAntennaName;
  }
  return "invalid";
}

void drawUi(const std::string &host, const std::string &port,
            const ServerInfo &info, const RequestedState &state,
            SpectrumBuffer &spectrum, SystemGainState::Snapshot systemGain,
            const std::string &message,
            bool connected, bool amAudioEnabled,
            std::uint32_t tuneStepHz,
            std::array<double, kFftSize> &averaged, bool &hasAverage)
{
  ::erase();
  int rows = 0;
  int columns = 0;
  getmaxyx(stdscr, rows, columns);
  if (rows < 18 || columns < 50)
  {
    colorOn(kColorNotice, true);
    mvaddnstr(0, 0, "Resize terminal to at least 50x18.", columns);
    colorOff(kColorNotice, true);
    mvaddnstr(2, 0, "Q quit  ? help", columns);
    ::refresh();
    return;
  }

  std::ostringstream title;
  title << "RSP TCP TUNER   " << host << ':' << port << "   "
        << (connected
                ? (info.extended ? "CONNECTED / EXTENDED"
                                 : "CONNECTED / RTL LEGACY")
                : "DISCONNECTED");
  colorOn(connected ? kColorHeader : kColorError, true);
  mvaddnstr(0, 0, title.str().c_str(), columns - 1);
  colorOff(connected ? kColorHeader : kColorError, true);

  std::ostringstream hardware;
  if (info.extended)
  {
    hardware << info.model << "  hw=" << info.hardwareVersion
             << "  protocol=" << info.version
             << "  caps=0x" << std::hex << std::setw(8) << std::setfill('0')
             << info.capabilities << std::dec << " (" << capabilityNames(info)
             << ')';
  }
  else
  {
    hardware << "RTL-compatible mode  tuner=" << info.tunerType
             << "  gain-count=" << info.gainCount;
  }
  colorOn(kColorInfo, true);
  mvaddnstr(1, 0, hardware.str().c_str(), columns - 1);
  colorOff(kColorInfo, true);

  std::ostringstream details;
  if (info.extended)
  {
    details << "RTL tuner=" << info.tunerType
            << " gain-count=" << info.gainCount
            << "  antennas=" << static_cast<unsigned int>(info.antennaCount)
            << "  third=" << (info.thirdAntennaName.empty() ? "none" : info.thirdAntennaName)
            << (info.thirdAntennaFrequencyLimitHz > 0
                    ? " <" + std::to_string(info.thirdAntennaFrequencyLimitHz / 1000000) +
                          " MHz"
                    : "")
            << "  tuners=" << static_cast<unsigned int>(info.tunerCount)
            << "  IFGR=" << static_cast<unsigned int>(info.ifgrMin) << ".."
            << static_cast<unsigned int>(info.ifgrMax) << " dB";
  }
  else
  {
    details << "IQ format " << (info.sampleFormat == 1 ? "8-bit" : "16-bit")
            << " (selected with --bits); live format changes are unavailable";
  }
  colorOn(kColorInfo);
  mvaddnstr(2, 0, details.str().c_str(), columns - 1);
  colorOff(kColorInfo);
  colorOn(amAudioEnabled ? kColorValue : kColorInfo);
  mvaddnstr(3, 0,
            amAudioEnabled
                ? "AM audio: ON (envelope, mono 48 kHz; M toggles)"
                : "AM audio: muted (envelope, mono 48 kHz; press M to enable)",
            columns - 1);
  colorOff(amAudioEnabled ? kColorValue : kColorInfo);

  const std::string format =
      info.sampleFormat == 1 ? "unsigned 8-bit" : "signed 16-bit";
  const std::string formatLabel =
      info.extended ? format : format + " (--bits)";
  std::ostringstream frequency;
  if (state.frequencyHz)
  {
    frequency << std::fixed << std::setprecision(6)
              << *state.frequencyHz / 1000000.0 << " MHz (requested)";
  }
  else
  {
    frequency << "unknown";
  }
  std::ostringstream rate;
  if (state.sampleRateHz)
  {
    rate << std::fixed << std::setprecision(3)
         << *state.sampleRateHz / 1000000.0 << " MS/s (requested)";
  }
  else
  {
    rate << "unknown";
  }
  colorOn(kColorValue, true);
  mvprintw(4, 0, "RF: %s   Sample rate: %s   IQ: %s",
           frequency.str().c_str(), rate.str().c_str(), formatLabel.c_str());
  colorOff(kColorValue, true);

  const std::string agcLabel =
      info.extended
          ? showBool(state.agcEnabled)
      : state.rtlAutomaticGain
          ? (*state.rtlAutomaticGain ? "RTL AUTO (requested)"
                                     : "RTL MANUAL (requested)")
          : "unknown";
  const std::string setpointText =
      info.extended && state.agcSetpointDbfs
          ? std::to_string(*state.agcSetpointDbfs) + " dBFS (requested)"
      : info.extended ? "unknown"
                      : "unsupported";
  colorOn(kColorValue);
  mvprintw(5, 0, "AGC: %s   Set point: %s   LNA: %s   IFGR: %s dB",
           agcLabel.c_str(), setpointText.c_str(),
           info.extended ? showRequested(state.lnaState).c_str()
                         : "unsupported",
           info.extended ? showRequested(state.ifgrDb).c_str()
                         : "unsupported");
  const std::string antennaText = info.extended
                                      ? antennaName(info, state.antenna) +
                                            (info.antennaCount > 1 &&
                                                     state.antenna
                                                 ? " (requested)"
                                                 : "")
                                      : "unsupported";
  mvprintw(6, 0, "Antenna: %s   Bias-T: %s   Ref out: %s   HDR: %s",
           antennaText.c_str(),
           info.extended
               ? (info.capabilities & kCapabilityBiasT)
                     ? showBool(state.biasTEnabled).c_str()
                     : "unsupported"
           : state.biasTEnabled ? showBool(state.biasTEnabled).c_str()
                                : "available via RTL 0x0E",
           (info.capabilities & kCapabilityReferenceOutput)
               ? showBool(state.referenceOutputEnabled).c_str()
               : "unsupported",
           info.extended &&
                   (info.model == "RSPdx" || info.model == "RSPdx-R2")
               ? showBool(state.hdrEnabled).c_str()
               : "unsupported");
  colorOff(kColorValue);
  colorOn(kColorInfo);
  mvprintw(7, 0, "Notches: %s   Frequency correction: %s ppm   Tune step: %u Hz",
           info.extended ? showRequestedMask(state.notchMask).c_str()
                         : "unsupported",
           showRequested(state.frequencyCorrectionPpm).c_str(),
           tuneStepHz);

  mvprintw(8, 0, "Gain index: %s   RTL gain: %s tenths dB   RTL mode: %s",
           showRequested(state.gainIndex).c_str(),
           showRequested(state.rtlGainTenthsDb).c_str(),
           state.rtlAutomaticGain
               ? (*state.rtlAutomaticGain ? "automatic (requested)"
                                          : "manual (requested)")
               : "unknown");
  colorOff(kColorInfo);
  std::ostringstream gain;
  if (!info.extended)
  {
    gain << "System gain: unsupported";
  }
  else if (systemGain.gainTenthsDb)
  {
    gain << std::fixed << std::setprecision(1)
         << "System gain: " << *systemGain.gainTenthsDb / 10.0
         << " dB (API-reported)";
  }
  else
  {
    gain << "System gain: unknown (API telemetry unavailable)";
  }
  if (info.framedFeedback)
  {
    gain << "   Dropped IQ batches: " << systemGain.droppedIqBatches;
  }
  colorOn(kColorInfo);
  mvaddnstr(9, 0, gain.str().c_str(), columns - 1);
  colorOff(kColorInfo);
  colorOn(kColorHeader, true);
  mvaddnstr(10, 0, "Spectrum (relative dBFS; cyan low to red peak)",
            columns - 1);
  colorOff(kColorHeader, true);
  drawSpectrum(12, columns, spectrum, state.sampleRateHz, averaged, hasAverage);
  if (state.sampleRateHz)
  {
    const double halfSpan = *state.sampleRateHz / 2000000.0;
    std::ostringstream axis;
    axis << std::fixed << std::setprecision(3) << -halfSpan
         << " MHz" << std::string(std::max(1, columns - 17), ' ')
         << "+" << halfSpan << " MHz";
    mvaddnstr(14, 0, axis.str().c_str(), columns - 1);
  }
  else
  {
    mvaddnstr(14, 0, "Frequency axis unavailable until sample rate is requested",
              columns - 1);
  }

  const short messageColor =
      !connected || message.find("Command rejected") != std::string::npos ||
              message.find("Command failed") != std::string::npos ||
              message.find("Startup command") != std::string::npos
          ? kColorError
      : message.find("Command applied") != std::string::npos ||
              message.find("Sent command") != std::string::npos ||
              message.find("Startup defaults") != std::string::npos
          ? kColorValue
          : kColorNotice;
  colorOn(messageColor, true);
  mvaddnstr(rows - 3, 0, message.c_str(), columns - 1);
  colorOff(messageColor, true);
  colorOn(kColorInfo);
  if (info.extended)
  {
    mvaddnstr(rows - 2, 0,
              "F freq  S rate  G gain  A ant  N notch  B Bias-T  R ref  H HDR  M audio",
              columns - 1);
    mvaddnstr(rows - 1, 0,
              "Space AGC  C correction  Left/Right tune  +/- step  ? help  Q quit",
              columns - 1);
  }
  else
  {
    mvaddnstr(rows - 2, 0,
              "F freq  S rate  G gain  B Bias-T  C correction  M audio  ? help  Q quit",
              columns - 1);
    mvaddnstr(rows - 1, 0,
              "Left/Right tune  +/- step  G menu: RTL AGC / gain  (RTL mode)",
              columns - 1);
  }
  colorOff(kColorInfo);
  ::refresh();
}

bool supportsHdr(const ServerInfo &info)
{
  return info.model == "RSPdx" || info.model == "RSPdx-R2";
}

bool askBoolean(const char *label)
{
  const auto value = askInteger(std::string(label) + " (0=off, 1=on): ",
                                label, 0, 1);
  return value != 0;
}

bool askSafetyToggle(const char *label)
{
  if (!askBoolean(label))
  {
    return false;
  }
  if (askText(std::string("Confirm ") + label +
              " ON? Type YES to continue: ") != "YES")
  {
    throw std::invalid_argument(std::string(label) +
                                " enable cancelled; no command sent");
  }
  return true;
}

const char *commandResultName(std::uint32_t code)
{
  switch (code)
  {
  case 0:
    return "NONE";
  case 1:
    return "UNKNOWN_COMMAND";
  case 2:
    return "UNSUPPORTED";
  case 3:
    return "INVALID_PARAMETER";
  case 4:
    return "RECEIVER_INACTIVE";
  case 5:
    return "HARDWARE_ERROR";
  case 6:
    return "UPDATE_TIMEOUT";
  case 7:
    return "INTERNAL_ERROR";
  default:
    return "UNKNOWN_RESULT";
  }
}

void requireApplied(
    const std::optional<CommandAcknowledgement> &acknowledgement)
{
  if (!acknowledgement || acknowledgement->status == 0)
  {
    return;
  }
  std::ostringstream error;
  error << (acknowledgement->status == 1 ? "Command rejected" :
                                          "Command failed")
        << " (" << commandResultName(acknowledgement->resultCode) << ')';
  if (acknowledgement->detail != 0)
  {
    error << " detail=" << acknowledgement->detail;
  }
  throw std::runtime_error(error.str());
}

void reportSent(std::string &message, std::uint8_t opcode,
                std::uint32_t parameter,
                const std::optional<CommandAcknowledgement> &acknowledgement)
{
  std::ostringstream result;
  result << (acknowledgement ? "Command applied " : "Sent command ")
         << "0x" << std::hex << std::setw(2) << std::setfill('0')
         << static_cast<unsigned int>(opcode) << " parameter 0x" << std::setw(8)
         << parameter << std::dec
         << (acknowledgement ? " (acknowledged)" : " (not acknowledged)");
  message = result.str();
}

std::vector<std::string> usageHelpLines()
{
  return {
      "Connects to RSP extended mode when RSP0 is present; otherwise uses RTL legacy mode.",
      "Extended IQ format is read from RSP0. Legacy defaults to unsigned 8-bit IQ;",
      "use --bits 16 when the legacy server was started with 16-bit output.",
      "On connect, requests 100 MHz, 2 MS/s, automatic gain, and 0 PPM correction.",
      "Extended mode also requests gain index 0, AGC -30 dBFS, no notches, antenna A,",
      "and Bias-T/reference/HDR off where supported. Framed-capable servers",
      "acknowledge each command; legacy or older servers remain unacknowledged.",
      "",
      "LIVE KEYS",
      "  F  RF frequency in Hz, 1 kHz..2 GHz (RSP1: 10 kHz min; RTL command 0x01).",
      "  S  Sample rate in Hz, 31,250..10,000,000 (command 0x02).",
      "  G  Open gain controls (see GAIN MENU below).",
      "  A  Antenna input: 0=A, 1=B, 2=third input where available (extended 0x1F).",
      "  N  Notch mask 0..15 (extended 0x24; AM=1, Broadcast=2, DAB=4, RF=8).",
      "  B  Bias-T: 0=off, 1=on; confirmation required (extended 0x25 / RTL 0x0E).",
      "  R  Reference output: 0=off, 1=on; confirmation required (extended 0x26).",
      "  H  HDR: RSPdx/RSPdx-R2 only, 1 kHz..<2 MHz (extended 0x27).",
      "  Space  AGC control (extended 0x22; RTL automatic gain mode 0x03).",
      "  M  Toggle mono envelope AM audio; PortAudio output is muted on startup.",
      "  C  Frequency correction in signed PPM (command 0x05).",
      "  Left/Right  Tune by the current step; +/- changes step (starts at 1 kHz).",
      "  ?  Open this help.  Q  Quit.",
      "",
      "GAIN MENU (press G, then choose a letter)",
      "  A  AGC control: extended 0x22; RTL mode 0=automatic, 1=manual (0x03).",
      "  P  AGC set point: -100..0 dBFS (extended 0x23).",
      "  L  LNA state: 0..255, model/band dependent (extended 0x20).",
      "  I  IF gain reduction: advertised range, requires AGC off (extended 0x21).",
      "  X  Gain index: 0..28 (0x0D).",
      "  R  RTL gain: 0..496 tenths of a dB (0x04).",
      "  M  RTL gain mode: 0=automatic, 1=manual (0x03).",
      "",
      "PROTOCOL NOTES",
      "  Older/raw controls use five-byte frames: opcode + big-endian parameter.",
      "  Extended servers advertising framed feedback switch to RSPFRAME records;",
      "  each command waits for its correlated acknowledgement. IQ frames may carry",
      "  API-reported system gain metadata; unknown measurements remain unknown.",
      "  Signed values use two's-complement encoding.",
      "  RTL legacy supports frequency, rate, gain/mode, correction, and Bias-T controls.",
      "  Antenna, notches, reference output, HDR, LNA, and IFGR require RSP extended mode.",
      "  Legacy IQ is unsigned 8-bit unless --bits 16 is supplied; this client never",
      "  consumes the 4-byte IQ prefix used to detect an absent RSP0 structure.",
      "  Values are shown as requested after successful acknowledgements; there is no",
      "  current-setting readback. Unavailable controls are labelled unsupported.",
      "  Reference input is informational; this server streams only one tuner at a time.",
      "  Spectrum is a relative dBFS view, not calibrated RF power.",
      "  Color terminals use a cyan-to-red spectrum and colored status; monochrome falls back."};
}

std::vector<std::string> wrapHelpLines(
    const std::vector<std::string> &lines, std::size_t width)
{
  std::vector<std::string> wrapped;
  for (const std::string &line : lines)
  {
    if (line.empty())
    {
      wrapped.emplace_back();
      continue;
    }

    const std::size_t firstText = line.find_first_not_of(' ');
    const std::string firstIndent =
        line.substr(0, firstText == std::string::npos ? line.size() : firstText);
    const std::string continuationIndent =
        firstIndent.empty() ? std::string() : std::string(4, ' ');
    std::istringstream words(line);
    std::string word;
    std::string current = firstIndent;
    while (words >> word)
    {
      const std::size_t separator = current.size() > firstIndent.size() ? 1 : 0;
      if (current.size() + separator + word.size() > width &&
          current.size() > firstIndent.size())
      {
        wrapped.push_back(current);
        current = continuationIndent + word;
      }
      else
      {
        if (separator != 0)
        {
          current.push_back(' ');
        }
        current += word;
      }
    }
    if (!current.empty())
    {
      wrapped.push_back(current);
    }
  }
  return wrapped;
}

void showTuiHelp()
{
  int scroll = 0;
  bool done = false;
  ::timeout(-1);
  while (!done)
  {
    ::erase();
    int rows = 0;
    int columns = 0;
    getmaxyx(stdscr, rows, columns);
    const std::vector<std::string> lines =
        wrapHelpLines(usageHelpLines(),
                      static_cast<std::size_t>(std::max(1, columns - 1)));
    colorOn(kColorHeader, true);
    mvaddnstr(0, 0, "RSP TCP TUI TUNER - USAGE / CONTROL REFERENCE",
              std::max(0, columns - 1));
    colorOff(kColorHeader, true);
    const int visibleRows = std::max(1, rows - 2);
    const int maxScroll =
        std::max(0, static_cast<int>(lines.size()) - visibleRows);
    scroll = std::clamp(scroll, 0, maxScroll);
    for (int row = 0;
         row < visibleRows &&
         scroll + row < static_cast<int>(lines.size());
         ++row)
    {
      const std::string &line = lines[scroll + row];
      const bool heading =
          line == "LIVE KEYS" ||
          line == "GAIN MENU (press G, then choose a letter)" ||
          line == "PROTOCOL NOTES";
      colorOn(heading ? kColorNotice : kColorInfo, heading);
      mvaddnstr(row + 1, 0, line.c_str(),
                std::max(0, columns - 1));
      colorOff(heading ? kColorNotice : kColorInfo, heading);
    }
    colorOn(kColorInfo);
    mvaddnstr(rows - 1, 0,
              "Up/Down or PgUp/PgDn scroll; ? / Esc / Q returns to tuner",
              std::max(0, columns - 1));
    colorOff(kColorInfo);
    ::refresh();

    const int key = ::getch();
    switch (key)
    {
    case KEY_UP:
      --scroll;
      break;
    case KEY_DOWN:
      ++scroll;
      break;
    case KEY_PPAGE:
      scroll -= visibleRows;
      break;
    case KEY_NPAGE:
      scroll += visibleRows;
      break;
    case KEY_RESIZE:
      break;
    case '?':
    case 'q':
    case 'Q':
    case 27:
      done = true;
      break;
    case ERR:
      break;
    default:
      done = true;
      break;
    }
  }
  ::timeout(100);
}

void recordRequestedState(RequestedState &state, std::uint8_t opcode,
                          std::uint32_t parameter)
{
  switch (opcode)
  {
  case kSetFrequency:
    state.frequencyHz = parameter;
    break;
  case kSetSampleRate:
    state.sampleRateHz = parameter;
    break;
  case kSetGainMode:
    state.rtlAutomaticGain = parameter == 0;
    break;
  case kSetGain:
    state.rtlGainTenthsDb = parameter;
    break;
  case kSetFrequencyCorrection:
    state.frequencyCorrectionPpm = signedParameter(parameter);
    break;
  case kSetGainIndex:
    state.gainIndex = parameter;
    break;
  case kSetAntenna:
    state.antenna = parameter;
    break;
  case kSetLnaState:
    state.lnaState = parameter;
    break;
  case kSetIfGainReduction:
    state.ifgrDb = static_cast<std::int32_t>(parameter);
    break;
  case kSetAgc:
    state.agcEnabled = parameter != 0;
    break;
  case kSetAgcSetpoint:
    state.agcSetpointDbfs = signedParameter(parameter);
    break;
  case kSetNotch:
    state.notchMask = parameter;
    break;
  case kSetBiasT:
  case kSetLegacyBiasT:
    state.biasTEnabled = parameter != 0;
    break;
  case kSetReferenceOutput:
    state.referenceOutputEnabled = parameter != 0;
    break;
  case kSetHdr:
    state.hdrEnabled = parameter != 0;
    break;
  default:
    break;
  }
}

void requestStartupValue(CommandTransport &transport, RequestedState &state,
                         std::uint8_t opcode, std::uint32_t parameter,
                         std::string &message)
{
  const auto acknowledgement = transport.sendCommand(opcode, parameter);
  if (acknowledgement && acknowledgement->status != 0)
  {
    std::ostringstream result;
    result << "Startup command 0x" << std::hex << static_cast<unsigned int>(opcode)
           << std::dec << " "
           << (acknowledgement->status == 1 ? "rejected" : "failed")
           << " (" << commandResultName(acknowledgement->resultCode) << ')';
    if (acknowledgement->detail != 0)
    {
      result << " detail=" << acknowledgement->detail;
    }
    message = result.str();
    return;
  }
  recordRequestedState(state, opcode, parameter);
}

void applyStartupDefaults(CommandTransport &transport, const ServerInfo &info,
                          RequestedState &state, std::string &message)
{
  if (!info.extended)
  {
    requestStartupValue(transport, state, kSetGainMode, 0, message);
    requestStartupValue(
        transport, state, kSetFrequencyCorrection,
        static_cast<std::uint32_t>(kDefaultFrequencyCorrectionPpm), message);
    requestStartupValue(transport, state, kSetFrequency, kDefaultFrequencyHz,
                        message);
    requestStartupValue(transport, state, kSetSampleRate, kDefaultSampleRateHz,
                        message);
    return;
  }

  if (supportsHdr(info))
  {
    requestStartupValue(transport, state, kSetHdr, 0, message);
  }
  if (info.antennaCount > 1)
  {
    requestStartupValue(transport, state, kSetAntenna, 0, message);
  }
  else
  {
    state.antenna = 0;
  }
  if (info.capabilities & kCapabilityBiasT)
  {
    requestStartupValue(transport, state, kSetBiasT, 0, message);
  }
  if (info.capabilities & kCapabilityReferenceOutput)
  {
    requestStartupValue(transport, state, kSetReferenceOutput, 0, message);
  }

  requestStartupValue(transport, state, kSetNotch, 0, message);
  requestStartupValue(transport, state, kSetGainIndex, kDefaultGainIndex,
                      message);
  if (info.capabilities & kCapabilityAgc)
  {
    requestStartupValue(transport, state, kSetAgc, 1, message);
    requestStartupValue(
        transport, state, kSetAgcSetpoint,
        static_cast<std::uint32_t>(kDefaultAgcSetpointDbfs), message);
  }
  requestStartupValue(
      transport, state, kSetFrequencyCorrection,
      static_cast<std::uint32_t>(kDefaultFrequencyCorrectionPpm), message);
  requestStartupValue(transport, state, kSetFrequency, kDefaultFrequencyHz,
                      message);
  requestStartupValue(transport, state, kSetSampleRate, kDefaultSampleRateHz,
                      message);
}

void handleGainMenu(CommandTransport &transport, const ServerInfo &info,
                    RequestedState &state,
                    std::string &message)
{
  move(LINES - 1, 0);
  clrtoeol();
  addnstr(info.extended
              ? "Gain: A AGC, P set point, L LNA, I IFGR, X index, R RTL gain, M RTL mode"
              : "Gain: A RTL AGC, X gain index, R RTL gain, M RTL mode",
          COLS - 1);
  ::refresh();
  ::timeout(-1);
  const int selection = ::getch();
  ::timeout(100);
  std::uint8_t opcode = 0;
  std::uint32_t parameter = 0;
  switch (selection)
  {
  case 'a':
  case 'A':
    if (info.extended)
    {
      parameter = askBoolean("Extended AGC") ? 1U : 0U;
      opcode = kSetAgc;
    }
    else
    {
      parameter = askBoolean("RTL automatic gain mode") ? 0U : 1U;
      opcode = kSetGainMode;
    }
    break;
  case 'p':
  case 'P':
  {
    if (!info.extended)
    {
      throw std::invalid_argument(
          "AGC set point is unavailable in RTL legacy mode");
    }
    const auto value = askInteger("AGC set point dBFS (-100..0): ",
                                  "AGC set point", -100, 0);
    opcode = kSetAgcSetpoint;
    parameter = static_cast<std::uint32_t>(static_cast<std::int32_t>(value));
    break;
  }
  case 'l':
  case 'L':
    if (!info.extended)
    {
      throw std::invalid_argument("LNA state is unavailable in RTL legacy mode");
    }
    parameter = static_cast<std::uint32_t>(
        askInteger("LNA state (0..255): ", "LNA state", 0, 255));
    opcode = kSetLnaState;
    break;
  case 'i':
  case 'I':
    if (!info.extended)
    {
      throw std::invalid_argument(
          "IF gain reduction is unavailable in RTL legacy mode");
    }
    if (!state.agcEnabled.has_value() || *state.agcEnabled)
    {
      throw std::invalid_argument("Request AGC off before setting IFGR");
    }
    parameter = static_cast<std::uint32_t>(askInteger(
        "IF gain reduction dB: ", "IF gain reduction", info.ifgrMin,
        info.ifgrMax));
    opcode = kSetIfGainReduction;
    break;
  case 'x':
  case 'X':
    parameter = static_cast<std::uint32_t>(
        askInteger("Gain index (0..28): ", "gain index", 0, 28));
    opcode = kSetGainIndex;
    break;
  case 'r':
  case 'R':
    parameter = static_cast<std::uint32_t>(
        askInteger("RTL gain in tenths of dB (0..496): ",
                   "RTL gain", 0, 496));
    opcode = kSetGain;
    break;
  case 'm':
  case 'M':
    parameter = static_cast<std::uint32_t>(
        askInteger("RTL gain mode (0=automatic, 1=manual): ",
                   "RTL gain mode", 0, 1));
    opcode = kSetGainMode;
    break;
  default:
    message = "Gain menu cancelled";
    return;
  }
  const auto acknowledgement = transport.sendCommand(opcode, parameter);
  requireApplied(acknowledgement);
  recordRequestedState(state, opcode, parameter);
  reportSent(message, opcode, parameter, acknowledgement);
}

void handleCommand(int key, CommandTransport &transport,
                   const ServerInfo &info,
                   RequestedState &state, std::string &message)
{
  std::uint8_t opcode = 0;
  std::uint32_t parameter = 0;
  switch (key)
  {
  case 'f':
  case 'F':
  {
    const std::uint32_t minimum = info.model == "RSP1" ? 10000U : 1000U;
    parameter = static_cast<std::uint32_t>(askInteger(
        "RF frequency Hz: ", "frequency", minimum, kMaxFrequencyHz));
    if (state.antenna && *state.antenna == 2 &&
        info.thirdAntennaFrequencyLimitHz > 0 &&
        parameter >= static_cast<std::uint32_t>(
                         info.thirdAntennaFrequencyLimitHz))
    {
      throw std::invalid_argument(
          "Frequency is outside the selected third antenna's range");
    }
    if (state.hdrEnabled && *state.hdrEnabled &&
        (parameter < 1000 || parameter >= 2000000))
    {
      throw std::invalid_argument(
          "Disable HDR before tuning outside 1 kHz to below 2 MHz");
    }
    opcode = kSetFrequency;
    break;
  }
  case 's':
  case 'S':
    parameter = static_cast<std::uint32_t>(askInteger(
        "Sample rate Hz (31250..10000000): ", "sample rate",
        kMinSampleRateHz, kMaxSampleRateHz));
    opcode = kSetSampleRate;
    break;
  case 'g':
  case 'G':
    handleGainMenu(transport, info, state, message);
    return;
  case 'a':
  case 'A':
    if (!info.extended)
    {
      throw std::invalid_argument("Antenna selection requires extended mode");
    }
    {
      const std::int64_t maxInput = info.antennaCount > 0
                                        ? info.antennaCount - 1
                                        : 0;
      parameter = static_cast<std::uint32_t>(askInteger(
          "Antenna input (0=A, 1=B, 2=third input): ", "antenna", 0,
          maxInput));
      if (parameter == 2 && info.thirdAntennaFrequencyLimitHz > 0)
      {
        if (!state.frequencyHz)
        {
          throw std::invalid_argument(
              "Request a frequency first to validate the third input range");
        }
        if (*state.frequencyHz >= static_cast<std::uint32_t>(
                                      info.thirdAntennaFrequencyLimitHz))
        {
          throw std::invalid_argument(
              "Current requested frequency is outside the third input range");
        }
      }
      opcode = kSetAntenna;
      break;
    }
  case 'n':
  case 'N':
    if (!info.extended)
    {
      throw std::invalid_argument("Notch controls require extended mode");
    }
    parameter = static_cast<std::uint32_t>(askInteger(
        "Notch mask (0..15 or 0x0..0xf; AM=1, Broadcast=2, DAB=4, RF=8): ",
        "notch mask", 0, 15, 0));
    opcode = kSetNotch;
    if ((parameter & (1U << 1)) &&
        (info.model == "RSP2" || info.model == "RSP2/RSP2pro"))
    {
      parameter &= ~(1U << 1);
      parameter |= (1U << 3);
    }
    break;
  case 'b':
  case 'B':
    if (info.extended && !(info.capabilities & kCapabilityBiasT))
    {
      throw std::invalid_argument("Bias-T is not advertised by this device");
    }
    parameter = askSafetyToggle("Bias-T") ? 1U : 0U;
    opcode = info.extended ? kSetBiasT : kSetLegacyBiasT;
    break;
  case 'r':
  case 'R':
    if (!info.extended ||
        !(info.capabilities & kCapabilityReferenceOutput))
    {
      throw std::invalid_argument(
          "Reference-clock output is not advertised by this device");
    }
    parameter = askSafetyToggle("Reference output") ? 1U : 0U;
    opcode = kSetReferenceOutput;
    break;
  case 'h':
  case 'H':
    if (!supportsHdr(info))
    {
      throw std::invalid_argument("HDR is not supported on this model");
    }
    parameter = askBoolean("HDR mode") ? 1U : 0U;
    if (parameter != 0 &&
        (!state.frequencyHz || *state.frequencyHz < 1000 ||
         *state.frequencyHz >= 2000000))
    {
      throw std::invalid_argument(
          "Request a frequency from 1 kHz to below 2 MHz before enabling HDR");
    }
    opcode = kSetHdr;
    break;
  case ' ':
    if (info.extended)
    {
      parameter = askBoolean("Extended AGC") ? 1U : 0U;
      opcode = kSetAgc;
    }
    else
    {
      parameter = askBoolean("RTL automatic gain mode") ? 0U : 1U;
      opcode = kSetGainMode;
    }
    break;
  case 'c':
  case 'C':
  {
    const auto value = askInteger("Frequency correction PPM: ",
                                  "frequency correction",
                                  std::numeric_limits<std::int32_t>::min(),
                                  std::numeric_limits<std::int32_t>::max());
    opcode = kSetFrequencyCorrection;
    parameter = static_cast<std::uint32_t>(static_cast<std::int32_t>(value));
    break;
  }
  case '?':
    showTuiHelp();
    message = "Help closed";
    return;
  default:
    return;
  }
  const auto acknowledgement = transport.sendCommand(opcode, parameter);
  requireApplied(acknowledgement);
  recordRequestedState(state, opcode, parameter);
  reportSent(message, opcode, parameter, acknowledgement);
}

ProgramOptions parseProgramOptions(int argc, char **argv)
{
  ProgramOptions options;
  int positionalCount = 0;
  for (int i = 1; i < argc; ++i)
  {
    if (std::strcmp(argv[i], "--bits") == 0)
    {
      if (options.sampleFormatSpecified || i + 1 >= argc)
      {
        throw std::invalid_argument("--bits must be specified once as 8 or 16");
      }
      const char *bits = argv[++i];
      if (std::strcmp(bits, "8") == 0)
      {
        options.legacySampleFormat = 1;
      }
      else if (std::strcmp(bits, "16") == 0)
      {
        options.legacySampleFormat = 2;
      }
      else
      {
        throw std::invalid_argument("--bits must be 8 or 16");
      }
      options.sampleFormatSpecified = true;
      continue;
    }

    if (argv[i][0] == '-')
    {
      throw std::invalid_argument(std::string("Unknown option: ") + argv[i]);
    }
    if (positionalCount == 0)
    {
      options.host = argv[i];
    }
    else if (positionalCount == 1)
    {
      options.port = argv[i];
    }
    else
    {
      throw std::invalid_argument(
          "Too many positional arguments; expected [host [port]]");
    }
    ++positionalCount;
  }
  return options;
}

void printUsage(const char *program)
{
  std::cout << "Usage: " << program << " [host [port]] [--bits 8|16]\n"
            << "Defaults: host 127.0.0.1, port 1234\n"
            << "Legacy mode assumes 8-bit IQ; use --bits 16 for 16-bit streams.\n"
            << "Use --help or -h to print controls and protocol parameter details.\n";
  for (const std::string &line : usageHelpLines())
  {
    std::cout << line << '\n';
  }
}

int main(int argc, char **argv)
{
  for (int i = 1; i < argc; ++i)
  {
    if (std::strcmp(argv[i], "--help") == 0 ||
        std::strcmp(argv[i], "-h") == 0)
    {
      printUsage(argv[0]);
      return 0;
    }
  }

  try
  {
    const ProgramOptions options = parseProgramOptions(argc, argv);
    SocketHandle socket = connectToServer(options.host, options.port);
    std::vector<std::uint8_t> iqPrefix;
    const ServerInfo info =
        readServerInfo(socket.get(), iqPrefix, options.legacySampleFormat);
    if (info.extended && options.sampleFormatSpecified)
    {
      throw std::invalid_argument(
          "--bits is for RTL legacy mode; extended IQ format comes from RSP0");
    }
    AudioSampleQueue audioSamples;
    AmDemodulator amDemodulator(audioSamples, kDefaultSampleRateHz);
    AudioOutput audioOutput(audioSamples);
    SpectrumBuffer spectrum(info.sampleFormat);
    if (!iqPrefix.empty())
    {
      spectrum.consume(iqPrefix.data(), iqPrefix.size(), amDemodulator);
    }
    std::atomic<bool> running{true};
    std::mutex errorMutex;
    std::string streamError;
    CommandTransport commands(socket.get(), info.framedFeedback);
    SystemGainState systemGain;
    StreamWorker receiver(socket.get(), spectrum, amDemodulator, running,
                          errorMutex, streamError, info, commands, systemGain);
    commands.requestFramedMode();
    commands.waitForModeReady();

    RequestedState state;
    std::string message =
        info.framedFeedback
            ? "Framed mode ready; startup defaults will be acknowledged"
        : info.extended
            ? "Startup defaults requested; commands are not acknowledged"
            : "Startup defaults requested in RTL legacy mode; no acknowledgements";
    applyStartupDefaults(commands, info, state, message);
    if (state.sampleRateHz)
    {
      amDemodulator.setInputRate(*state.sampleRateHz);
    }
    std::uint32_t tuneStepHz = 1000;
    bool amAudioEnabled = false;
    std::array<double, kFftSize> averaged{};
    bool hasAverage = false;
    {
      NcursesSession terminal;
      bool quit = false;
      while (!quit && !gExitRequested)
      {
        if (!running.load())
        {
          {
            std::lock_guard<std::mutex> lock(errorMutex);
            message = streamError.empty() ? "Stream stopped" : streamError;
          }
          message += "  Press any key to exit";
          drawUi(options.host, options.port, info, state, spectrum,
                 systemGain.get(), message, false, amAudioEnabled, tuneStepHz,
                 averaged, hasAverage);
          ::timeout(-1);
          ::getch();
          break;
        }
        drawUi(options.host, options.port, info, state, spectrum,
               systemGain.get(), message, true, amAudioEnabled, tuneStepHz,
               averaged, hasAverage);

        const int key = ::getch();
        if (key == ERR)
        {
          continue;
        }
        if (key == 'q' || key == 'Q')
        {
          quit = true;
          continue;
        }
        if (key == '+')
        {
          tuneStepHz = std::min<std::uint32_t>(tuneStepHz * 10U, 100000000U);
          message = "Tune step increased";
          continue;
        }
        if (key == '-')
        {
          tuneStepHz = std::max<std::uint32_t>(tuneStepHz / 10U, 1U);
          message = "Tune step decreased";
          continue;
        }
        if (key == KEY_LEFT || key == KEY_RIGHT)
        {
          if (!state.frequencyHz)
          {
            message = "Request a frequency before using tune arrows";
            continue;
          }
          const std::int64_t direction = key == KEY_RIGHT ? 1 : -1;
          const std::int64_t adjusted =
              static_cast<std::int64_t>(*state.frequencyHz) +
              direction * tuneStepHz;
          const std::uint32_t minimum = info.model == "RSP1" ? 10000U : 1000U;
          if (adjusted < minimum || adjusted > kMaxFrequencyHz)
          {
            message = "Frequency is outside supported range";
            continue;
          }
          if (state.antenna && *state.antenna == 2 &&
              info.thirdAntennaFrequencyLimitHz > 0 &&
              adjusted >= info.thirdAntennaFrequencyLimitHz)
          {
            message = "Frequency is outside the selected third antenna's range";
            continue;
          }
          if (state.hdrEnabled && *state.hdrEnabled &&
              (adjusted < 1000 || adjusted >= 2000000))
          {
            message = "Disable HDR before tuning outside 1 kHz to below 2 MHz";
            continue;
          }
          try
          {
            const auto acknowledgement = commands.sendCommand(
                kSetFrequency, static_cast<std::uint32_t>(adjusted));
            requireApplied(acknowledgement);
            recordRequestedState(state, kSetFrequency,
                                 static_cast<std::uint32_t>(adjusted));
            reportSent(message, kSetFrequency,
                       static_cast<std::uint32_t>(adjusted), acknowledgement);
          }
          catch (const std::exception &error)
          {
            message = error.what();
          }
          continue;
        }
        if (key == KEY_RESIZE)
        {
          continue;
        }
        if (key == 'm' || key == 'M')
        {
          try
          {
            if (amAudioEnabled)
            {
              amDemodulator.setEnabled(false);
              amAudioEnabled = false;
              audioOutput.stop();
              message = "AM audio muted";
            }
            else
            {
              audioOutput.start();
              amDemodulator.setEnabled(true);
              amAudioEnabled = true;
              message = "AM audio enabled (envelope detector, mono 48 kHz)";
            }
          }
          catch (const std::exception &error)
          {
            amDemodulator.setEnabled(false);
            amAudioEnabled = false;
            message = error.what();
          }
          continue;
        }
        try
        {
          handleCommand(key, commands, info, state, message);
          if (state.sampleRateHz)
          {
            amDemodulator.setInputRate(*state.sampleRateHz);
          }
        }
        catch (const std::exception &error)
        {
          message = error.what();
        }
      }
    }

    amDemodulator.setEnabled(false);
    audioOutput.stop();
    return 0;
  }
  catch (const std::exception &error)
  {
    std::cerr << "TUI tuner failed: " << error.what() << '\n';
    return 1;
  }
}
