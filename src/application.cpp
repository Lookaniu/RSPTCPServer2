#include "application.h"
#include "logger.h"

#include <cstdio>
#include <cstring>

extern "C" int rsp_tcp_server_run(int argc, char **argv);

Application::Application(int argc, char **argv)
    : argc_(argc), argv_(argv)
{
}

int Application::run() const
{
  const char *log_file = "rsptcpsrv2.log";
  bool verbose = false;

  for (int i = 1; i < argc_; ++i)
  {
    if (std::strcmp(argv_[i], "-l") == 0)
    {
      if (i + 1 >= argc_)
      {
        std::fprintf(stderr, "Missing path after -l\n");
        return 1;
      }
      log_file = argv_[++i];
    }
    else if (std::strcmp(argv_[i], "-v") == 0)
    {
      verbose = true;
    }
  }

  if (Logger::instance().initialize(log_file, verbose) != 0)
  {
    return 1;
  }

  const int result = rsp_tcp_server_run(argc_, argv_);
  Logger::instance().shutdown();
  return result;
}
