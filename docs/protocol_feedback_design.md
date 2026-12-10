# Command Acknowledgements and IQ Gain Metadata Design

**Status:** Implemented for opt-in RSP extended-mode sessions.

The server and TUI client implement the version-1 envelope, `MODE_READY`,
correlated command acknowledgements, and `SYSTEM_GAIN` metadata. Current gain
telemetry is available only from the RSPdx-R2 `GainChange` callback; other
models omit the TLV and report unknown.

## Goals

- Let an opt-in client correlate each live control command with a success or
  failure result.
- Attach the receiver's latest measured system-gain value to each IQ batch.
- Leave existing RTL-compatible clients, extended-mode clients that do not opt
  in, and their raw IQ streams unchanged.
- Make the data framing extensible so later metadata and frame types do not
  require another incompatible stream format.

This design applies only to recognized RSP extended-mode sessions. Plain RTL
mode remains the existing 5-byte-command, raw-IQ protocol and does not gain
acknowledgements or metadata.

## Current behavior and implementation constraints

- The server sends the 12-byte `RTL0` structure and, when available, the
  45-byte `RSP0` structure, then starts with the raw IQ stream. Extended
  sessions advertise framed feedback; clients opt in with `0x28 1`.
- Raw commands remain fixed 5-byte records. After `MODE_READY`, framed
  `COMMAND` records return structured `COMMAND_ACK` results.
- IQ batches retain their sample bytes and gain snapshot; framed-mode batches
  also receive sequence numbers before queue overflow can drop them.
- `RspGainSettings` is requested/configured gain, not a measured system-gain
  reading. The RSPdx-R2 callback already receives SDRplay's `currGain` value
  and logs it; other receiver callbacks do not currently publish it.

The session writer serializes IQ and acknowledgement frames. `currGain` is
exported as the latest API-reported measured value; it is not calibrated RF
input power or the requested gain index.

## Negotiation and compatibility

Add capability bit `1 << 8` as `RSP_CAPABILITY_FRAMED_FEEDBACK`. It means the
server supports both framed IQ metadata and correlated command
acknowledgements:

```c
#define RSP_CAPABILITY_FRAMED_FEEDBACK (1U << 8)
```

Keep the existing 45-byte `RSP0` structure and its version unchanged; older
clients can ignore the new capability bit and continue using the current raw
stream.

A capable client opts in after reading `RSP0` by sending this existing-format
5-byte command:

| Opcode | Parameter | Meaning |
|---|---:|---|
| `0x28` | `0` | Stay in raw mode; no acknowledgement |
| `0x28` | `1` | Enter framed-feedback mode |

The client sends `0x28 1` only when the capability bit is present. The
transition is one-way for the lifetime of the connection; returning to raw
mode requires reconnecting. The `0x28` request itself is confirmed by a
`MODE_READY` frame rather than a command acknowledgement.

### Raw-to-framed boundary

The IQ stream starts immediately as it does today, so some raw bytes may
already be in flight when the client opts in. Define the boundary as follows:

1. The session's single output writer completes any raw IQ send already in
   progress.
2. On processing `0x28 1`, the server discards raw IQ batches still queued.
3. The server sends one complete `MODE_READY` frame.
4. Every subsequent server output is a framed record.

TCP ordering makes the `MODE_READY` frame an unambiguous transition point for
well-formed framed data. Until it arrives, the client continues consuming the
stream as raw IQ and retains bytes across reads. Since arbitrary IQ can contain
any byte sequence, the client must validate the full frame header, including
its CRC, before accepting a candidate `MODE_READY` marker. The 8-byte magic
and CRC make accidental detection extremely unlikely.

After sending `0x28 1`, the client waits for `MODE_READY` before sending any
framed command. This prevents ambiguity between the old and new incoming
command formats. The raw queue discard is an intentional discontinuity at the
transition. The first framed IQ batch starts a new IQ sequence at zero;
subsequent sequence gaps identify batches dropped by queue overflow.

## Framed record envelope

Every framed record starts with a fixed 28-byte header. All integers are
unsigned network byte order unless specified otherwise.

| Offset | Size | Field |
|---:|---:|---|
| 0 | 8 | Magic: ASCII `RSPFRAME` |
| 8 | 1 | Envelope version; currently `1` |
| 9 | 1 | Frame type |
| 10 | 2 | Flags; zero in version 1 |
| 12 | 2 | Header length, including this fixed header and extensions |
| 14 | 2 | Reserved; zero |
| 16 | 4 | Payload length in bytes |
| 20 | 4 | Sequence number |
| 24 | 4 | Header CRC-32C |

Header extensions use this TLV form, with no padding:

```text
Type:   uint16, big endian
Length: uint16, big endian
Value:  Length bytes
```

`header_length` is at least 28 and includes all TLVs. Version 1 limits it to
4096 bytes and the payload to 16 MiB. The CRC-32C uses the reflected
Castagnoli polynomial `0x82F63B78`, initial value `0xffffffff`, and final XOR
`0xffffffff`. It covers the entire header, including magic and TLVs, with
bytes 24–27 treated as zero. Receivers validate magic, version, lengths,
reserved bits, and CRC before processing a frame. Unknown TLVs and unknown
frame types are skipped using their declared lengths.

Frame sequence numbers are maintained independently for each direction and
frame type, starting at zero. The first `IQ_DATA` sequence is reset to zero
when framed mode is entered. Later `IQ_DATA` sequence numbers are assigned
when a sample batch enters the queue, before overflow can drop it; gaps
therefore identify dropped batches. `COMMAND` sequences follow client send
order, and `COMMAND_ACK` sequences follow acknowledgement order. Sequence
numbers wrap modulo 2^32. The `MODE_READY` sequence is zero.

### Frame types

| Type | Name | Direction | Payload |
|---:|---|---|---|
| `0x01` | `IQ_DATA` | Server to client | Raw IQ samples in the format negotiated in `RSP0` |
| `0x02` | `COMMAND_ACK` | Server to client | 16-byte acknowledgement payload |
| `0x03` | `MODE_READY` | Server to client | Empty; marks the raw-to-framed boundary |
| `0x20` | `COMMAND` | Client to server | 9-byte correlated command |

IQ payload bytes retain their current 8-bit/16-bit encoding and byte order.
The frame adds metadata without modifying or interleaving bytes inside a
sample batch.

### Initial IQ metadata: system gain

`IQ_DATA` headers may contain this extension:

| TLV type | Name | Value |
|---:|---|---|
| `0x0001` | `SYSTEM_GAIN` | Signed 32-bit system gain in tenths of a dB, big endian |

For example, `72.3 dB` is encoded as `723`. Omit this TLV when no valid
measurement is available; omission means unknown. Later metadata, such as
LNA state, IF gain reduction, AGC state, overload state, or temperature, uses
new TLV types and does not change this value's layout.

The receiver event callback updates a thread-safe measured-gain snapshot from
SDRplay's `currGain`. `IQSampleQueue` captures that snapshot when it queues a
sample batch, and the frame writer serializes it in that batch's header. The
value means the latest API-reported system gain at capture time; it may be
stale until the next gain-change event and is not a per-sample measurement.
Before implementation, verify which supported models emit a usable
`GainChange` event. If a model has no valid reading, omit the TLV rather than
deriving a measured value from requested `RspGainSettings`.

## Correlated commands and acknowledgements

In framed mode, every command—including existing RTL opcodes and RSP
opcodes—is carried in a `COMMAND` frame. Its 9-byte payload is:

| Payload offset | Size | Field |
|---:|---:|---|
| 0 | 4 | Request ID, nonzero unsigned 32-bit, strictly increasing |
| 4 | 1 | Existing command opcode |
| 5 | 4 | Existing command parameter, big endian |

The client increments request IDs monotonically and matches each
acknowledgement by ID. IDs must be nonzero and strictly greater than the last
nonzero ID received by the server; the server consumes an ID even when its
command is rejected. Reused or out-of-order IDs are rejected as
`INVALID_PARAMETER`. IDs do not wrap; reconnect before exhausting the 32-bit
space. Version 1 clients allow only one outstanding command; the server
processes a command and sends its acknowledgement before reading another
framed command. This keeps command and acknowledgement buffering bounded. No
5-byte command records are accepted after `MODE_READY`.

The 16-byte `COMMAND_ACK` payload is:

| Payload offset | Size | Field |
|---:|---:|---|
| 0 | 4 | Echoed request ID |
| 4 | 1 | Opcode |
| 5 | 1 | Result status |
| 6 | 2 | Reserved; zero |
| 8 | 4 | Result code |
| 12 | 4 | Detail, or zero when unused |

All multibyte acknowledgement fields are big endian.

Result statuses:

| Value | Name | Meaning |
|---:|---|---|
| `0` | `APPLIED` | Validation passed and the receiver API update returned success |
| `1` | `REJECTED` | Unsupported command/feature or invalid parameter; no update attempted |
| `2` | `FAILED` | Update was attempted but failed or timed out; resulting hardware state may be uncertain |

Result codes:

| Value | Name |
|---:|---|
| `0` | `NONE` |
| `1` | `UNKNOWN_COMMAND` |
| `2` | `UNSUPPORTED` |
| `3` | `INVALID_PARAMETER` |
| `4` | `RECEIVER_INACTIVE` |
| `5` | `HARDWARE_ERROR` |
| `6` | `UPDATE_TIMEOUT` |
| `7` | `INTERNAL_ERROR` |

`detail` carries the vendor API result code for `HARDWARE_ERROR` when
available; otherwise it is zero. An `APPLIED` acknowledgement means the
server-side update operation completed successfully according to the API. It
does not promise a calibrated or independently measured setting. The separate
`SYSTEM_GAIN` TLV reports the latest measured value available from the API.

Each structurally valid framed command receives exactly one acknowledgement,
including unknown opcodes and request ID zero (rejected as
`INVALID_PARAMETER`). Malformed frame envelopes terminate the connection.

## Server-side implementation

1. `CommandHandler` returns a structured result while retaining error logging.
   Parameter validation and receiver-update failures map to distinct ACK
   statuses and result codes.
2. The per-client framed-mode state and bounded pending result use the existing
   session loop as the only socket writer. It serializes
   `MODE_READY`, `COMMAND_ACK`, and `IQ_DATA` records so bytes cannot
   interleave. In version 1 it sends each ACK before reading another command.
3. Queued IQ batches carry their IQ sequence and optional gain snapshot;
   network headers are built outside the SDRplay sample callback.
4. System gain is initialized unknown and populated from the supported
   RSPdx-R2 `GainChange` callback. Models without a published reading omit the
   TLV.
5. The bounded command parser validates frame sizes and request IDs, parsing
   5-byte commands only until the mode-select command is received.

## Client-side implementation

1. The TUI automatically opts in only when `RSP0` advertises
   `RSP_CAPABILITY_FRAMED_FEEDBACK`; otherwise it preserves the raw behavior.
2. It scans and validates incoming raw bytes until `MODE_READY`, then uses the
   framed parser.
3. It sends one `COMMAND` frame at a time, waits for its ACK, and shows
   rejected/failed results. Request IDs are not wrapped.
4. It displays `SYSTEM_GAIN` as API-reported gain, or `unknown` when omitted.
5. It treats disconnects, malformed headers, CRC errors, oversize lengths, and
   unsupported envelope versions as explicit errors. Unknown frame types and
   TLVs are skipped after length validation.

## Compatibility, rollout, and verification

- No capability bit: client remains in current raw mode; server never emits
  framed data or ACKs.
- Capability present but client does not send `0x28 1`: current raw behavior
  continues unchanged.
- Opted-in framed mode: both directions use `RSPFRAME` after `MODE_READY`;
  current RTL and RSP opcodes keep their existing parameter meanings.
- RTL-only/legacy sessions do not opt in and receive no extension behavior.
- `RSP0` remains version 1 because the change is capability-negotiated and
  additive. The envelope has its own version field.

Regression tests cover CRC-32C, fragmented frame parsing, malformed headers,
opt-in negotiation, `MODE_READY`, IQ framing, measured-gain metadata, applied
and rejected command acknowledgements, duplicate IDs, and unknown opcodes.
Further coverage should include old raw clients, raw bytes containing partial
magic, queue overflow and sequence gaps, both sample formats, and disconnect
during a command or frame.

## Remaining verification

- Verify `currGain` event behavior and units on every supported receiver model;
  currently only the RSPdx-R2 callback publishes this telemetry.
- Confirm that tenths of a dB are sufficient for the exported system-gain
  precision. The API's current log output is already rounded to one decimal
  place.
- Framed mode is opt-in and one-way for each connection. The transition
  intentionally discards queued raw batches; framed IQ sequence numbering
  starts at zero after this boundary.
