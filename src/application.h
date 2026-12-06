#ifndef APPLICATION_H
#define APPLICATION_H

#define SERVER_NAME "rsptcpsrv2"
#define SERVER_VERSION "0.0.4"

#include "rsp_receiver.h"

typedef struct SAppConfig {
  int device = 0;
  int bitDepth = 8;
  const char* ipAddr = "127.0.0.1";
  const char* logFile = "rsptcpsrv2.log";
  int port = 1234;
  bool verbose = false;
  bool extendedMode = false;
  bool useNetworkServer = false;
  bool useDummyReceiver = false;
} AppConfig;

class Application
{
public:
  Application(int argc, char **argv);
  int run();

private:
  void ParseArguments();
  void PrintUsage();
  bool ValidateConfig();

  double atofs(char *s);

  int mArgC;
  char **mArgV;

  AppConfig mAppConfig;
  RspReceiverConfig mRcvInitialConfig;

  bool mExitApp;
};

#endif
