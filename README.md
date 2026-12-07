# RSP TCP Server 2

RSP TCP Server 2 streams I/Q samples from SDRplay RSP receivers over TCP. It
implements the `rtl_tcp` command and handshake conventions, with optional
RSP-specific capabilities and controls.

The project is a fork of `rsp_tcp` by F4FHH Nicolas and is maintained by
Lookaniu.

## Features

- Stream 8-bit unsigned or 16-bit signed I/Q samples.
- Control frequency, sample rate, gain, and frequency correction using
  `rtl_tcp`-compatible commands.
- Optionally expose RSP-specific capabilities and controls, including antenna,
  gain, AGC, notch, Bias-T, reference-clock, and HDR settings.
- Select an RSP device and configure initial receiver settings from the
  command line.

## Requirements

- Linux
- CMake 3.12 or later
- A C compiler and Make
- spdlog C++ logging library
- SDRplay API development files, version 3.15 or later
- An SDRplay RSP receiver supported by the installed SDRplay API

Install the SDRplay API and development files using the
[official SDRplay downloads](https://www.sdrplay.com/downloads/).

## Build and install

From the repository root:

```sh
cmake -S . -B build
cmake --build build --parallel
```

To install the executable system-wide:

```sh
sudo cmake --install build
```

The executable is named `rsptcpsrv2`.

### Run as a systemd service

The included systemd unit expects the executable at `/usr/local/bin/rsptcpsrv2`
and runs it as the unprivileged `rsptcpsrv2` account. Create that account and a
dedicated log directory:

```sh
sudo useradd --system --no-create-home --shell /usr/sbin/nologin rsptcpsrv2
sudo install -d -m 0750 -o rsptcpsrv2 -g rsptcpsrv2 /var/local/log/rsptcpsrv2
```

Ensure this account has access to the installed SDRplay API and receiver. Then
install and enable the unit:

```sh
sudo install -D -m 0644 systemd/rsptcpsrv2.service /etc/systemd/system/rsptcpsrv2.service
sudo systemctl daemon-reload
sudo systemctl enable --now rsptcpsrv2
```

The application writes its rotating log to
`/var/local/log/rsptcpsrv2/rsptcpsrv2.log`. Check the service with
`systemctl status rsptcpsrv2`.

## Usage

Start the server with defaults:

```sh
./build/rsptcpsrv2
```

By default, the server listens on `127.0.0.1:1234`, uses the first detected
device, tunes to 100 MHz, requests a 2 MHz sample rate, and streams 8-bit I/Q
samples using the new `NetworkServer` implementation. The receiver starts at
the lowest gain-table setting (index 0). For NetworkServer, `-d` selects a
device from SDRplay's available-device list, and the server chooses the
receiver implementation from that device's reported model (currently RSP2 and
RSPdx-R2). Use `--legacy-server` to select the legacy `rsp_tcp.c`
implementation.

Example: listen on all IPv4 interfaces, use device 1, and enable RSP extended
mode:

```sh
./build/rsptcpsrv2 -a 0.0.0.0 -d 1 -E
```

### Command-line options

| Option | Description |
|---|---|
| `-l PATH` | Log file path (default: `rsptcpsrv2.log`); log files rotate at 5 MB, keeping 3 files |
| `-a ADDRESS` | Listen address (default: `127.0.0.1`) |
| `-p PORT` | TCP port (default: `1234`) |
| `-d DEVICE` | Device number, starting at `1` (default: first detected device) |
| `-f HZ` | Initial center frequency in hertz, from `1000` to `2000000000` (default: `100000000`) |
| `-s HZ` | Initial sample rate in samples per second (default: `2000000`) |
| `-b BITS` | I/Q sample depth: `8` or `16` (default: `8`) |
| `-n COUNT` | Maximum queued sample buffers (default: `500`) |
| `-P INPUT` | Initial antenna input: `0` (A), `1` (B), or `2` (Hi-Z) |
| `-T` | Enable Bias-T at startup |
| `-R` | Enable reference-clock output at startup |
| `-H` | Enable HDR mode at startup (NetworkServer only; RF frequency must be at least 1 kHz and below 2 MHz; supported on RSPdx/RSPdx-R2) |
| `-A` | Enable AM notch at startup |
| `-B` | Enable broadcast notch at startup |
| `-D` | Enable DAB notch at startup |
| `-F` | Enable RF notch at startup |
| `-E` | Enable RSP extended mode (default: `rtl_tcp` compatibility mode) |
| `-N` | Select the `NetworkServer` implementation (default; retained as an explicit compatibility flag) |
| `-L`, `--legacy-server` | Select the legacy `rsp_tcp.c` implementation |
| `--dummy-receiver` | Use synthetic I/Q samples for network/protocol testing (NetworkServer only; no SDRplay device required) |
| `-v` | Enable verbose/debug output |
| `-h` | Display command-line help |

To test the network protocol without an SDRplay receiver, start the dummy
server and connect the test client:

```sh
./build/rsptcpsrv2 --dummy-receiver
./build/rsptcp_test_client 127.0.0.1 1234 4096 8
```

The test client can also send one or more five-byte control commands after
validating the header, then continue checking the IQ stream. Repeat
`--command ID PARAMETER` for each command; IDs and parameter meanings are
listed in the [network protocol reference](docs/network_protocol.md). For
example, send a new frequency and sample rate:

```sh
./build/rsptcp_test_client 127.0.0.1 1234 4096 8 \
  --command 1 101000000 --command 2 2048000
```

Use the RSP command IDs only when the server is running with `-E`. Parameters
are decimal integers; negative values are accepted for signed parameters.

The test client waits up to 30 seconds for the header and requested I/Q data by
default; its optional final argument sets a different timeout in milliseconds.
After receiving the requested data, the client reports completion and
disconnects. The server remains running and returns to waiting for another
client, logging when the client session ends and the receiver stops.

Hardware-specific options are applied only when supported by the selected RSP
model. Sample-rate support is hardware-dependent; rates below 2 MHz use RSP
decimation.

## Network protocol

The server sends the `rtl_tcp`-compatible dongle information structure after a
client connects, followed by I/Q sample data. In `NetworkServer` mode, inbound
five-byte control commands are buffered and dispatched as they arrive. Standard
frequency, sample-rate, gain, frequency-correction, and Bias-T controls are
supported; `-E` enables RSP-specific antenna, gain, AGC, notch, Bias-T,
reference-output, and HDR commands. The `NetworkServer` currently sends only
the RTL-TCP dongle information structure; use the legacy server path when a
client requires the RSP extended-capability handshake.

See the [network protocol reference](docs/network_protocol.md) for wire
formats, command IDs, sample encoding, model-specific behavior, and proposed
future protocol enhancements. The proposed acknowledgement/framing extension
described there is not implemented in the current server.

## Compatibility and limitations

- The server handles one client connection at a time.
- RTL-compatible commands are mapped to SDRplay controls. Some RTL commands
  have no equivalent in this server and are ignored; see the protocol
  reference.
- RSP extended commands require `-E` and a recognized device model.
- The default listener is loopback-only. Choose another listen address only
  when remote access is intended and appropriately controlled.
- This project targets Linux and depends on the SDRplay API runtime.

## Release

The current project version is 0.0.4. Gain behavior varies by model and
frequency band. See the [changelog](Changelog.md) for version history.

## License and acknowledgements

This project is licensed under the
[GNU General Public License, version 3](LICENSE).

The project builds on work and ideas from:

- The Original [repository](https://github.com/SDRplay/RSPTCPServer) it was forked from .
- The [Osmocom rtl-sdr project](https://github.com/osmocom/rtl-sdr), including
  the original `rtl_tcp` implementation.
- [Thierry Leconte's airspy_tcp](https://github.com/TLeconte/airspy_tcp).
- [Tony Hoyle's SDRplay project](https://github.com/TonyHoyle/sdrplay).
