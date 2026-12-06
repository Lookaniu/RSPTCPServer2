#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <memory>
#include <netdb.h>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace
{
  constexpr std::uint32_t kExpectedTunerType = 5;
  constexpr std::uint32_t kExpectedGainCount = 28;
  constexpr std::size_t kDongleInfoSize = 12;

  struct ControlCommand
  {
    std::uint8_t id;
    std::uint32_t parameter;
  };

  struct ClientOptions
  {
    std::string host = "127.0.0.1";
    unsigned long port = 1234;
    std::size_t dataBytes = 4096;
    unsigned long sampleBits = 8;
    unsigned long timeoutMs = 30000;
    std::vector<ControlCommand> commands;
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
    SocketHandle(SocketHandle &&other) noexcept : mSocket(other.mSocket)
    {
      other.mSocket = -1;
    }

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

  unsigned long parseNumber(const char *text, const char *name,
                            unsigned long minimum, unsigned long maximum)
  {
    if (!text || text[0] == '\0' || text[0] == '-')
    {
      throw std::invalid_argument(std::string("Invalid ") + name);
    }

    errno = 0;
    char *end = nullptr;
    const unsigned long value = std::strtoul(text, &end, 10);
    if (errno != 0 || !end || *end != '\0' ||
        value < minimum || value > maximum)
    {
      throw std::invalid_argument(std::string("Invalid ") + name);
    }
    return value;
  }

  std::uint32_t parseCommandParameter(const char *text)
  {
    if (!text || text[0] == '\0')
    {
      throw std::invalid_argument("Invalid command parameter");
    }

    errno = 0;
    char *end = nullptr;
    const long long value = std::strtoll(text, &end, 10);
    if (errno != 0 || !end || *end != '\0' ||
        value < static_cast<long long>(INT32_MIN) ||
        value > static_cast<long long>(UINT32_MAX))
    {
      throw std::invalid_argument(
          "Command parameter must fit a signed or unsigned 32-bit value");
    }
    return static_cast<std::uint32_t>(value);
  }

  ClientOptions parseOptions(int argc, char **argv)
  {
    ClientOptions options;
    int argument = 1;
    int positionalCount = 0;
    while (argument < argc &&
           std::strcmp(argv[argument], "--command") != 0)
    {
      switch (positionalCount)
      {
      case 0:
        options.host = argv[argument];
        if (options.host.empty())
        {
          throw std::invalid_argument("Host cannot be empty");
        }
        break;
      case 1:
        options.port = parseNumber(argv[argument], "port", 1, 65535);
        break;
      case 2:
        options.dataBytes = static_cast<std::size_t>(
            parseNumber(argv[argument], "data byte count", 2, 0xffffffffUL));
        break;
      case 3:
        options.sampleBits =
            parseNumber(argv[argument], "sample bit depth", 8, 16);
        if (options.sampleBits != 8 && options.sampleBits != 16)
        {
          throw std::invalid_argument("Sample bit depth must be 8 or 16");
        }
        break;
      case 4:
        options.timeoutMs = parseNumber(argv[argument], "timeout", 1, 3600000);
        break;
      default:
        throw std::invalid_argument(
            "Usage: rsptcp_test_client [host [port [bytes [sample-bits "
            "[timeout-ms]]]]] [--command id parameter]...");
      }
      ++argument;
      ++positionalCount;
    }

    while (argument < argc)
    {
      if (std::strcmp(argv[argument], "--command") != 0 ||
          argument + 2 >= argc)
      {
        throw std::invalid_argument(
            "Usage: rsptcp_test_client [host [port [bytes [sample-bits "
            "[timeout-ms]]]]] [--command id parameter]...");
      }
      const auto commandId = parseNumber(argv[argument + 1], "command ID",
                                         0, 255);
      const std::uint32_t parameter =
          parseCommandParameter(argv[argument + 2]);
      options.commands.push_back(
          {static_cast<std::uint8_t>(commandId), parameter});
      argument += 3;
    }

    const std::size_t bytesPerComplexSample = options.sampleBits == 8 ? 2 : 4;
    if (options.dataBytes % bytesPerComplexSample != 0)
    {
      throw std::invalid_argument(
          "Data byte count must contain complete I/Q sample pairs");
    }
    return options;
  }

  void sendAll(int socket, const void *data, std::size_t length)
  {
    const auto *bytes = static_cast<const std::uint8_t *>(data);
    std::size_t sent = 0;
    while (sent < length)
    {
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
          continue;
        }
        throw std::runtime_error(std::string("Socket send failed: ") +
                                 std::strerror(errno));
      }
      if (result == 0)
      {
        throw std::runtime_error("Server closed the connection while sending");
      }
      sent += static_cast<std::size_t>(result);
    }
  }

  void sendCommands(int socket, const std::vector<ControlCommand> &commands)
  {
    for (const ControlCommand &command : commands)
    {
      std::uint8_t frame[5];
      frame[0] = command.id;
      const std::uint32_t networkParameter = htonl(command.parameter);
      std::memcpy(frame + 1, &networkParameter, sizeof(networkParameter));
      sendAll(socket, frame, sizeof(frame));
      std::printf("Sent command 0x%02x parameter 0x%08x\n",
                  static_cast<unsigned int>(command.id),
                  static_cast<unsigned int>(command.parameter));
    }
    if (!commands.empty())
    {
      std::fflush(stdout);
    }
  }

  short waitForSocket(int socket, short events,
                      std::chrono::steady_clock::time_point deadline)
  {
    while (true)
    {
      const auto now = std::chrono::steady_clock::now();
      if (now >= deadline)
      {
        throw std::runtime_error("Timed out waiting for server data");
      }

      const auto remaining =
          std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
              .count();
      pollfd descriptor{};
      descriptor.fd = socket;
      descriptor.events = events;
      const int pollResult =
          ::poll(&descriptor, 1, static_cast<int>(remaining + 1));
      if (pollResult < 0)
      {
        if (errno == EINTR)
        {
          continue;
        }
        throw std::runtime_error(std::string("Socket poll failed: ") +
                                 std::strerror(errno));
      }
      if (pollResult == 0)
      {
        throw std::runtime_error("Timed out waiting for server data");
      }
      return descriptor.revents;
    }
  }

  SocketHandle connectToServer(const ClientOptions &options)
  {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *rawAddresses = nullptr;
    const std::string port = std::to_string(options.port);
    const int lookupResult =
        ::getaddrinfo(options.host.c_str(), port.c_str(), &hints, &rawAddresses);
    if (lookupResult != 0)
    {
      throw std::runtime_error(std::string("Cannot resolve host: ") +
                               ::gai_strerror(lookupResult));
    }
    std::unique_ptr<addrinfo, AddrInfoDeleter> addresses(rawAddresses);

    std::string lastError = "No IPv4 address was available";
    for (addrinfo *address = addresses.get(); address;
         address = address->ai_next)
    {
      const int socket =
          ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
      if (socket < 0)
      {
        lastError = std::string("Cannot create socket: ") +
                    std::strerror(errno);
        continue;
      }

      const int originalFlags = ::fcntl(socket, F_GETFL, 0);
      if (originalFlags < 0 ||
          ::fcntl(socket, F_SETFL, originalFlags | O_NONBLOCK) < 0)
      {
        lastError = std::string("Cannot configure socket: ") +
                    std::strerror(errno);
        ::close(socket);
        continue;
      }

      int connectResult =
          ::connect(socket, address->ai_addr, address->ai_addrlen);
      if (connectResult < 0 && errno == EINPROGRESS)
      {
        try
        {
          const auto deadline =
              std::chrono::steady_clock::now() +
              std::chrono::milliseconds(options.timeoutMs);
          const short events = waitForSocket(socket, POLLOUT, deadline);
          int socketError = 0;
          socklen_t errorLength = sizeof(socketError);
          if ((events & (POLLERR | POLLHUP | POLLNVAL)) ||
              ::getsockopt(socket, SOL_SOCKET, SO_ERROR, &socketError,
                           &errorLength) < 0 ||
              socketError != 0)
          {
            if (socketError != 0)
            {
              errno = socketError;
            }
            throw std::runtime_error(std::string("Cannot connect: ") +
                                     std::strerror(errno));
          }
          connectResult = 0;
        }
        catch (const std::exception &error)
        {
          lastError = error.what();
          ::close(socket);
          continue;
        }
      }
      else if (connectResult < 0)
      {
        lastError = std::string("Cannot connect: ") + std::strerror(errno);
        ::close(socket);
        continue;
      }

      if (::fcntl(socket, F_SETFL, originalFlags) < 0)
      {
        lastError = std::string("Cannot restore socket mode: ") +
                    std::strerror(errno);
        ::close(socket);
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
      return SocketHandle(socket);
    }
    throw std::runtime_error(lastError);
  }

  void receiveExact(int socket, std::uint8_t *destination, std::size_t length,
                    std::chrono::steady_clock::time_point deadline)
  {
    std::size_t receivedTotal = 0;
    while (receivedTotal < length)
    {
      const short events = waitForSocket(socket, POLLIN, deadline);
      if (!(events & POLLIN))
      {
        if (events & (POLLHUP | POLLERR | POLLNVAL))
        {
          throw std::runtime_error("Server closed the connection");
        }
        continue;
      }

      const ssize_t received =
          ::recv(socket, destination + receivedTotal, length - receivedTotal, 0);
      if (received == 0)
      {
        throw std::runtime_error("Server closed the connection");
      }
      if (received < 0)
      {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
        {
          continue;
        }
        throw std::runtime_error(std::string("Socket receive failed: ") +
                                 std::strerror(errno));
      }
      receivedTotal += static_cast<std::size_t>(received);
    }
  }

  void validateDongleInfo(const std::uint8_t *header)
  {
    if (std::memcmp(header, "RTL0", 4) != 0)
    {
      throw std::runtime_error("Invalid server protocol header (expected RTL0)");
    }

    std::uint32_t tunerTypeNetwork;
    std::uint32_t gainCountNetwork;
    std::memcpy(&tunerTypeNetwork, header + 4, sizeof(tunerTypeNetwork));
    std::memcpy(&gainCountNetwork, header + 8, sizeof(gainCountNetwork));
    const std::uint32_t tunerType = ntohl(tunerTypeNetwork);
    const std::uint32_t gainCount = ntohl(gainCountNetwork);
    if (tunerType != kExpectedTunerType || gainCount != kExpectedGainCount)
    {
      throw std::runtime_error(
          "Unexpected RTL-TCP tuner metadata (expected R820T and 28 gain steps)");
    }
  }

  std::uint64_t checksumData(int socket, std::size_t length,
                             unsigned long timeoutMs)
  {
    constexpr std::uint64_t offsetBasis = 14695981039346656037ULL;
    constexpr std::uint64_t prime = 1099511628211ULL;
    constexpr std::size_t chunkSize = 4096;
    std::uint8_t buffer[chunkSize];
    std::uint64_t checksum = offsetBasis;
    std::size_t remaining = length;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeoutMs);

    while (remaining > 0)
    {
      const std::size_t chunk = remaining < chunkSize ? remaining : chunkSize;
      receiveExact(socket, buffer, chunk, deadline);
      for (std::size_t i = 0; i < chunk; ++i)
      {
        checksum = (checksum ^ buffer[i]) * prime;
      }
      remaining -= chunk;
    }
    return checksum;
  }
}

int main(int argc, char **argv)
{
  try
  {
    const ClientOptions options = parseOptions(argc, argv);
    SocketHandle socket = connectToServer(options);

    std::uint8_t header[kDongleInfoSize];
    const auto headerDeadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(options.timeoutMs);
    receiveExact(socket.get(), header, sizeof(header), headerDeadline);
    validateDongleInfo(header);

    sendCommands(socket.get(), options.commands);

    std::printf("RTL-TCP header validated; waiting for %zu I/Q data bytes...\n",
                options.dataBytes);
    std::fflush(stdout);
    const std::uint64_t checksum =
        checksumData(socket.get(), options.dataBytes, options.timeoutMs);
    const std::size_t samples =
        options.dataBytes / (options.sampleBits == 8 ? 2 : 4);

    std::printf("Protocol OK: RTL0, tuner R820T, 28 gain steps\n");
    std::printf("Received %zu bytes (%zu %lu-bit I/Q samples)\n",
                options.dataBytes, samples, options.sampleBits);
    std::printf("FNV-1a checksum: %016llx\n",
                static_cast<unsigned long long>(checksum));
    std::printf("Test complete; disconnecting from server.\n");
    return 0;
  }
  catch (const std::exception &error)
  {
    std::fprintf(stderr, "Client test failed: %s\n", error.what());
    return 1;
  }
}
