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

  class CommandFailure : public std::runtime_error
  {
  public:
    CommandFailure(CommandStatus status, CommandResultCode code,
                   const char *message)
        : std::runtime_error(message), mStatus(status), mCode(code)
    {
    }

    CommandStatus status() const { return mStatus; }
    CommandResultCode code() const { return mCode; }

  private:
    CommandStatus mStatus;
    CommandResultCode mCode;
  };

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

    execute(command, parameter);
  }
}

CommandResult CommandHandler::execute(std::uint8_t command,
                                      std::uint32_t parameter)
{
  try
  {
    dispatch(command, parameter);
    return {};
  }
  catch (const CommandFailure &error)
  {
    logerr("[IN] Command 0x%02x rejected: %s",
           static_cast<unsigned int>(command), error.what());
    return {error.status(), error.code(), 0};
  }
  catch (const std::invalid_argument &error)
  {
    logerr("[IN] Command 0x%02x rejected: %s",
           static_cast<unsigned int>(command), error.what());
    return {CommandStatus::Rejected, CommandResultCode::InvalidParameter, 0};
  }
  catch (const RSPApiError &error)
  {
    logerr("[IN] Command 0x%02x failed: %s",
           static_cast<unsigned int>(command), error.what());
    return {CommandStatus::Failed, CommandResultCode::HardwareError,
            static_cast<std::uint32_t>(error.code())};
  }
  catch (const std::exception &error)
  {
    logerr("[IN] Command 0x%02x failed: %s",
           static_cast<unsigned int>(command), error.what());
    return {CommandStatus::Failed, CommandResultCode::HardwareError, 0};
  }
  catch (...)
  {
    logerr("[IN] Command 0x%02x failed with an unknown exception",
           static_cast<unsigned int>(command));
    return {CommandStatus::Failed, CommandResultCode::InternalError, 0};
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
  case 0x07:
  case 0x08:
  case 0x09:
  case 0x0a:
  case 0x0b:
  case 0x0c:
    throw CommandFailure(CommandStatus::Rejected,
                         CommandResultCode::Unsupported,
                         "Unsupported RTL-TCP command");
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
    if ((mReceiver.deviceInfo().capabilities & RSP_CAPABILITY_BIAS_T) == 0)
    {
      throw CommandFailure(CommandStatus::Rejected,
                           CommandResultCode::Unsupported,
                           "Bias-T is not supported by this receiver");
    }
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
    throw CommandFailure(CommandStatus::Rejected,
                         CommandResultCode::UnknownCommand,
                         "Unknown RTL-TCP command");
  }
  if (!mExtendedMode)
  {
    throw CommandFailure(CommandStatus::Rejected,
                         CommandResultCode::Unsupported,
                         "Extended command outside extended mode");
  }

  switch (command)
  {
  case RSP_TCP_COMMAND_SET_ANTENNA:
  {
    const RspDeviceInfo deviceInfo = mReceiver.deviceInfo();
    if (parameter > RSP_TCP_ANTENNA_INPUT_HIZ)
    {
      throw std::invalid_argument("Invalid antenna input");
    }
    if (parameter >= deviceInfo.antennaInputCount)
    {
      throw CommandFailure(CommandStatus::Rejected,
                           CommandResultCode::Unsupported,
                           "Antenna input is not available on this receiver");
    }
    if (parameter == RSP_TCP_ANTENNA_INPUT_HIZ &&
        deviceInfo.thirdAntennaFreqLimitHz > 0 &&
        mConfig.frequencyHz >= static_cast<std::uint32_t>(
                                  deviceInfo.thirdAntennaFreqLimitHz))
    {
      throw std::invalid_argument(
          "Third antenna input is outside its supported frequency range");
    }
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
      throw std::invalid_argument(
          "IF gain reduction cannot be set while AGC is enabled");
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
  {
    constexpr std::uint32_t knownNotches =
        RSP_TCP_NOTCH_AM | RSP_TCP_NOTCH_BROADCAST | RSP_TCP_NOTCH_DAB |
        RSP_TCP_NOTCH_RF;
    if (parameter & ~knownNotches)
    {
      throw std::invalid_argument("Notch mask contains unknown bits");
    }
    const std::uint32_t capabilities = mReceiver.deviceInfo().capabilities;
    std::uint32_t supportedNotches = 0;
    if (capabilities & RSP_CAPABILITY_AM_NOTCH)
    {
      supportedNotches |= RSP_TCP_NOTCH_AM;
    }
    if (capabilities & RSP_CAPABILITY_BROADCAST_NOTCH)
    {
      supportedNotches |= RSP_TCP_NOTCH_BROADCAST;
    }
    if (capabilities & RSP_CAPABILITY_DAB_NOTCH)
    {
      supportedNotches |= RSP_TCP_NOTCH_DAB;
    }
    if (capabilities & RSP_CAPABILITY_RF_NOTCH)
    {
      supportedNotches |= RSP_TCP_NOTCH_RF;
    }
    if (parameter & ~supportedNotches)
    {
      throw CommandFailure(CommandStatus::Rejected,
                           CommandResultCode::Unsupported,
                           "Requested notch is not supported by this receiver");
    }
    mReceiver.setNotches(parameter);
    mConfig.notches = parameter;
    loginfo("[IN] Set notch filters: 0x%x",
            static_cast<unsigned int>(parameter));
    return;
  }
  case RSP_TCP_COMMAND_SET_BIAST:
  {
    if ((mReceiver.deviceInfo().capabilities & RSP_CAPABILITY_BIAS_T) == 0)
    {
      throw CommandFailure(CommandStatus::Rejected,
                           CommandResultCode::Unsupported,
                           "Bias-T is not supported by this receiver");
    }
    const bool enabled = booleanParameter(parameter);
    mReceiver.setBiasT(enabled);
    mConfig.biasTEnabled = enabled;
    loginfo("[IN] Set Bias-T: %u", static_cast<unsigned int>(parameter));
    return;
  }
  case RSP_TCP_COMMAND_SET_REFOUT:
    if ((mReceiver.deviceInfo().capabilities & RSP_CAPABILITY_REF_OUT) == 0)
    {
      throw CommandFailure(CommandStatus::Rejected,
                           CommandResultCode::Unsupported,
                           "Reference output is not supported by this receiver");
    }
    mReceiver.setReferenceOutput(booleanParameter(parameter));
    loginfo("[IN] Set reference output: %u",
            static_cast<unsigned int>(parameter));
    return;
  case RSP_TCP_COMMAND_SET_HDR:
  {
    const std::uint32_t hardwareVersion =
        mReceiver.deviceInfo().hardwareVersion;
    if (hardwareVersion != SDRPLAY_RSPdx_ID &&
        hardwareVersion != SDRPLAY_RSPdxR2_ID)
    {
      throw CommandFailure(CommandStatus::Rejected,
                           CommandResultCode::Unsupported,
                           "HDR mode is not supported by this receiver");
    }
    mReceiver.setHdrMode(booleanParameter(parameter));
    loginfo("[IN] Set HDR mode: %u", static_cast<unsigned int>(parameter));
    return;
  }
  default:
    throw CommandFailure(CommandStatus::Rejected,
                         CommandResultCode::UnknownCommand,
                         "Unknown extended command");
  }
}
