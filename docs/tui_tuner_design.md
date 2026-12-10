# Extended-Mode TUI Tuner Design

## Goal

Add a small terminal-based tuner and diagnostic client for this RSP TCP
server. It complements `rsptcp_test_client`: instead of only validating a
finite IQ transfer, it keeps an extended-mode session open, displays live
receiver metadata and a compact spectrum, and lets an operator send control
commands interactively.

The client is a test tool, not a production SDR application. It must make
protocol limitations visible rather than presenting guessed values as
confirmed hardware state.

## Scope and protocol constraints

- Connect to one server endpoint and validate the 12-byte `RTL0` header.
  Probe for the `RSP0` capability structure as described in
  [network_protocol.md](./network_protocol.md).
- If `RSP0` is absent, preserve the probed bytes as IQ data and run in RTL
  legacy mode. If `RSP0` is present but malformed or identifies an unsupported
  model, show an explicit error rather than treating it as legacy.
- Read the IQ stream continuously while writing controls on the same TCP
  connection. The stream has no frame headers; reads may split or combine
  sample pairs. Keep independent receive and command paths so terminal input
  never stalls IQ consumption.
- Encode each control as exactly five bytes: one opcode followed by a
  big-endian 32-bit parameter. Serialize writes and preserve their order.
- The server sends no command acknowledgement, current-setting response, or
  spectrum metadata. Show sent values as **requested**, not confirmed. Mark
  values not initialized by the client as **unknown**. On connect, request the
  documented safe defaults for live settings; these override server startup
  settings. A successful socket write only means the bytes were sent.
- In RTL legacy mode, expose only RTL-compatible controls. Assume unsigned
  8-bit IQ unless the user selects 16-bit mode, because the legacy handshake
  does not advertise sample format.
- Handle disconnects, malformed negotiation, terminal resize, and stream
  timeout as visible errors; stop workers and restore the terminal on exit.

## Terminal layout

Use a single-screen layout that degrades to a compact status view on small
terminals. Redraw at a modest fixed cadence (for example 5–10 Hz); spectrum
calculation should use a separate bounded sample buffer.
Use ncurses colors where the terminal supports them: cyan headings, green
requested values, yellow status, red disconnected/error state, and a cyan-to-red
spectrum level ramp. Keep all information readable when colors are unavailable.

Example after the startup defaults have been requested:

```text
RSP TCP TUNER   127.0.0.1:1234   CONNECTED / EXTENDED
RSPdx-R2  hw=7  caps=AGC Bias-T Broadcast DAB Ref-In
Input: Antenna A    Tuners: 1    IQ: signed 16-bit    IFGR: 20..59 dB

RF: 100.000000 MHz (requested)  Sample rate: 2.000 MS/s (requested)
Span: +/-1.000 MHz (based on requested rate)
AGC: ON (requested)  set point: -30 dBFS (requested)  LNA: unknown  IFGR: unknown
Antenna: A    Bias-T: OFF (requested)    Ref out: unsupported    HDR: OFF (requested)
Notches: 0x0     Frequency correction: 0 ppm

  Auto scale: follows peak (dBFS)
  -1.0 MHz       .      :     |      :      .       +1.0 MHz
                 ▂      ▅     █      ▃      ▂
                   ^ peak -8.4 dBFS at +125 kHz
Gain index: 0 (requested)

Command queue: idle      Stream: 2.00 MS/s      Dropped UI frames: 0
Keys: F frequency  S sample rate  G gain  A antenna  N notches  B Bias-T
      R ref out  H HDR  arrows tune/adjust  Space AGC  Q quit
```

The example is illustrative: unavailable capability fields and values should
be omitted or shown as unsupported/unknown, not filled with defaults.

## Displayed information

### Connection and capabilities

Show connection state and endpoint; extended protocol version; hardware
version and model when identifiable; capability bitmap with decoded feature
names; antenna input count and third-input name/frequency limit; tuner count;
IF gain-reduction limits; and negotiated IQ sample format. Keep raw hardware
version and capability bitmap accessible for diagnosis.

The server advertises no HDR capability bit. HDR availability must therefore
be inferred from the recognized model where possible and presented as
model-dependent; the command is this fork's `0x27` extension.

### Tuning and controls

Display the last locally requested value, or `unknown` when the setting cannot
be initialized safely or discovered. At connection startup, request:

- RF frequency `100,000,000 Hz` and sample rate `2,000,000 Hz`.
- Antenna A, gain index `0`, AGC enabled with a `-30 dBFS` set point, and
  cleared notch mask.
- Zero frequency correction, Bias-T off, reference output off, and HDR off
  where those controls are supported.

These are requests, not confirmed hardware state; they intentionally override
server command-line initial values. Do not send model/band-specific LNA or IFGR
values as generic defaults. Sample format remains selected by the server.

The UI then allows changing:

| Parameter | Command | UI behavior |
|---|---:|---|
| RF frequency (Hz) | `0x01` | Editable numeric entry; tuning step and arrow-key tuning |
| Sample rate (Hz) | `0x02` | Editable numeric entry; display requested rate and spectrum span |
| Gain mode / AGC | `0x22` | Toggle extended AGC; show that IF gain reduction is ignored while AGC is on |
| AGC set point (signed dBFS) | `0x23` | Editable signed value |
| LNA state | `0x20` | Editable state; valid values depend on model and RF band |
| IF gain reduction (dB) | `0x21` | Editable value; constrain to advertised IFGR limits; disable while AGC is on |
| Antenna input | `0x1F` | Offer only plausible inputs for the reported device; respect frequency limits |
| Notch mask | `0x24` | Individual toggles; translate broadcast notch to both broadcast and RF bits for cross-model compatibility |
| Bias-T | `0x25` | Toggle only when advertised |
| Reference output | `0x26` | Toggle only when advertised |
| HDR mode | `0x27` | Toggle for supported RSPdx/RSPdx-R2 hardware; warn that HDR requires 1 kHz to below 2 MHz |
| Frequency correction (PPM) | `0x05` | Editable signed value using the RTL-compatible command |
| Gain index | `0x0D` | Optional direct compatibility index, 0–28; display alongside LNA/IFGR when used |
| RTL-compatible gain mode | `0x03` | Optional advanced control; `0` automatic, `1` manual |
| RTL-compatible gain | `0x04` | Optional advanced control in tenths of a dB; server maps it to a gain index |

`0x03`/`0x04` RTL-compatible gain commands should be exposed only in an
advanced controls panel; they do not replace extended LNA/IFGR controls.
Extended AGC (`0x22`) is separate server state and is the reliable control
for manual-gain testing. The legacy Bias-T command `0x0E` has the same effect
as extended `0x25`; use `0x25` in the primary UI.
Without `RSP0`, support frequency, sample rate, RTL gain mode/gain, gain index,
frequency correction, and the confirmed RTL Bias-T command. Hide or disable
antenna, notch, reference output, HDR, LNA, IFGR, and AGC set point controls.

Some properties are informative or startup-only rather than live controls:
sample format is selected by the server at startup and has no setter command;
reference input is informational and has no command; tuner count does not
enable dual-tuner streaming. Clearly label these as such rather than presenting
disabled controls as missing features.

## Spectrum view

Produce a deliberately simple, relative-power spectrum from the incoming
complex IQ samples:

1. Decode pairs according to the negotiated format: unsigned I/Q bytes for
   format 1 (remove the 128 offset), or signed 16-bit host-order values for
   format 2.
2. Maintain a bounded rolling window of complex samples. Apply a Hann window,
   compute an FFT, and convert each bin to relative dBFS with a floor to avoid
   `log(0)`. Auto-scale the plot around the strongest bin so low-level 16-bit
   signals remain visible; report a near-zero stream separately.
3. Average a few consecutive power spectra to reduce flicker, then map bins
   into the available terminal columns and a fixed/auto-scaled row range.
4. Label the horizontal axis as offsets around the requested center
   frequency, spanning approximately `-sample_rate/2` to `+sample_rate/2`.
   Show center frequency, span, peak offset, and relative level.

This view is for quick signal-presence and tuning checks only. It is not
calibrated measurement equipment; display levels are relative and can be
affected by sample format, gain, decimation, clipping, and dropped stream
buffers. Do not call the plotted value absolute RF power.

## AM audio

Offer optional mono audio from the currently centered complex IQ stream. Use
an envelope detector, remove its DC carrier term, low-pass the result to
approximately 5 kHz, and resample to 48 kHz for the default PortAudio output
device. Audio starts muted and is toggled with `M`; an unavailable audio device
must produce a visible error without interrupting IQ display or controls.
Keep audio buffering bounded so audio playback cannot stall IQ reception.

## Interaction and safety

- Use a small, discoverable key map: `F` frequency, `S` sample rate, `G` gain
  controls, `A` antenna, `N` notches, `B` Bias-T, `R` reference output, `H`
  HDR, `Space` AGC, `M` AM audio, arrows for tuning/adjustment, `?` help, and
  `Q` quit.
- Confirm controls that can affect connected hardware or external equipment,
  especially Bias-T and reference output. Default them to off in the UI;
  never automatically enable them on connect.
- Validate input locally before sending. Use capability and frequency-limit
  metadata where available; explain model/band-dependent ranges the handshake
  cannot validate. A server rejection cannot be detected from this protocol.
- Queue commands rather than emitting bursts. Since receiver updates can block
  command processing for hundreds of milliseconds, show queued/sent state and
  keep the queue bounded. Coalesce repeated tuning-key changes before sending.
- Keep the requested values separate from capability metadata and measured
  stream statistics. On reconnect, reset unconfirmed requested values to
  unknown; the handshake does not report current configuration.

## Suggested implementation shape

Keep the first version small and consistent with the existing C++ test
client:

- Reuse its socket connection, exact-read, and `RSP0` parsing concepts, but
  separate transport, state/control, IQ decoding/spectrum, and terminal
  rendering into focused components.
- Use a terminal UI library already available in the build environment if
  practical; otherwise implement a minimal POSIX terminal input/redraw layer.
  Avoid adding a heavy GUI or DSP dependency for a text-only diagnostic view.
- Keep the IQ receive loop bounded and non-blocking with respect to rendering;
  use a bounded queue/ring buffer so a slow terminal cannot grow memory
  indefinitely.
- Add the executable as a separate test tool, leaving
  `rsptcp_test_client` behavior unchanged.

## First-draft build and use

The first implementation is `client/rsptcp_tui_tuner.cpp`, built as the
`rsptcp_tui_tuner` target and linked with the system Curses/ncurses and
PortAudio libraries.
From an existing CMake build directory:

```sh
cmake --build build --target rsptcp_tui_tuner
./build/rsptcp_tui_tuner [host [port]] [--bits 8|16]
```

The default endpoint is `127.0.0.1:1234`. The server must already be running
with extended mode enabled, or in RTL-compatible mode. When `RSP0` is absent,
the client uses the legacy controls and assumes 8-bit IQ; pass `--bits 16` if
the server was started with 16-bit output. Extended mode negotiates sample
format and rejects the `--bits` hint. On connection the client requests the
defaults supported by the active mode. Press `C` to edit frequency correction;
`B` requires explicit confirmation before enabling Bias-T.

## Acceptance criteria

- Connects to an extended-mode server and displays its capability metadata
  and negotiated sample format, or falls back to RTL legacy mode without
  losing the first four IQ bytes.
- Clearly distinguishes supported, unsupported, unknown, and locally
  requested values; never claims a command was applied without an
  acknowledgement.
- Can change every live parameter listed above using the correct five-byte
  command encoding, while continuing to consume the IQ stream.
- Shows a continuously updating text spectrum with correct center/span labels
  for both supported IQ formats.
- Can demodulate centered AM to muted-by-default mono audio without blocking
  IQ processing or terminal control.
- Handles partial TCP reads, terminal resize, invalid input, server disconnect,
  and clean exit without leaving terminal settings changed or worker threads
  running.
