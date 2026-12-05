# RSP TCP Server Network Protocol

RSP TCP Server implements a TCP server compatible with the `rtl_tcp` command
and IQ streaming convention, with an optional RSP-specific capability
handshake and command set.

This document describes the protocol implemented by
[`src/rsp_tcp.c`](../src/rsp_tcp.c),
[`src/rsp_tcp_api.h`](../src/rsp_tcp_api.h),
and the behavior of the upstream
[rtl_tcp implementation](https://raw.githubusercontent.com/osmocom/rtl-sdr/master/src/rtl_tcp.c).

## 1. Transport and session lifecycle

- **Transport:** TCP stream.
- **Default address:** `127.0.0.1`.
- **Default port:** `1234`.
- **Connections:** One client at a time.
- **Byte order:** Multibyte control parameters are network byte order, big
  endian.
- **Handshake:** The server sends device information immediately after a client
  connects. IQ data then starts, while control commands are received
  concurrently.
- **Termination:** Closing the control TCP connection stops the session and
  receiver workers. A socket send/receive error or process shutdown has the
  same practical effect.
- **No acknowledgements:** Except for the initial handshake, the server does
  not send command acknowledgements or status replies.

The client must not assume that TCP preserves message boundaries. It must
handle partial writes or reads and read exactly the requested number of bytes
for each structure or command.

## 2. RTL-compatible dongle information

Immediately after accepting a client, the server sends this 12-byte structure:

```text
Offset  Size  Description
0       4     ASCII "RTL0"
4       4     Tuner type, unsigned 32-bit big endian
8       4     Tuner gain count, unsigned 32-bit big endian
```

C layout:

```c
struct {
    char magic[4];
    uint32_t tuner_type;
    uint32_t tuner_gain_count;
} __attribute__((packed));
```

The server sends:

| Field | Value |
|---|---|
| `magic` | `RTL0` |
| `tuner_type` | `5` (`R820T`) for compatibility |
| `tuner_gain_count` | `28` |

The gain count is derived from `GAIN_STEPS - 1`, where `GAIN_STEPS` is 29.
Valid gain indexes are therefore `0` through `28`.

This handshake is intentionally modeled on upstream `rtl_tcp`.

## 3. RSP extended capability handshake

If `-E` is enabled and the hardware model is recognized, the server sends an
additional packed RSP capability structure immediately after the RTL dongle
structure.

The wire structure is 45 bytes on platforms where `unsigned int` is 32 bits:

```text
Offset  Size  Field
0       4     magic
4       4     version
8       4     capabilities
12      4     reserved
16      4     hardware_version
20      4     sample_format
24      1     antenna_input_count
25      13    third_antenna_name, zero-padded
38      4     third_antenna_freq_limit
42      1     tuner_count
43      1     ifgr_min
44      1     ifgr_max
```

The C definition is
[`rsp_extended_capabilities_t`](../src/rsp_tcp_api.h).

Multibyte integer fields are transmitted in network byte order. The RSP
handshake fields are:

| Field | Meaning |
|---|---|
| `magic` | ASCII `"RSP0"` |
| `version` | Currently `0x00000001` |
| `capabilities` | Bitmap of supported RSP features |
| `reserved` | Reserved; currently zero |
| `hardware_version` | SDRPlay hardware API version |
| `sample_format` | `1` for unsigned 8-bit IQ or `2` for signed 16-bit IQ |
| `antenna_input_count` | Number of antenna inputs |
| `third_antenna_name` | Display name for the third antenna, if any |
| `third_antenna_freq_limit` | Frequency limit for the third antenna |
| `tuner_count` | Number of tuners |
| `ifgr_min` | Minimum IF gain reduction |
| `ifgr_max` | Maximum IF gain reduction |

The capability bitmap values are:

| Bit | Constant | Meaning |
|---:|---|---|
| `1 << 0` | `RSP_CAPABILITY_BIAS_T` | Bias-T control |
| `1 << 1` | `RSP_CAPABILITY_REF_OUT` | Reference-clock output |
| `1 << 2` | `RSP_CAPABILITY_REF_IN` | Reference-clock input |
| `1 << 3` | `RSP_CAPABILITY_BROADCAST_NOTCH` | Broadcast/notch filter |
| `1 << 4` | `RSP_CAPABILITY_DAB_NOTCH` | DAB notch filter |
| `1 << 5` | `RSP_CAPABILITY_AM_NOTCH` | AM notch filter |
| `1 << 6` | `RSP_CAPABILITY_RF_NOTCH` | RF notch filter |
| `1 << 7` | `RSP_CAPABILITY_AGC` | AGC control |

The server disables extended mode automatically if the detected model is
unknown.

## 4. Command format

Commands are 5-byte packed records:

```text
Offset  Size  Description
0       1     Command opcode
1       4     Parameter, unsigned 32-bit big endian
```

C layout:

```c
struct {
    unsigned char cmd;
    unsigned int param;
} __attribute__((packed));
```

The parameter must be decoded with `ntohl()`. The client should not send
unaligned C structures; it should encode the opcode and 32-bit parameter
explicitly.

The command reader waits for exactly five bytes per command. It does not send
a command response.

## 5. RTL-compatible commands

These commands have the upstream `rtl_tcp` meanings, with RSP-specific mapping
where noted.

| Opcode | Name | Parameter |
|---:|---|---|
| `0x01` | Set frequency | Frequency in Hz |
| `0x02` | Set sample rate | Sample rate in Hz |
| `0x03` | Set gain mode | `0` = automatic, `1` = manual |
| `0x04` | Set gain | Gain in tenths of a dB |
| `0x05` | Set frequency correction | PPM signed integer |
| `0x06` | Set IF stage gain | 16-bit stage plus 16-bit signed gain |
| `0x07` | Set test mode | Ignored |
| `0x08` | Set AGC mode | Ignored |
| `0x09` | Set direct sampling | Ignored |
| `0x0A` | Set offset tuning | Ignored |
| `0x0B` | Set RTL crystal frequency | Ignored |
| `0x0C` | Set tuner crystal frequency | Ignored |
| `0x0D` | Set tuner gain by index | Index `0..28` |
| `0x0E` | Set Bias-T | `0` = disabled, `1` = enabled |

### Set frequency (`0x01`)

The parameter is a center frequency in Hz.

The server updates the RSP RF frequency and also recalculates the active gain
band. Supported bands are approximately:

| Frequency | Band |
|---|---|
| Below 60 MHz | AM; AM Hi-Z while Hi-Z is selected |
| 60 MHz to below 120 MHz | VHF |
| 120 MHz to below 250 MHz | Band 3 |
| 250 MHz to below 420 MHz | Band X |
| 420 MHz to below 1 GHz | Band 4/5 |
| 1 GHz through 2 GHz | L band |

### Set sample rate (`0x02`)

The parameter is the requested output sample rate. The server supports an
output range of:

```text
2,000,000 / 64 Hz through 10,000,000 Hz
```

The server uses RSP decimation for rates below 2 MHz. For rates of 2 MHz or
more, it chooses an appropriate RSP device sample rate and IF bandwidth.

The server does not provide a command reply if a requested sample rate is
invalid or unsupported.

### Set gain mode (`0x03`)

- `0` enables RSP automatic gain control.
- `1` disables RSP AGC and uses the current manual gain.

### Set gain (`0x04`)

The parameter follows the RTL gain convention: gain in tenths of a dB,
although this server converts it to one of 29 RSP gain-table indexes.

The implementation quantizes the value and clamps it to its gain-index range.

This differs from native RSP gain reduction: the server first maps the
RTL-style gain request to a gain index, then chooses the IF gain reduction and
LNA state for the active band.

### Set frequency correction (`0x05`)

The parameter is decoded as a signed PPM value and sent to the RSP API as the
device PPM correction.

### Set IF stage gain (`0x06`)

Upstream `rtl_tcp` sends:

```text
stage = parameter >> 16
gain  = (int16_t)(parameter & 0xffff)
```

RSP TCP Server currently recognizes the command but ignores it.

### Set gain by index (`0x0D`)

The parameter selects an RSP compatibility gain-table index:

```text
0      minimum/highest-available gain index
28     maximum table index
```

The actual IF gain reduction and LNA state depend on the detected RSP model
and current frequency band.

### Set Bias-T (`0x0E`)

`0` disables and `1` enables Bias-T where supported.

## 6. RSP extended commands

RSP commands use opcode `0x1F` and above. The complete 0x1F-based command set
is:

| Opcode | Decimal | Name | Parameter |
|---:|---:|---|---|
| `0x1F` | 31 | Set antenna | Antenna enum |
| `0x20` | 32 | Set LNA state | LNA state |
| `0x21` | 33 | Set IF gain reduction | Gain reduction in dB |
| `0x22` | 34 | Set AGC | `0` or `1` |
| `0x23` | 35 | Set AGC set point | Signed dBfs value |
| `0x24` | 36 | Set notch mask | Notch bitmap |
| `0x25` | 37 | Set Bias-T | `0` or `1` |
| `0x26` | 38 | Set reference-clock output | `0` or `1` |
| `0x27` | 39 | Set HDR mode | `0` or `1` |

Extended commands are processed only when:

1. extended mode is enabled with `-E`, and
2. the hardware model is recognized.

Unknown or unsupported extended commands have no effect.

### Set antenna (`0x1F`)

| Parameter | Name |
|---:|---|
| `0` | Input A |
| `1` | Input B |
| `2` | Hi-Z |

Availability depends on the RSP model. The RSPduo can switch active tuners
when changing antenna/tuner selection.

### Set LNA state (`0x20`)

The parameter selects an RSP LNA state. Valid states are model and band
specific.

### Set IF gain reduction (`0x21`)

The parameter is an unsigned integer containing the IF gain reduction in dB.
The server updates it only while extended AGC is disabled.

### Set AGC (`0x22`)

| Parameter | Meaning |
|---:|---|
| `0` | Disable AGC |
| `1` | Enable AGC |

### Set AGC set point (`0x23`)

The parameter is decoded as a signed dBfs set point. The server defaults to
`-30 dBfs`.

### Set notch mask (`0x24`)

The parameter is a bitmap:

| Bit | Constant | Meaning |
|---:|---|---|
| `1 << 0` | `RSP_TCP_NOTCH_AM` | AM notch |
| `1 << 1` | `RSP_TCP_NOTCH_BROADCAST` | Broadcast notch |
| `1 << 2` | `RSP_TCP_NOTCH_DAB` | DAB notch |
| `1 << 3` | `RSP_TCP_NOTCH_RF` | RF notch |

Model support varies. Unsupported notches are silently ignored unless verbose
mode is enabled.

### Set reference-clock output (`0x26`)

`0` disables and `1` enables the external reference-clock output on models
that support it.

### Set HDR mode (`0x27`)

`0` disables HDR and `1` enables HDR. Model support is limited; the
implementation is primarily wired for RSPdx/RSPdx-R2.

## 7. IQ sample stream

The server sends only IQ sample bytes after the handshake. There is no per-frame
header or timestamp in the TCP stream.

The sample format is selected at startup with `-b`:

| `-b` | Format value | IQ layout |
|---:|---:|---|
| `8` | `1` | 2 bytes per sample pair: I unsigned byte, Q unsigned byte |
| `16` | `2` | 4 bytes per sample pair: I signed 16-bit, Q signed 16-bit |

### 8-bit unsigned format

Each pair is written as:

```text
I8, Q8, I8, Q8, ...
```

The server converts each signed input sample with:

```c
((sample << 2) >> 8) + 128
```

Each converted value is stored in an unsigned byte.

### 16-bit signed format

Each pair is written as:

```text
I16, Q16, I16, Q16, ...
```

The server copies the SDRPlay 16-bit I and Q values directly. The two-sample
pair occupies 4 bytes.

No explicit inter-pair alignment byte or packet marker is inserted. Clients
must use the negotiated sample format and know that stream data continues
until the connection closes.

## 8. Implementation details relevant to clients

- The server produces callbacks for RSP RX channels A and B.
- Frames are accumulated in a queue before transmission.
- The default queue limit is 500 linked-list buffers; use `-n` to change it.
- When the queue is full, the oldest queued frame is removed.
- The sender may split any queued frame across multiple TCP writes.
- A disconnected client or send failure ends the receiver session.
- The server starts the TCP sample worker before initializing the RSP
  receiver to avoid losing callback wakeups.
- The command and sample workers are joined before the server accepts another
  client.

## 9. Client implementation sketch

A client should:

1. Open the TCP connection.
2. Read 12 bytes and validate `"RTL0"`.
3. If `-E` was requested, read 45 bytes and validate `"RSP0"` before sending
   commands.
4. Send 5-byte commands with an opcode and a big-endian parameter.
5. Read IQ data continuously based on the negotiated sample format.
6. Keep command writes and IQ reads independent.

Example command encoding:

```python
import struct

def send_command(sock, opcode: int, parameter: int) -> None:
    sock.sendall(struct.pack(">BI", opcode, parameter & 0xffffffff))

# Set frequency to 100 MHz
send_command(sock, 0x01, 100_000_000)

# Set RSP antenna to input B
send_command(sock, 0x1f, 1)
```

For signed PPM or AGC set-point commands, encode the signed value in the
32-bit field as two's complement:

```python
struct.pack(">Bi", 0x05, ppm)  # signed PPM
```

## 10. Future enhancement proposals

The following is a backward-compatible proposal for adding command
acknowledgements and error reporting to the RSP extended protocol. It is not
implemented by the current server.

### 10.1 Capability advertisement

Add the following capability bit:

```c
#define RSP_CAPABILITY_COMMAND_ACK (1 << 8)
```

A server that implements acknowledgements would set this bit in
`rsp_extended_capabilities_t.capabilities`.

### 10.2 Enable acknowledgement mode

Add an RSP command:

```text
Opcode: 0x28
Parameter:
    0 = legacy raw IQ stream and no acknowledgements
    1 = acknowledged, multiplexed framed stream
```

The server should process this command using the existing 5-byte command
format. The mode-enable command itself would not require an acknowledgement.

The client should read the `"RSP0"` capability structure before enabling this
mode.

### 10.3 Framed transport

After acknowledgement mode is enabled, the raw IQ stream could be replaced by
length-prefixed frames:

```text
Offset  Size  Field
0       4     Frame type
4       4     Payload length
8       N     Payload
```

Proposed frame types:

| Frame type | Name | Payload |
|---:|---|---|
| `0x00000001` | 8-bit IQ | Raw unsigned IQ bytes |
| `0x00000002` | 16-bit IQ | Raw signed IQ bytes |
| `0x00000010` | Command acknowledgement | Structured ACK payload |

### 10.4 Acknowledgement payload

One proposed acknowledgement payload is 16 bytes:

```text
Offset  Size  Field
0       4     Request ID
4       1     Command opcode
5       1     Status
6       2     Reserved
8       4     Status code
12      4     Detail or hardware return code
```

C layout:

```c
typedef struct {
    uint32_t request_id;
    uint8_t command;
    uint8_t status;
    uint16_t reserved;
    uint32_t status_code;
    uint32_t detail;
} rsp_tcp_ack_t;
```

All multibyte fields should use network byte order.

Proposed status codes:

| Code | Name | Meaning |
|---:|---|---|
| `0` | Success | Command accepted and applied |
| `1` | Unsupported | Feature or model does not support the command |
| `2` | Invalid parameter | Parameter is outside the valid range |
| `3` | Hardware error | SDRPlay API returned an error |
| `4` | Timeout | Hardware update did not complete |
| `5` | Receiver inactive | Command requires an initialized receiver |

The compact status byte could contain:

- `0`: OK
- `1`: Rejected
- `2`: Partially applied
- `3`: Failed

The numeric status code would provide the detailed reason.

### 10.5 Correlated commands

Acknowledgement mode could use a 9-byte command format:

```text
Offset  Size  Field
0       1     Command opcode
1       4     Request ID
5       4     Parameter
```

C layout:

```c
typedef struct {
    uint8_t command;
    uint32_t request_id;
    uint32_t parameter;
} rsp_tcp_ack_command_t;
```

The client would assign a monotonically increasing request ID. The server
would echo that ID in the acknowledgement, allowing multiple commands to be
issued before their responses arrive.

Example:

```text
Set frequency:
  -> 0x01, request ID=100, frequency=100000000
  <- ACK frame: request ID=100, command=0x01,
                status=OK, code=Success

Set unsupported antenna:
  -> 0x1F, request ID=101, antenna=2
  <- ACK frame: request ID=101, command=0x1F,
                status=Rejected, code=Unsupported
```

Legacy commands would continue to use the 5-byte format and receive no
acknowledgement unless the client explicitly enables acknowledgement mode.

### 10.6 Proposed response behavior

- Do not send acknowledgements while the legacy 5-byte command format is in
  use.
- Send exactly one acknowledgement for every acknowledged command.
- Return `Invalid parameter` before changing hardware state.
- Return `Hardware error` with the vendor API result in `detail`.
- Return `Timeout` if a hardware update callback does not arrive within the
  configured timeout.
- Return `Unsupported` for features absent from the detected model or
  capability bitmap.
- Preserve the last valid receiver state if a hardware update is rejected.
- Ignore unknown frame types for forward compatibility.

### 10.7 Backward compatibility

- Raw RTL-compatible mode would remain the default.
- Existing `0x01`-`0x0E` and `0x1F`-`0x27` commands would remain valid.
- Clients that do not implement the enhancement would continue receiving raw
  IQ data.
- ACK mode would be available only to RSP extended-capability clients.
- Unknown frame types should be ignored by clients for forward compatibility.
