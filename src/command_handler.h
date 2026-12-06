#ifndef COMMAND_HANDLER_H
#define COMMAND_HANDLER_H

#include "rsp_receiver.h"

#include <array>
#include <cstddef>
#include <cstdint>

class CommandHandler
{
public:
  CommandHandler(RSPReceiver &receiver, const RspReceiverConfig &config,
                 bool extendedMode);

  void process(const std::uint8_t *data, std::size_t length);

private:
  void dispatch(std::uint8_t command, std::uint32_t parameter);

  RSPReceiver &mReceiver;
  RspReceiverConfig mConfig;
  bool mExtendedMode;
  std::array<std::uint8_t, 5> mCommandBuffer{};
  std::size_t mBufferedBytes = 0;
};

#endif
