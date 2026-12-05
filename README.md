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

## Usage

Start the server with defaults:

```sh
./build/rsptcpsrv2
```

By default, the server listens on `127.0.0.1:1234`, uses the first detected
device, tunes to 100 MHz, requests a 2 MHz sample rate, and streams 8-bit I/Q
samples.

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
| `-f HZ` | Initial center frequency in hertz (default: `100000000`) |
| `-s HZ` | Initial sample rate in samples per second (default: `2000000`) |
| `-b BITS` | I/Q sample depth: `8` or `16` (default: `8`) |
| `-n COUNT` | Maximum queued sample buffers (default: `500`) |
| `-P INPUT` | Initial antenna input: `0` (A), `1` (B), or `2` (Hi-Z) |
| `-T` | Enable Bias-T at startup |
| `-R` | Enable reference-clock output at startup |
| `-A` | Enable AM notch at startup |
| `-B` | Enable broadcast notch at startup |
| `-D` | Enable DAB notch at startup |
| `-F` | Enable RF notch at startup |
| `-E` | Enable RSP extended mode (default: `rtl_tcp` compatibility mode) |
| `-v` | Enable verbose/debug output |
| `-h` | Display command-line help |

Hardware-specific options are applied only when supported by the selected RSP
model. Sample-rate support is hardware-dependent; rates below 2 MHz use RSP
decimation.

## Network protocol

The server sends the `rtl_tcp`-compatible dongle information structure after a
client connects, followed by I/Q sample data. In extended mode, it also sends
an RSP capability structure and accepts additional RSP commands.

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

The current project version is 0.0.3. Gain behavior varies by model and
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
