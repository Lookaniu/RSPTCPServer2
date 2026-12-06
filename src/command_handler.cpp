#include "command_handler.h"

#include "logger.h"
#include "rsp_tcp_api.h"

#include <arpa/inet.h>
#include <algorithm>
#include <cstring>
#include <exception>
#include <stdexcept>

namespace
{
  constexpr std::uint32_t kGainIndexCount = 29;

  std::int32_t signedParameter(std::uint32_t parameter)
  {
    std::int32_t value;
    std::memcpy(&value, &parameter, sizeof(value));
    return value;
  }

  bool booleanParameter(std::uint32_t parameter)
  {
    if (parameter > 1)
    {
      throw std::invalid_argument("Boolean command parameter must be 0 or 1");
    }
    return parameter != 0;
  }

  std::uint32_t gainIndexFromGain(std::uint32_t gain)
  {
    const std::uint64_t scaledGain =
        std::min<std::uint64_t>((9ULL + gain) / 5ULL, 100ULL);
    return static_cast<std::uint32_t>(
        ((kGainIndexCount - 1) * scaledGain) / 100ULL);
  }
}

CommandHandler::CommandHandler(RSPReceiver &receiver,
                               const RspReceiverConfig &config,
                               bool extendedMode)
    : mReceiver(receiver), mConfig(config), mExtendedMode(extendedMode)
{
}

void CommandHandler::process(const std::uint8_t *data, std::size_t length)
{
  for (std::size_t i = 0; i < length; ++i)
  {
    mCommandBuffer[mBufferedBytes++] = data[i];
    if (mBufferedBytes != mCommandBuffer.size())
    {
      continue;
    }

    std::uint32_t networkParameter;
    std::memcpy(&networkParameter, mCommandBuffer.data() + 1,
                sizeof(networkParameter));
    const std::uint32_t parameter = ntohl(networkParameter);
    const std::uint8_t command = mCommandBuffer[0];
    mBufferedBytes = 0;

    try
    {
      dispatch(command, parameter);
    }
    catch (const std::exception &error)
    {
      logerr("[IN] Command 0x%02x failed: %s",
             static_cast<unsigned int>(command), error.what());
    }
  }
}

void CommandHandler::dispatch(std::uint8_t command, std::uint32_t parameter)
{
  switch (command)
  {
  case 0x01:
    mReceiver.setFrequency(parameter);
    mConfig.frequencyHz = parameter;
    loginfo("[IN] Set frequency: %u", static_cast<unsigned int>(parameter));
    return;
  case 0x02:
    mReceiver.setSampleRate(parameter);
    mConfig.sampleRateHz = parameter;
    loginfo("[IN] Set sample rate: %u", static_cast<unsigned int>(parameter));
    return;
  case 0x03:
  {
    RspGainSettings gain = mConfig.gain;
    gain.agcEnabled = !booleanParameter(parameter);
    mReceiver.setGain(gain);
    mConfig.gain = gain;
    loginfo("[IN] Set tuner gain mode: %u",
            static_cast<unsigned int>(parameter));
    return;
  }
  case 0x04:
  {
    const std::uint32_t index = gainIndexFromGain(parameter);
    mConfig.gain = mReceiver.setGainIndex(index);
    loginfo("[IN] Set tuner gain: %u (index %u)",
            static_cast<unsigned int>(parameter),
            static_cast<unsigned int>(index));
    return;
  }
  case 0x05:
  {
    const std::int32_t ppm = signedParameter(parameter);
    mReceiver.setFrequencyCorrection(ppm);
    loginfo("[IN] Set frequency correction: %d", static_cast<int>(ppm));
    return;
  }
  case 0x06:
    loginfo("[IN] IF stage command ignored");
    return;
  case 0x07:
  case 0x08:
  case 0x09:
  case 0x0a:
  case 0x0b:
  case 0x0c:
    loginfo("[IN] Unsupported RTL-TCP command 0x%02x ignored",
            static_cast<unsigned int>(command));
    return;
  case 0x0d:
    if (parameter >= kGainIndexCount)
    {
      throw std::invalid_argument("Gain index is outside the supported range");
    }
    mConfig.gain = mReceiver.setGainIndex(parameter);
    loginfo("[IN] Set tuner gain index: %u",
            static_cast<unsigned int>(parameter));
    return;
  case 0x0e:
  {
    const bool enabled = booleanParameter(parameter);
    mReceiver.setBiasT(enabled);
    mConfig.biasTEnabled = enabled;
    loginfo("[IN] Set Bias-T: %u", static_cast<unsigned int>(parameter));
    return;
  }
  default:
    break;
  }

  if (command < RSP_TCP_COMMAND_BASE)
  {
    logerr("[IN] Unknown RTL-TCP command: 0x%02x",
           static_cast<unsigned int>(command));
    return;
  }
  if (!mExtendedMode)
  {
    loginfo("[IN] Extended command 0x%02x ignored outside extended mode",
            static_cast<unsigned int>(command));
    return;
  }

  switch (command)
  {
  case RSP_TCP_COMMAND_SET_ANTENNA:
  {
    RspAntennaPort antenna;
    switch (parameter)
    {
    case RSP_TCP_ANTENNA_INPUT_A:
      antenna = RspAntennaPort::A;
      break;
    case RSP_TCP_ANTENNA_INPUT_B:
      antenna = RspAntennaPort::B;
      break;
    case RSP_TCP_ANTENNA_INPUT_HIZ:
      antenna = RspAntennaPort::HiZ;
      break;
    default:
      throw std::invalid_argument("Invalid antenna input");
    }
    mReceiver.setAntenna(antenna);
    mConfig.antenna = antenna;
    loginfo("[IN] Set antenna input: %u",
            static_cast<unsigned int>(parameter));
    return;
  }
  case RSP_TCP_COMMAND_SET_LNASTATE:
  {
    if (parameter > 255)
    {
      throw std::invalid_argument("LNA state is outside the supported range");
    }
    RspGainSettings gain = mConfig.gain;
    gain.lnaState = static_cast<int>(parameter);
    mReceiver.setGain(gain);
    mConfig.gain = gain;
    loginfo("[IN] Set LNA state: %u", static_cast<unsigned int>(parameter));
    return;
  }
  case RSP_TCP_COMMAND_SET_IF_GAIN_R:
  {
    if (mConfig.gain.agcEnabled)
    {
      loginfo("[IN] IF gain reduction ignored while AGC is enabled");
      return;
    }
    RspGainSettings gain = mConfig.gain;
    gain.ifGainReductionDb = signedParameter(parameter);
    mReceiver.setGain(gain);
    mConfig.gain = gain;
    loginfo("[IN] Set IF gain reduction: %d", gain.ifGainReductionDb);
    return;
  }
  case RSP_TCP_COMMAND_SET_AGC:
  {
    RspGainSettings gain = mConfig.gain;
    gain.agcEnabled = booleanParameter(parameter);
    mReceiver.setGain(gain);
    mConfig.gain = gain;
    loginfo("[IN] Set AGC: %u", static_cast<unsigned int>(parameter));
    return;
  }
  case RSP_TCP_COMMAND_SET_AGC_SETPOINT:
  {
    RspGainSettings gain = mConfig.gain;
    gain.agcSetPointDbfs = signedParameter(parameter);
    mReceiver.setGain(gain);
    mConfig.gain = gain;
    loginfo("[IN] Set AGC set point: %d", gain.agcSetPointDbfs);
    return;
  }
  case RSP_TCP_COMMAND_SET_NOTCH:
    mReceiver.setNotches(parameter);
    mConfig.notches = parameter;
    loginfo("[IN] Set notch filters: 0x%x",
            static_cast<unsigned int>(parameter));
    return;
  case RSP_TCP_COMMAND_SET_BIAST:
  {
    const bool enabled = booleanParameter(parameter);
    mReceiver.setBiasT(enabled);
    mConfig.biasTEnabled = enabled;
    loginfo("[IN] Set Bias-T: %u", static_cast<unsigned int>(parameter));
    return;
  }
  case RSP_TCP_COMMAND_SET_REFOUT:
    mReceiver.setReferenceOutput(booleanParameter(parameter));
    loginfo("[IN] Set reference output: %u",
            static_cast<unsigned int>(parameter));
    return;
  case RSP_TCP_COMMAND_SET_HDR:
    mReceiver.setHdrMode(booleanParameter(parameter));
    loginfo("[IN] Set HDR mode: %u", static_cast<unsigned int>(parameter));
    return;
  default:
    logerr("[IN] Unknown extended command: 0x%02x",
           static_cast<unsigned int>(command));
    return;
  }
}
