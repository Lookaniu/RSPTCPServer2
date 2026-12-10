#ifndef COMMAND_HANDLER_H
#define COMMAND_HANDLER_H

#include "rsp_receiver.h"

#include <array>
#include <cstddef>
#include <cstdint>

enum class CommandStatus : std::uint8_t
{
  Applied = 0,
  Rejected = 1,
  Failed = 2
};

enum class CommandResultCode : std::uint32_t
{
  None = 0,
  UnknownCommand = 1,
  Unsupported = 2,
  InvalidParameter = 3,
  ReceiverInactive = 4,
  HardwareError = 5,
  UpdateTimeout = 6,
  InternalError = 7
};

struct CommandResult
{
  CommandStatus status = CommandStatus::Applied;
  CommandResultCode code = CommandResultCode::None;
  std::uint32_t detail = 0;
};

class CommandHandler
{
public:
  CommandHandler(RSPReceiver &receiver, const RspReceiverConfig &config,
                 bool extendedMode);

  void process(const std::uint8_t *data, std::size_t length);
  CommandResult execute(std::uint8_t command, std::uint32_t parameter);

private:
  void dispatch(std::uint8_t command, std::uint32_t parameter);

  RSPReceiver &mReceiver;
  RspReceiverConfig mConfig;
  bool mExtendedMode;
  std::array<std::uint8_t, 5> mCommandBuffer{};
  std::size_t mBufferedBytes = 0;
};

#endif
