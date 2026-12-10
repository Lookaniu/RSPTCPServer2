# RSP TCP Server Network Protocol

RSP TCP Server implements a TCP server compatible with the `rtl_tcp` command
and IQ streaming convention, with an optional RSP-specific capability
handshake and command set.

This document describes the protocol implemented by
[`src/rsp_tcp.c`](../src/rsp_tcp.c),
[`src/rsp_tcp_api.h`](../src/rsp_tcp_api.h),
and the behavior of the upstream
[rtl_tcp implementation](https://raw.githubusercontent.com/osmocom/rtl-sdr/master/src/rtl_tcp.c).

> **Verification status (December 2026).** This document was checked line by
> line against the official SDRplay repository
> [`SDRplay/RSPTCPServer`](https://github.com/SDRplay/RSPTCPServer)
> (server version 1.1, last commit 2025-01-21, requires SDRplay API ≥ 3.15)
> and against osmocom `rtl_tcp.c`. That repository is itself a fork of the
> original `rsp_tcp` by F4FHH Nicolas (GPL v3).
>
> Items marked **[fork]** are **not present** in the official SDRplay
> repository (for example opcode `0x27` HDR). They describe this project's own
> fork and could not be verified against upstream. Items marked **[note]**
> are behaviors found in the upstream code that client authors need to know.

## 1. Transport and session lifecycle

- **Transport:** TCP stream (IPv4).
- **Default address:** `127.0.0.1` (use `-a 0.0.0.0` to accept remote
  clients).
- **Default port:** `1234`.
- **Connections:** One client at a time (`listen(…, 1)`). The listening socket
  is polled with `select()` once per second; a second client is not served
  until the first session has fully ended.
- **Byte order:** Multibyte control parameters and most handshake fields are
  network byte order (big endian). See the exceptions in section 3 and
  section 7.
- **Handshake:** The server sends device information immediately after a client
  connects. IQ data then starts, while control commands are received
  concurrently.
- **Device lifetime:** The RSP is selected and locked once at server start.
  Each client session calls `sdrplay_api_Init()` and ends with
  `sdrplay_api_Uninit()`, so receiver state (frequency, gain, antenna) is
  re-initialized from the command-line options for every new client.
- **Termination:** The session ends when any of these occurs:
  - a socket send or receive error,
  - no IQ data for **3 seconds** (`WORKER_TIMEOUT_SEC`; the sample worker
    times out and closes the session),
  - process shutdown (Ctrl-C / SIGTERM),
  - the RSP is removed or reports a device failure (the **whole server
    process exits**, not only the session).
- **Orderly client close:** A zero-byte `recv()` ends the client session.
- **Optional acknowledgements:** Raw sessions retain the original behavior
  without command acknowledgements. Extended clients may opt into the
  capability-negotiated framed feedback protocol described in
  [protocol_feedback_design.md](./protocol_feedback_design.md).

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
| `tuner_type` | `5` (`RTLSDR_TUNER_R820T`) for compatibility |
| `tuner_gain_count` | `28` |

The gain count is `GAIN_STEPS - 1`, where `GAIN_STEPS` is 29. Valid gain
indexes are `0` through `28`.

**[note] Off-by-one versus rtl_tcp.** Upstream `rtl_tcp` sends the actual
*number* of gain entries (29 for a real R820T). Generic `rtl_tcp` clients
therefore treat the valid range as `0 .. tuner_gain_count − 1`, i.e. `0..27`,
and never request index 28 (the highest-gain entry). A client written
specifically for this server should use `0..tuner_gain_count` inclusive.

This handshake is intentionally modeled on upstream `rtl_tcp`.

## 3. RSP extended capability handshake

If `-E` is enabled and the hardware model is recognized, the server sends an
additional packed RSP capability structure immediately after the RTL dongle
structure.

The wire structure is 45 bytes on platforms where `unsigned int` is 32 bits:

```text
Offset  Size  Field                       Byte order
0       4     magic                       ASCII
4       4     version                     big endian
8       4     capabilities                big endian
12      4     reserved                    (zero)
16      4     hardware_version            big endian
20      4     sample_format               big endian
24      1     antenna_input_count         —
25      13    third_antenna_name          ASCII, NUL-terminated/zero-padded
38      4     third_antenna_freq_limit    HOST order (see note)
42      1     tuner_count                 —
43      1     ifgr_min                    —
44      1     ifgr_max                    —
```

The C definition is
[`rsp_extended_capabilities_t`](../src/rsp_tcp_api.h).

**[note] `third_antenna_freq_limit` is not byte-swapped.** In upstream
`rsp_tcp.c` the `version`, `capabilities`, `hardware_version` and
`sample_format` fields are passed through `htonl()`, but
`third_antenna_freq_limit` is copied directly. On every common server platform
(x86, x86-64, ARM/Raspberry Pi) it is therefore sent **little endian**. A
robust client should decode it as little endian, or accept whichever byte order
yields `30000000` or `200000000`. The field is a signed `int` in the C
structure.

The RSP handshake fields are:

| Field | Meaning |
|---|---|
| `magic` | ASCII `"RSP0"` |
| `version` | Currently `0x00000001` |
| `capabilities` | Bitmap of supported RSP features |
| `reserved` | Reserved; currently zero |
| `hardware_version` | SDRplay API hardware ID (`hwVer`), see table below |
| `sample_format` | `1` for unsigned 8-bit IQ or `2` for signed 16-bit IQ |
| `antenna_input_count` | Number of antenna inputs (1 or 3) |
| `third_antenna_name` | `"Antenna Hi-Z"`, `"Antenna C"`, or empty |
| `third_antenna_freq_limit` | Upper frequency in Hz at which the third input may be selected |
| `tuner_count` | Number of physical tuners (2 only for RSPduo) |
| `ifgr_min` | Minimum IF gain reduction in dB (`20` on all models) |
| `ifgr_max` | Maximum IF gain reduction in dB (`59` on all models) |

The capability bitmap values are:

| Bit | Constant | Meaning |
|---:|---|---|
| `1 << 0` | `RSP_CAPABILITY_BIAS_T` | Bias-T control |
| `1 << 1` | `RSP_CAPABILITY_REF_OUT` | Reference-clock output |
| `1 << 2` | `RSP_CAPABILITY_REF_IN` | Reference-clock input (informational; no command) |
| `1 << 3` | `RSP_CAPABILITY_BROADCAST_NOTCH` | MW/FM broadcast notch |
| `1 << 4` | `RSP_CAPABILITY_DAB_NOTCH` | DAB notch filter |
| `1 << 5` | `RSP_CAPABILITY_AM_NOTCH` | AM notch on the Hi-Z input (RSPduo) |
| `1 << 6` | `RSP_CAPABILITY_RF_NOTCH` | RF (MW/FM) notch, RSP2 naming |
| `1 << 7` | `RSP_CAPABILITY_AGC` | AGC control |
| `1 << 8` | `RSP_CAPABILITY_FRAMED_FEEDBACK` | Opt-in framed IQ metadata and correlated command acknowledgements |

There is no capability bit for HDR mode.

### 3.1 Per-model values advertised by upstream

| Model | `hardware_version` | Antennas | Third input | Limit (Hz) | Tuners | Capabilities |
|---|---:|---:|---|---:|---:|---|
| RSP1 | 1 | 1 | — | 0 | 1 | AGC |
| RSP1A | 255 | 1 | — | 0 | 1 | AGC, BIAS_T, DAB_NOTCH, BROADCAST_NOTCH |
| RSP2 / RSP2pro | 2 | 3 | Antenna Hi-Z | 30 000 000 | 1 | AGC, BIAS_T, RF_NOTCH, REF_IN, REF_OUT |
| RSPduo | 3 | 3 | Antenna Hi-Z | 30 000 000 | 2 | AGC, BIAS_T, AM_NOTCH, DAB_NOTCH, BROADCAST_NOTCH, REF_IN, REF_OUT |
| RSPdx | 4 | 3 | Antenna C | 200 000 000 | 1 | AGC, BIAS_T, DAB_NOTCH, BROADCAST_NOTCH, REF_IN |
| RSP1B | 6 | 1 | — | 0 | 1 | AGC, BIAS_T, DAB_NOTCH, BROADCAST_NOTCH |
| RSPdx-R2 | 7 | 3 | Antenna C | 200 000 000 | 1 | AGC, BIAS_T, DAB_NOTCH, BROADCAST_NOTCH, REF_IN |

`hardware_version` values are the SDRplay API `SDRPLAY_*_ID` constants; check
them against the `sdrplay_api.h` installed on the build host. The nRSP-ST is
not a local USB device and is not handled by this server.

The server disables extended mode automatically if the detected model is
unknown. In that case **no `RSP0` structure is sent**, even when `-E` was
given, so clients must not block waiting for it (see section 9).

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
a command response. Unknown opcodes are ignored.

**[note] Commands block.** Frequency, sample-rate and gain commands wait up to
500 ms for the SDRplay API's "changed" callback before the next command is
read. Commands are processed strictly in order; a client that sends a burst
of commands should expect them to take effect over several hundred
milliseconds.

## 5. RTL-compatible commands

These commands have the upstream `rtl_tcp` meanings, with RSP-specific mapping
where noted. Opcodes `0x01`–`0x0E` match upstream `rtl_tcp` exactly.

| Opcode | Name | Parameter | RSP behavior |
|---:|---|---|---|
| `0x01` | Set frequency | Frequency in Hz | Applied |
| `0x02` | Set sample rate | Sample rate in Hz | Applied |
| `0x03` | Set gain mode | `0` = automatic, `1` = manual | Applied (see AGC note) |
| `0x04` | Set gain | Gain in tenths of a dB | Mapped to gain index |
| `0x05` | Set frequency correction | PPM, signed integer | Applied |
| `0x06` | Set IF stage gain | 16-bit stage plus 16-bit signed gain | Ignored (logged) |
| `0x07` | Set test mode | — | Ignored |
| `0x08` | Set AGC mode (RTL2832 digital AGC) | — | Ignored |
| `0x09` | Set direct sampling | — | Ignored |
| `0x0A` | Set offset tuning | — | Ignored |
| `0x0B` | Set RTL crystal frequency | — | Ignored |
| `0x0C` | Set tuner crystal frequency | — | Ignored |
| `0x0D` | Set tuner gain by index | Index `0..28` | Applied |
| `0x0E` | Set Bias-T | `0` = disabled, `1` = enabled | Applied where supported |

The upstream README states that RTL AGC (`0x08`) maps to LNA state; the code
does not do this. `0x08` is ignored.

### Set frequency (`0x01`)

The parameter is a center frequency in Hz.

The server updates the RSP RF frequency, re-applies the AGC settings, and
recalculates the active gain band. If the band changes, the last gain index is
re-applied using the new band's gain table. Bands are:

| Frequency | Band |
|---|---|
| Below 60 MHz | AM; AM Hi-Z while antenna input `2` is selected |
| 60 MHz to below 120 MHz | VHF |
| 120 MHz to below 250 MHz | Band 3 |
| 250 MHz to below 420 MHz | Band X |
| 420 MHz to below 1 GHz | Band 4/5 |
| 1 GHz through 2 GHz | L band |

Frequencies above 2 GHz fall into an "unknown" band; gain-table lookups then
fail and gain changes are skipped.

### Set sample rate (`0x02`)

The parameter is the requested output sample rate. The accepted range is:

```text
31,250 Hz (2,000,000 / 64) through 10,000,000 Hz
```

Out-of-range requests are silently ignored.

For rates below 2 MHz the server picks the smallest power-of-two decimation
factor `D` (2…64) such that `rate × D ≥ 2 MHz`, runs the ADC at `rate × D`,
and enables wide-band decimation. The IF bandwidth is chosen as follows:

| Requested rate | Decimation | IF bandwidth |
|---|---|---|
| 1.536 – < 2 MHz | yes | 1.536 MHz |
| 600 kHz – < 1.536 MHz | yes | 600 kHz |
| 300 – < 600 kHz | yes | 300 kHz |
| < 300 kHz | yes | 200 kHz |
| 2 – < 5 MHz | no | 1.536 MHz |
| 5 – < 6 MHz | no | 5 MHz |
| 6 – < 7 MHz | no | 6 MHz |
| 7 – < 8 MHz | no | 7 MHz |
| 8 – 10 MHz | no | 8 MHz |

Note that 2–5 MHz rates use only a 1.536 MHz IF filter, so the outer part of
the spectrum is attenuated. The IF mode is always Zero-IF.

The ADC resolution depends on the ADC sample rate (14-bit up to 6.048 MSPS,
then 12, 10 and 8 bits). In 8-bit output mode this is irrelevant; in 16-bit
mode, rates up to ~6 MHz give the best dynamic range.

The server does not provide a command reply if a requested sample rate is
invalid or unsupported.

### Set gain mode (`0x03`)

- `0` enables RSP AGC (100 Hz loop) with the current set point.
- `1` disables AGC and re-applies the last gain index.

**[note] AGC state interaction.** The server keeps a separate AGC flag that is
controlled only by extended command `0x22` and defaults to **enabled**. Many
operations (set frequency, set sample rate, set gain by index, and therefore
`0x03 = 1` itself) re-apply that flag. As implemented upstream, a client that
uses only RTL commands cannot keep AGC disabled: manual gain set with
`0x04`/`0x0D` will be overridden by AGC. Use `-E` and send `0x22 0` to get
stable manual gain.

### Set gain (`0x04`)

The parameter follows the RTL convention, gain in tenths of a dB (R820T range
0–49.6 dB). The server converts it to one of the 29 RSP gain-table indexes:

```c
p = (9 + gain_tenths_dB) / 5;      // integer division
p = clamp(p, 0, 100);
index = (int)((28 / 100.0f) * p);  // 0..28
```

So 0 dB → index 0 and ≥ 49.6 dB → index 28. The parameter is treated as
unsigned, so negative values are clamped to the maximum.

This differs from native RSP gain reduction: the server first maps the
RTL-style gain request to a gain index, then chooses the IF gain reduction and
LNA state for the active band and model.

### Set frequency correction (`0x05`)

The parameter is decoded as a signed PPM value (whole numbers only) and sent
to the RSP API as the device PPM correction.

### Set IF stage gain (`0x06`)

Upstream `rtl_tcp` sends:

```text
stage = parameter >> 16
gain  = (int16_t)(parameter & 0xffff)
```

RSP TCP Server decodes and logs this command but does not apply it.

### Set gain by index (`0x0D`)

The parameter selects an RSP compatibility gain-table index:

```text
0      lowest gain   (highest LNA state, IF gain reduction 59 dB)
28     highest gain  (LNA state 0, IF gain reduction 20 dB)
```

Indexes above 28 are ignored (not clamped). The actual IF gain reduction and
LNA state depend on the detected RSP model and current frequency band. Each
session starts at index 0 (minimum gain).

### Set Bias-T (`0x0E`)

`0` disables and `1` enables Bias-T on RSP1A, RSP1B, RSP2, RSPduo, RSPdx and
RSPdx-R2. On RSP1 the command is ignored. This opcode is accepted in both RTL
and extended mode.

## 6. RSP extended commands

RSP commands use opcode `0x1F` and above:

| Opcode | Decimal | Name | Parameter | Upstream |
|---:|---:|---|---|---|
| `0x1F` | 31 | Set antenna | Antenna enum | yes |
| `0x20` | 32 | Set LNA state | LNA state | yes |
| `0x21` | 33 | Set IF gain reduction | Gain reduction in dB | yes |
| `0x22` | 34 | Set AGC | `0` or `1` | yes |
| `0x23` | 35 | Set AGC set point | Signed dBFS value | yes |
| `0x24` | 36 | Set notch mask | Notch bitmap | yes |
| `0x25` | 37 | Set Bias-T | `0` or `1` | yes |
| `0x26` | 38 | Set reference-clock output | `0` or `1` | yes |
| `0x27` | 39 | Set HDR mode | `0` or `1` | **[fork]** not in upstream |

Extended commands are processed only when:

1. extended mode is enabled with `-E`, and
2. the hardware model is recognized.

Otherwise they are ignored. None of the extended commands validate their
parameter; out-of-range values are passed to the SDRplay API, which may reject
them silently.

### Set antenna (`0x1F`)

| Parameter | RSP2 / RSP2pro | RSPduo | RSPdx / RSPdx-R2 |
|---:|---|---|---|
| `0` | Antenna A | Tuner 1 (A), 50 Ω port | Antenna A |
| `1` | Antenna B | Tuner 2 (B), 50 Ω port | Antenna B |
| `2` | Hi-Z (only if frequency < 30 MHz) | Tuner 1 Hi-Z (only if frequency < 30 MHz) | Antenna C BNC (only if frequency < 200 MHz) |

The command is ignored on single-input models (RSP1, RSP1A, RSP1B). If the
frequency condition for input `2` is not met, the antenna is not changed.

On the RSPduo, selecting `0`/`1` swaps the active tuner
(`sdrplay_api_SwapRspDuoActiveTuner`). The server always runs the RSPduo in
**single-tuner mode**: only one tuner streams at a time, and dual-tuner
streaming is not supported even though `tuner_count` reports 2.

**[note]** Because the band logic keys on input `2`, selecting Antenna C on an
RSPdx/RSPdx-R2 below 60 MHz switches the gain table to the "AM Hi-Z" table.

### Set LNA state (`0x20`)

The parameter selects an RSP LNA state directly. Valid states are model and
band specific (for example 0–6 in the RSP1A AM band and 0–9 in its VHF band;
see the SDRplay API specification for other models). The server does not
validate the value.

### Set IF gain reduction (`0x21`)

The parameter is the IF gain reduction in dB, normally `ifgr_min..ifgr_max`
(20–59). The server applies it only while extended AGC is disabled; while AGC
is enabled the command is dropped (not queued).

### Set AGC (`0x22`)

| Parameter | Meaning |
|---:|---|
| `0` | Disable AGC |
| `1` | Enable AGC |

This is the persistent AGC flag referred to in section 5. Default: enabled.
Fixed AGC timing: attack 500 ms, decay 500 ms, decay delay 200 ms, decay
threshold 5 dB.

### Set AGC set point (`0x23`)

The parameter is decoded as a signed dBFS set point (two's complement). The
server defaults to `-30 dBFS`.

### Set notch mask (`0x24`)

The parameter is a bitmap:

| Bit | Constant | Meaning |
|---:|---|---|
| `1 << 0` | `RSP_TCP_NOTCH_AM` | AM notch on Hi-Z input |
| `1 << 1` | `RSP_TCP_NOTCH_BROADCAST` | MW/FM broadcast notch |
| `1 << 2` | `RSP_TCP_NOTCH_DAB` | DAB notch |
| `1 << 3` | `RSP_TCP_NOTCH_RF` | RF notch (RSP2 only) |

The bits are applied per model as follows:

| Model | Bits used |
|---|---|
| RSP1 | none |
| RSP1A, RSP1B | `BROADCAST`, `DAB` |
| RSP2 / RSP2pro | `RF` only |
| RSPduo | `BROADCAST`, `DAB`, `AM` |
| RSPdx, RSPdx-R2 | `BROADCAST`, `DAB` |

Note the naming difference: on the RSP2 the MW/FM notch is set by the `RF`
bit, on other models by the `BROADCAST` bit. Clients should send the
model-specific bit; the TUI maps its broadcast-notch selection to `RF` on the
RSP2. Each call replaces the whole mask. Unsupported bits are not applied;
framed clients receive an `UNSUPPORTED` acknowledgement result.

### Set Bias-T (`0x25`)

Same effect as `0x0E`, but only processed in extended mode.

### Set reference-clock output (`0x26`)

`0` disables and `1` enables the 24 MHz external reference-clock output. It
is implemented only for RSP2/RSP2pro and RSPduo (the models with a REF OUT
connector). RSPdx and RSPdx-R2 have a reference **input** only, which is
auto-detected by the hardware at power-up and needs no command.

### Set HDR mode (`0x27`) **[fork]**

`0` disables HDR and `1` enables HDR. This opcode does not exist in the
official SDRplay `RSPTCPServer`; it is specific to this project's fork and
was not verified against source.

Hardware context: HDR mode exists only on RSPdx and RSPdx-R2 and only
operates below 2 MHz (bands such as 0–500 kHz, 0–1750 kHz, 2200 m, 630 m,
160 m, LW, MW and NDB). If the fork implements it, the document should state
the behavior above 2 MHz, whether the IF bandwidth or sample rate is forced,
and whether a capability bit advertises it (none is defined today).

## 7. IQ sample stream

Without framed-feedback opt-in, the server sends only IQ sample bytes after
the handshake. Extended clients that opt in using `0x28 1` receive framed IQ
records, command acknowledgements, and optional metadata as specified in
[protocol_feedback_design.md](./protocol_feedback_design.md). RTL legacy
sessions and extended clients that do not opt in retain the raw stream.

The sample format is selected at startup with `-b` (default `8`; any value
other than 8 or 16 prints usage and exits):

| `-b` | Format value | IQ layout |
|---:|---:|---|
| `8` | `1` | 2 bytes per sample pair: I unsigned byte, Q unsigned byte |
| `16` | `2` | 4 bytes per sample pair: I signed 16-bit, Q signed 16-bit |

The format can be selected in RTL mode too, but a plain `rtl_tcp` client
always expects 8-bit data; only extended-mode clients learn the format from
the `RSP0` structure.

### 8-bit unsigned format

Each pair is written as:

```text
I8, Q8, I8, Q8, ...
```

The server converts each signed 16-bit API sample with:

```c
(unsigned char)(((sample << 2) >> 8) + 128)
```

This is equivalent to `(sample >> 6) + 128`, i.e. it assumes a 14-bit
(±8192) input range. There is no rounding, dithering or saturation; values
outside ±8192 wrap.

### 16-bit signed format

Each pair is written as:

```text
I16, Q16, I16, Q16, ...
```

The server copies the SDRplay 16-bit I and Q values directly.

**[note] 16-bit samples are host byte order.** Unlike every other multibyte
field on the wire, samples are not converted with `htons()`. On x86,
x86-64 and ARM/Raspberry Pi servers they are **little endian** (`<h` in
Python `struct`, `np.int16` / `'<i2'` in NumPy).

No explicit inter-pair alignment byte or packet marker is inserted. Clients
must use the negotiated sample format, keep a byte count modulo 2 (8-bit) or
4 (16-bit) across reads, and know that stream data continues until the
connection closes.

## 8. Implementation details relevant to clients

- The server registers SDRplay stream callbacks for RX channels A and B. Both
  write into the same queue; because the RSPduo is always in single-tuner
  mode, only one channel delivers data at a time.
- Frames (one per API callback) are accumulated in a linked-list queue before
  transmission.
- The default queue limit is 500 buffers; use `-n` to change it (`-n 0`
  disables the limit).
- When the queue grows past the limit (exactly: when the count of queued
  frames after the head equals `n + 2`), the oldest frame is dropped. Dropped
  frames create a silent discontinuity in the IQ stream.
- The sender may split any queued frame across multiple TCP writes.
- A disconnected client or send failure ends the receiver session.
- If no samples arrive for 3 seconds, the session is closed.
- The server starts the TCP sample worker before initializing the RSP
  receiver to avoid losing callback wakeups, and starts the command worker
  only after the receiver is running. Commands sent before that are buffered
  by TCP and processed once the command worker starts.
- The command and sample workers are joined before the server accepts another
  client.

### 8.1 Command-line options (upstream)

| Option | Meaning | Default |
|---|---|---|
| `-a` | Listen address | `127.0.0.1` |
| `-p` | Listen port | `1234` |
| `-d` | RSP device number (1-based) | `1` |
| `-P` | Antenna input `0`/`1`/`2` | `0` |
| `-T` | Enable Bias-T | off |
| `-R` | Enable reference-clock output | off |
| `-A` / `-B` / `-D` / `-F` | Enable AM / Broadcast / DAB / RF notch | off |
| `-f` | Initial frequency (accepts k/M/G suffixes) | 100 MHz |
| `-s` | Initial sample rate (accepts suffixes) | 2 000 000 Hz |
| `-b` | Output bit depth `8` or `16` | `8` |
| `-n` | Max queued buffers | `500` |
| `-E` | Enable RSP extended mode | off |
| `-v` | Verbose output | off |

The upstream help text and README say the default sample rate is 2 048 000 Hz,
but the code uses 2 000 000 Hz. The README also lists a `-N` option that no
longer exists (replaced by `-A/-B/-D/-F`).

Initial session state: gain index 0 (minimum gain), AGC enabled at −30 dBFS,
Zero-IF, frequency and sample rate from `-f`/`-s`.

## 9. Client implementation sketch

A client should:

1. Open the TCP connection.
2. Read 12 bytes and validate `"RTL0"`.
3. If the client wants extended mode, read the next 4 bytes and check for
   `"RSP0"`. If they match, read the remaining 41 bytes. If not, the server
   is in RTL mode (or the model was unknown) and those 4 bytes are the start
   of the IQ stream and must be kept. Do not block waiting for `RSP0` just
   because you started the server with `-E`.
4. Send 5-byte commands with an opcode and a big-endian parameter.
5. Read IQ data continuously based on the negotiated sample format.
6. Keep command writes and IQ reads independent (separate threads or
   non-blocking I/O); a client that stops reading will cause queue overflow
   and dropped frames on the server.

Handshake parsing example:

```python
import socket, struct

def recv_exact(sock, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("server closed connection")
        buf += chunk
    return bytes(buf)

sock = socket.create_connection(("127.0.0.1", 1234))

magic, tuner_type, gain_count = struct.unpack(">4sII", recv_exact(sock, 12))
assert magic == b"RTL0"

caps = None
pending = recv_exact(sock, 4)
if pending == b"RSP0":
    rest = recv_exact(sock, 41)
    (version, capabilities, _reserved, hw_ver, sample_format,
     n_ant, ant3_name) = struct.unpack(">IIIIIB13s", rest[:34])
    ant3_limit = struct.unpack("<i", rest[34:38])[0]     # host order, see 3
    tuner_count, ifgr_min, ifgr_max = struct.unpack("BBB", rest[38:41])
    caps = dict(version=version, capabilities=capabilities, hw_ver=hw_ver,
                sample_format=sample_format, antennas=n_ant,
                third_antenna=ant3_name.split(b"\0")[0].decode(),
                third_antenna_limit=ant3_limit, tuners=tuner_count,
                ifgr=(ifgr_min, ifgr_max))
    pending = b""
# else: `pending` already holds the first 4 IQ bytes
```

Example command encoding:

```python
def send_command(sock, opcode: int, parameter: int) -> None:
    sock.sendall(struct.pack(">BI", opcode, parameter & 0xffffffff))

send_command(sock, 0x01, 100_000_000)   # set frequency to 100 MHz
send_command(sock, 0x1f, 1)             # RSP antenna input B
send_command(sock, 0x22, 0)             # extended: disable AGC
send_command(sock, 0x0d, 20)            # gain index 20
```

For signed PPM or AGC set-point commands, encode the signed value in the
32-bit field as two's complement:

```python
struct.pack(">Bi", 0x05, ppm)       # signed PPM
struct.pack(">Bi", 0x23, -25)       # AGC set point -25 dBFS
```

Decoding 16-bit IQ (little endian, see section 7):

```python
import numpy as np
iq = np.frombuffer(data, dtype="<i2").astype(np.float32).view(np.complex64)
```

## 10. Previous feedback sketch (superseded)

The outline below is an earlier, incomplete proposal and was not implemented
as written. The current implemented protocol for acknowledgements and IQ gain
metadata is specified in
[protocol_feedback_design.md](./protocol_feedback_design.md). In particular,
the sketch's 9-byte command layout and 8-byte frame prefix are superseded by
the negotiated `RSPFRAME` envelope and payloads specified there.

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

### 10.8 Review notes on this proposal

These points are not part of the proposal above; they are issues worth
resolving before implementing it.

- **Mode switch boundary.** IQ bytes already queued when `0x28 1` arrives are
  raw, and everything afterwards is framed. The proposal should define the
  switch point, for example: "the server finishes the raw frame in progress,
  then every subsequent byte belongs to a framed record", and the client must
  parse the remaining raw bytes until it sees a valid frame header. A simpler
  alternative is to require `0x28` to be the first command after the
  handshake, before any IQ is sent, which needs a server change (IQ currently
  starts immediately).
- **Command size change.** After `0x28 1` the server must parse 9-byte
  commands. It should be stated explicitly that `0x28` itself is always sent
  in the 5-byte format and that every later command, including legacy
  `0x01`–`0x0E`, uses the 9-byte format.
- **Drop detection.** Since the server drops the oldest queued frame on
  overflow (section 8), IQ frames could carry a 32-bit sequence number or a
  sample counter (the SDRplay callback already provides `firstSampleNum`).
  This lets clients detect gaps.
- **Byte order.** The framed IQ payload should state its byte order; the
  current raw 16-bit stream is host order (section 7).
- **HDR capability.** If `0x27` is kept, a capability bit
  (for example `RSP_CAPABILITY_HDR (1 << 9)`) would let clients discover it.
  Bit 8 is already proposed for `RSP_CAPABILITY_COMMAND_ACK`.
- **Version.** A new `RSP0` structure `version` value (for example `2`) would
  let clients distinguish servers that implement any of these extensions.

## 11. Verification summary

Discrepancies between the previous revision of this document and the
official SDRplay `RSPTCPServer` (v1.1, commit `61b8c91`, 2025-01-21):

| # | Topic | Previous text | Verified behavior |
|---:|---|---|---|
| 1 | `third_antenna_freq_limit` byte order | Network order | Sent in host order (little endian on x86/ARM) |
| 2 | 16-bit IQ byte order | Not stated | Host order (little endian), no `htons()` |
| 3 | `tuner_gain_count` | Presented as rtl_tcp-compatible | Sends 28 where rtl_tcp sends the entry count (29); generic clients never reach index 28 |
| 4 | Gain index 0 | "minimum/highest-available gain index" | Index 0 = lowest gain, index 28 = highest gain |
| 5 | `0x0D` out of range | Implied clamp | Indexes > 28 are ignored, not clamped |
| 6 | `0x03` manual gain | Disables AGC | Separate AGC flag (default on, set only by `0x22`) re-enables AGC on later gain/frequency/sample-rate changes |
| 7 | `0x27` HDR | Listed as part of the command set | Not present upstream; fork-specific |
| 8 | Antenna `2` | "Hi-Z" | Hi-Z on RSP2/RSPduo; Antenna C (BNC) on RSPdx/RSPdx-R2; only applied below 30 MHz / 200 MHz |
| 9 | Notch bits | Generic | Model-specific mapping; RSP2 uses the `RF` bit for its MW/FM notch |
| 10 | Reference output | "models that support it" | RSP2/RSP2pro and RSPduo only |
| 11 | RSPduo | "can switch active tuners" | Always single-tuner mode; dual-tuner streaming unsupported |
| 12 | Session end | Socket error or close | Also ends after 3 s without samples; device removal/failure exits the whole process |
| 13 | `RSP0` with `-E` | Client reads 45 bytes | Not sent if model unknown; client must probe the magic |

Confirmed correct: transport, default address and port, single client,
`RTL0` structure and values, 45-byte `RSP0` layout and capability bits,
5-byte command format, opcodes `0x01`–`0x0E` and `0x1F`–`0x26`, band
boundaries, sample-rate range and decimation, 8-bit conversion formula,
default AGC set point −30 dBFS, queue default 500 with `-n`, worker start
order.
