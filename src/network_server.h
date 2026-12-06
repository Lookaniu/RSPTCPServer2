#ifndef NETWORK_SERVER_H
#define NETWORK_SERVER_H

#include <atomic>
#include <arpa/inet.h>
#include <functional>
#include <netinet/in.h>
#include <sys/socket.h>
#include <string>
#include <cstdint>

class NetworkServer
{
public:
  using ClientHandler = std::function<void(int)>;

  NetworkServer();
  NetworkServer(const std::string &address, int port,
                ClientHandler clientHandler = {});
  ~NetworkServer();

  NetworkServer(const NetworkServer &) = delete;
  NetworkServer &operator=(const NetworkServer &) = delete;

  void run(const std::function<bool()> &shutdownRequested = {});
  void stop();

private:
  std::string mAddress;
  int mPort;
  ClientHandler mClientHandler;
  int mListenSocket;
  std::atomic<bool> mRunning;
};

#endif
