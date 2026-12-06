#ifndef RSP_TCP_LOGGER_H
#define RSP_TCP_LOGGER_H

typedef enum
{
  RSP_TCP_LOG_DEBUG,
  RSP_TCP_LOG_INFO,
  RSP_TCP_LOG_WARNING,
  RSP_TCP_LOG_ERROR
} rsp_tcp_log_level_t;

#ifdef __cplusplus
#include <memory>
#include <stdarg.h>

namespace spdlog
{
class logger;
}

class Logger
{
public:
  static Logger &instance();
  ~Logger();

  int initialize(const char *log_file, bool verbose);
  void shutdown();
  void logf(rsp_tcp_log_level_t level, const char *format, va_list args);

  Logger(const Logger &) = delete;
  Logger &operator=(const Logger &) = delete;

private:
  Logger() = default;
  std::shared_ptr<spdlog::logger> logger_;
};

extern "C"
{
int rsp_tcp_logger_init(const char *log_file, int verbose);
void rsp_tcp_logger_shutdown(void);
void rsp_tcp_logf(rsp_tcp_log_level_t level, const char *format, ...);
}

#define loginfo(...) rsp_tcp_logf(RSP_TCP_LOG_INFO, __VA_ARGS__)
#define logerr(...) rsp_tcp_logf(RSP_TCP_LOG_ERROR, __VA_ARGS__)
#else
int rsp_tcp_logger_init(const char *log_file, int verbose);
void rsp_tcp_logger_shutdown(void);
void rsp_tcp_logf(rsp_tcp_log_level_t level, const char *format, ...);
#endif

#define loginfo(...) rsp_tcp_logf(RSP_TCP_LOG_INFO, __VA_ARGS__)
#define logerr(...) rsp_tcp_logf(RSP_TCP_LOG_ERROR, __VA_ARGS__)

#endif
