#include "network_server.h"
#include "logger.h"

#include <cerrno>
#include <exception>
#include <cstdio>
#include <cstring>
#include <poll.h>
#include <unistd.h>

namespace
{
  void closeSocket(int socket)
  {
    if (socket >= 0)
    {
      ::shutdown(socket, SHUT_RDWR);
      ::close(socket);
    }
  }
}

NetworkServer::NetworkServer()
    : mAddress("127.0.0.1"), mPort(1234), mListenSocket(-1),
      mRunning(false)
{
}

NetworkServer::NetworkServer(const std::string &address, int port,
                             ClientHandler clientHandler)
    : mAddress(address), mPort(port),
      mClientHandler(std::move(clientHandler)), mListenSocket(-1),
      mRunning(false)
{
}

NetworkServer::~NetworkServer()
{
  stop();
}

void NetworkServer::run(const std::function<bool()> &shutdownRequested)
{
  if (shutdownRequested && shutdownRequested())
  {
    return;
  }
  if (mRunning.exchange(true))
  {
    return;
  }

  if (mPort < 1 || mPort > 65535)
  {
    mRunning.store(false);
    logerr("[SYS] Invalid listen port: %d", mPort);
    return;
  }

  const int listenSocket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listenSocket < 0)
  {
    mRunning.store(false);
    logerr("[SYS] Cannot create listen socket: %s",
          std::strerror(errno));
    return;
  }
  mListenSocket = listenSocket;

  int reuseAddress = 1;
  if (::setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR,
                   &reuseAddress, sizeof(reuseAddress)) < 0)
  {
    logerr("[SYS] Cannot set SO_REUSEADDR: %s",
          std::strerror(errno));
    closeSocket(listenSocket);
    mListenSocket = -1;
    mRunning.store(false);
    return;
  }

  sockaddr_in listenAddress{};
  listenAddress.sin_family = AF_INET;
  listenAddress.sin_port = htons(static_cast<std::uint16_t>(mPort));
  if (::inet_pton(AF_INET, mAddress.c_str(), &listenAddress.sin_addr) != 1)
  {
    logerr("[SYS] Invalid listen address: %s", mAddress.c_str());
    closeSocket(listenSocket);
    mListenSocket = -1;
    mRunning.store(false);
    return;
  }

  if (::bind(listenSocket,
             reinterpret_cast<const sockaddr *>(&listenAddress),
             sizeof(listenAddress)) < 0)
  {
    logerr("[SYS] Cannot bind %s:%d: %s",
           mAddress.c_str(), mPort, std::strerror(errno));
    closeSocket(listenSocket);
    mListenSocket = -1;
    mRunning.store(false);
    return;
  }

  if (::listen(listenSocket, 1) < 0)
  {
    logerr("[SYS] Cannot listen on %s:%d: %s",
           mAddress.c_str(), mPort, std::strerror(errno));
    closeSocket(listenSocket);
    mListenSocket = -1;
    mRunning.store(false);
    return;
  }

  loginfo("[SYS] Waiting for clients on %s:%d",
          mAddress.c_str(), mPort);
  loginfo("[SYS] Press CTRL-C to stop the server");

  while (mRunning.load() &&
         !(shutdownRequested && shutdownRequested()))
  {
    pollfd readPoll{};
    readPoll.fd = listenSocket;
    readPoll.events = POLLIN;

    const int pollResult = ::poll(&readPoll, 1, 250);
    if (pollResult < 0)
    {
      if (errno == EINTR)
      {
        continue;
      }
      logerr("[SYS] Listen socket poll failed: %s",
             std::strerror(errno));
      break;
    }
    if (pollResult == 0 || !(readPoll.revents & POLLIN))
    {
      continue;
    }
    if (shutdownRequested && shutdownRequested())
    {
      break;
    }

    sockaddr_in clientAddress{};
    socklen_t clientAddressLength = sizeof(clientAddress);
    const int clientSocket =
        ::accept(listenSocket,
                 reinterpret_cast<sockaddr *>(&clientAddress),
                 &clientAddressLength);
    if (clientSocket < 0)
    {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
      {
        continue;
      }
      logerr("[SYS] Accept failed: %s", std::strerror(errno));
      break;
    }

    if (shutdownRequested && shutdownRequested())
    {
      closeSocket(clientSocket);
      break;
    }

    char clientAddressText[INET_ADDRSTRLEN]{};
    ::inet_ntop(AF_INET, &clientAddress.sin_addr,
                clientAddressText, sizeof(clientAddressText));
    loginfo("[SYS] Client accepted: %s:%u",
            clientAddressText, ntohs(clientAddress.sin_port));

    if (mClientHandler)
    {
      try
      {
        mClientHandler(clientSocket);
      }
      catch (const std::exception &error)
      {
        logerr("[SYS] Client handler failed: %s", error.what());
      }
      catch (...)
      {
        logerr("[SYS] Client handler failed with unknown error");
      }
    }

    closeSocket(clientSocket);
  }

  closeSocket(listenSocket);
  mListenSocket = -1;
  mRunning.store(false);
}

void NetworkServer::stop()
{
  if (!mRunning.exchange(false))
  {
    closeSocket(mListenSocket);
    mListenSocket = -1;
    return;
  }

  const int listenSocket = mListenSocket;
  mListenSocket = -1;
  closeSocket(listenSocket);
}
