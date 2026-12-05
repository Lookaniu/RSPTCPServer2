#include "logger.h"

#include <cstdarg>
#include <cstdio>
#include <memory>
#include <vector>

#include <spdlog/logger.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

namespace
{
spdlog::level::level_enum to_spdlog_level(rsp_tcp_log_level_t level)
{
  switch (level)
  {
  case RSP_TCP_LOG_DEBUG:
    return spdlog::level::debug;
  case RSP_TCP_LOG_INFO:
    return spdlog::level::info;
  case RSP_TCP_LOG_WARNING:
    return spdlog::level::warn;
  case RSP_TCP_LOG_ERROR:
    return spdlog::level::err;
  }

  return spdlog::level::critical;
}
}

Logger &Logger::instance()
{
  static Logger instance;
  return instance;
}

Logger::~Logger()
{
  shutdown();
}

int Logger::initialize(const char *log_file, bool verbose)
{
  try
  {
    std::vector<spdlog::sink_ptr> sinks;
    sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
    sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
        log_file, 5 * 1024 * 1024, 3));

    logger_ = std::make_shared<spdlog::logger>("rsptcpsrv2", sinks.begin(),
                                               sinks.end());
    logger_->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
    logger_->set_level(verbose ? spdlog::level::debug : spdlog::level::info);
    logger_->flush_on(spdlog::level::info);
    return 0;
  }
  catch (const spdlog::spdlog_ex &error)
  {
    std::fprintf(stderr, "Failed to initialize logger: %s\n", error.what());
    return -1;
  }
}

void Logger::shutdown()
{
  if (logger_)
  {
    logger_->flush();
    logger_.reset();
  }
}

void Logger::logf(rsp_tcp_log_level_t level, const char *format, va_list args)
{
  if (!logger_)
  {
    std::fputs("Logger is not initialized\n", stderr);
    return;
  }

  va_list args_copy;
  va_copy(args_copy, args);
  const int length = std::vsnprintf(nullptr, 0, format, args_copy);
  va_end(args_copy);

  if (length < 0)
  {
    logger_->error("Unable to format log message");
    return;
  }

  std::vector<char> message(static_cast<size_t>(length) + 1);
  std::vsnprintf(message.data(), message.size(), format, args);

  logger_->log(to_spdlog_level(level), "{}", message.data());
}

extern "C" int rsp_tcp_logger_init(const char *log_file, int verbose)
{
  return Logger::instance().initialize(log_file, verbose != 0);
}

extern "C" void rsp_tcp_logger_shutdown(void)
{
  Logger::instance().shutdown();
}

extern "C" void rsp_tcp_logf(rsp_tcp_log_level_t level, const char *format, ...)
{
  va_list args;
  va_start(args, format);
  Logger::instance().logf(level, format, args);
  va_end(args);
}
