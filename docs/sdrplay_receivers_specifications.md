# SDRplay Receivers Specification Comparison (Verified & Enhanced)

*Revised December 2026. Checked against SDRplay's own datasheets (RSP1 V1.45/V3, RSP1A V2.3, RSP2/RSP2pro V2.2, RSPduo, RSP1B V1.0, RSPdx-R2 V1.0, nRSP-ST V2.2) and reseller listings. Corrections to the original are listed at the end.*

All SDRplay RSPs are **receive-only** SDRs covering up to 2 GHz with up to **10 MHz of visible bandwidth** (2–10.66 MSPS sample rate), supported on Windows, macOS, Linux and Raspberry Pi through SDRplay's free **SDRuno** (Windows) and **SDRconnect** (Windows/macOS/Linux) software plus a documented API.

> **Chipset note:** The early models (RSP1 and its successors) are built on the Mirics MSi001 tuner + MSi2500 ADC/USB pair. SDRplay does **not** publish which silicon its current models (RSP1B, RSPdx-R2, RSPduo, nRSP-ST) use, so the original claim that *all* models share the same Mirics chipset is unconfirmed for current products.

---

## Currently Active Models

| Parameter | RSP1B | RSPdx-R2 | RSPduo | nRSP-ST |
|---|---|---|---|---|
| **Launched** | Feb 2024 (replaces RSP1A) | May 2024 (replaces RSPdx) | 2018 (approx.) | Nov 27, 2024 |
| **Positioning** | Entry level | HF / MW / LW DXing | Dual-tuner, diversity, scientific | Plug-and-play networked remote receiver |
| **Tuner Architecture** | Single tuner | Single tuner | Dual independent tuners | Single tuner (RSPdx-R2-class receiver) + built-in Raspberry Pi–based host |
| **Frequency Coverage** | 1 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz |
| **Max Visible Bandwidth** | 10 MHz | 10 MHz | 10 MHz (single tuner) / 2 × 2 MHz (dual tuner) | 10 MHz in all network modes (see network modes table) |
| **ADC Resolution** | 14-bit native at 2–6.048 MSPS; 12/10/8-bit at higher rates | Same | Same | Same |
| **Reference (TCXO)** | 0.5 ppm, trimmable to 0.01 ppm | 0.5 ppm, trimmable to 0.01 ppm | 0.5 ppm, trimmable to 0.01 ppm | 0.5 ppm (−30 to +85 °C) |
| **Antenna Ports** | 1 × 50 Ω SMA | Ant A: 50 Ω SMA; Ant B: 50 Ω SMA; Ant C: 50 Ω BNC (1 kHz – 200 MHz) | Tuner 1: 50 Ω SMA + 1 kΩ balanced High-Z (1 kHz – 30 MHz, screw terminal); Tuner 2: 50 Ω SMA | Ant A/B: 50 Ω SMA; Ant C: 50 Ω BNC (1 kHz – 200 MHz); 40 dB unselected-port isolation |
| **Bias-T Power** | 4.7 V @ 100 mA | 4.7 V @ 100 mA (Ant B only) | 4.7 V @ 100 mA (Tuner 2 port only) | 4.7 V @ 100 mA max (Ant B only) |
| **Preselection Filters** | 11 | 12 (adds 500 kHz LPF) | 11 on both SMA ports; High-Z: 0–2 MHz or 0–30 MHz LPF | 12 (adds 500 kHz LPF) |
| **Notch Filters** | MW, FM, DAB | MW, FM, DAB (all inputs) | MW, FM, DAB (SMA ports) | MW, FM, DAB |
| **HDR Mode (<2 MHz)** | No | Yes | No | Not listed on datasheet (expected from RSPdx-R2 receiver; check firmware notes) |
| **External Clock (24 MHz, MCX)** | None | Input | Input & output | Input |
| **Host Interface** | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) | Gigabit Ethernet, Wi-Fi 2.4/5 GHz (802.11b/g/n/ac), USB 2.0 Type-B (USB and Ethernet not simultaneously) |
| **Power Source** | USB bus-powered | USB bus-powered | USB bus-powered | External 5.1 V / 3 A via USB-C (PSU included); no PoE |
| **Typical Current** | 185 mA (excl. bias-T) | 120 mA <60 MHz / 190 mA >60 MHz | 180 mA single / 280 mA dual tuner | 490 mA (USB) / 600 mA (Ethernet) / 500 mA (Wi-Fi) |
| **Max Input Power** | 0 dBm continuous, +10 dBm short | 0 dBm continuous, +10 dBm short | — | 0 dBm continuous, +10 dBm burst |
| **Enclosure** | Black painted steel | Black painted steel | Black painted steel | Black metal, fanless |
| **Dimensions / Weight** | 98 × 94 × 35 mm / 315 g | 113 × 94 × 35 mm / 315 g | 98 × 94 × 33 mm / 315 g | 200 × 105 × 40 mm / 800 g |

## Discontinued Legacy Models

| Parameter | RSP1 | RSP1A | RSP2 | RSP2pro | RSPdx |
|---|---|---|---|---|---|
| **Launched (approx.)** | 2014 | 2017 | 2016 | 2017 | 2020 |
| **Replaced by** | RSP1A | RSP1B | RSPdx | RSPdx | RSPdx-R2 |
| **Tuner Architecture** | Single tuner | Single tuner | Single tuner | Single tuner | Single tuner |
| **Frequency Coverage** | 10 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz overall (SMA ports 1.5 MHz – 2 GHz; High-Z 1 kHz – 30 MHz) | Same as RSP2 | 1 kHz – 2 GHz |
| **Max Visible Bandwidth** | 10 MHz | 10 MHz | 10 MHz | 10 MHz | 10 MHz |
| **ADC Resolution** | 12-bit (10.4 ENOB) | 14-bit at 2–6.048 MSPS; 12/10/8-bit above | 12-bit class (10.4 ENOB @ 8 MSPS) | Same as RSP2 | 14-bit at 2–6.048 MSPS; 12/10/8-bit above |
| **Reference** | Crystal, 10 ppm max tolerance | 0.5 ppm TCXO | 0.5 ppm TCXO | 0.5 ppm TCXO | 0.5 ppm TCXO |
| **Antenna Ports** | 1 × 50 Ω SMA | 1 × 50 Ω SMA | Port A/B: 50 Ω SMA; 1 kΩ balanced High-Z (1 kHz – 30 MHz) | Same as RSP2 | Ant A/B: 50 Ω SMA; Ant C: 50 Ω BNC (up to 200 MHz) |
| **Bias-T Power** | None | 4.7 V @ 100 mA | 4.7 V @ 100 mA (Port B) | 4.7 V @ 100 mA (Port B) | 4.7 V @ 100 mA (Ant B) |
| **Preselection Filters** | 8 | 11 | 10 (SMA ports) + 30 MHz LPF on High-Z | Same as RSP2 | 12 (adds 500 kHz LPF) |
| **Notch Filters** | None | MW, FM, DAB | MW, FM | MW, FM | MW, FM, DAB |
| **HDR Mode (<2 MHz)** | No | No | No | No | Yes |
| **External Clock (24 MHz)** | None | None | Input & output (MCX) | Input & output (MCX) | Input |
| **Host Interface** | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) |
| **Typical Current** | 120–175 mA | 185 mA | 170 mA | 170 mA | — |
| **Enclosure** | Plastic (no internal RF shield) | Plastic | RF-shielded plastic | Black painted steel | Black painted steel |
| **Dimensions / Weight** | 95 × 80 × 30 mm / 110 g | 98 × 88 × 34 mm / 110 g | 98 × 86 × 32 mm / 112 g | 99 × 87 × 33 mm / 296 g | 113 × 94 × 35 mm / 315 g |

---

## ADC Resolution vs Sample Rate (all 14-bit models)

The original table described the 14-bit mode as applying "below 2 MHz". It actually depends on **sample rate**, not tuned frequency:

| Sample rate | Effective ADC resolution |
|---|---|
| 2 – 6.048 MSPS | 14-bit (native) |
| 6.048 – 8.064 MSPS | 12-bit |
| 8.064 – 9.216 MSPS | 10-bit |
| > 9.216 MSPS (up to 10.66) | 8-bit |

Practical takeaway: for best dynamic range, keep the sample rate at or below ~6 MSPS (≈5 MHz usable span) unless you need the full 10 MHz view.

## IF Bandwidths and Modes (all models)

IF bandwidths (3 dB): 200 kHz, 300 kHz, 600 kHz, 1.536 MHz, 5, 6, 7 and 8 MHz. Zero-IF works with all bandwidths; Low-IF is available at ≤1.536 MHz.

## Front-End Preselection Filters

| Model | Low pass | Band pass | High pass |
|---|---|---|---|
| RSP1 | 12 MHz | 12–30, 30–60, 60–120, 120–250, 250–420, 420–1000 MHz | 1000 MHz |
| RSP2 / RSP2pro | 12 MHz | 12–30, 30–60, 60–120, 120–250, 250–300, 300–380, 380–420, 420–1000 MHz | 1000 MHz |
| RSP1A / RSP1B / RSPduo | 2 MHz | 2–12, 12–30, 30–60, 60–120, 120–250, 250–300, 300–380, 380–420, 420–1000 MHz | 1000 MHz |
| RSPdx / RSPdx-R2 / nRSP-ST | 500 kHz, 2 MHz | Same 9 bands as RSP1A | 1000 MHz |

## Notch Filter Attenuation

| Model | FM | MW | DAB |
|---|---|---|---|
| RSP1A / RSP1B | >50 dB, 85–100 MHz | >30 dB, 660–1550 kHz | >30 dB, 165–230 MHz |
| RSPdx-R2 | >30 dB 77–115 MHz; >50 dB 85–107 MHz | >15 dB 400–1650 kHz; >30 dB 500–1530 kHz; >40 dB 540–1490 kHz | >20 dB 155–235 MHz; >30 dB 160–230 MHz |
| RSPduo | (similar to RSPdx-R2) | >30 dB 500–1530 kHz; >40 dB 540–1490 kHz | >20 dB 155–235 MHz; >30 dB 160–230 MHz |
| RSP2 / RSP2pro | >50 dB, 80–100 MHz | >30 dB, 680–1550 kHz | — |

## Typical Noise Figures (datasheet values)

| Frequency | RSP1 | RSP1A | RSP1B | RSPdx-R2 / nRSP-ST | RSP2 (max gain) |
|---|---|---|---|---|---|
| 300 kHz | — | 35 dB | 22 dB | 19 dB | — |
| 2 MHz | — | 18 dB | 18 dB | 18 dB | — |
| 12 MHz | — | 15 dB | 15 dB | 17 dB | — |
| 40 MHz | 12.0 dB | 15 dB | 15 dB | 15 dB | 1.5 dB |
| 55 MHz | — | 16 dB | 5.3 dB | — | — |
| 100 MHz | 4.5 dB | 3.3 dB | 3.3 dB | 2.6 dB | 1.5 dB |
| 200 MHz | 4.5 dB | 3.3 dB | 3.3 dB | 2.1 dB | 1.9 dB |
| 660 MHz | — | 3.6 dB | 3.6 dB | 3.1 dB | — |
| 1500 MHz | — | 5.0 dB | 5.0 dB | 4.4 dB | — |
| 1800 MHz | 4.0 dB | — | 6.3 dB | 5.0 dB | 4.0 dB |

The RSP1B's gains over the RSP1A are concentrated below 1 MHz, at 3.5–5.5 MHz, 50–60 MHz and 250–320 MHz. Note that datasheets use different gain settings and test conditions, so cross-generation comparisons are indicative only.

## HDR Mode (RSPdx, RSPdx-R2)

High Dynamic Range mode improves intermodulation performance and reduces spurious responses below 2 MHz. It requires SDRuno or SDRconnect and is available in the 0–500 kHz, 0–1750 kHz, 2200 m, 630 m, 160 m, LW, MW, NDBL and NDBH bands. The R2 revision further improves noise below 1 MHz and dynamic range below 2 MHz in both normal and HDR modes.

## nRSP-ST Network Details

| Item | Specification |
|---|---|
| Compute engine | 64-bit quad-core SoC @ 1.5 GHz (Raspberry Pi compute module class), ≥1 GB LPDDR4-3200, ≥8 GB eMMC |
| **Full IQ mode** | Full visible bandwidth (up to 10 MHz) over high-speed LAN; same functionality as USB |
| **IQ Lite mode** | IQ data for individual channels up to 192 kHz wide (e.g. digital decoding on the client), still with up to 10 MHz spectrum display |
| **Compact mode** | Server-side demodulation; compressed AM/FM/SSB/CW audio + spectrum display for slow WAN links |
| Clients | SDRconnect (Windows, macOS, Linux) or built-in web server (any modern browser incl. iOS/Android); WebSocket API for third-party apps |
| Multi-user | Multiple simultaneous clients, mixed connection modes |
| Recording | IQ and audio recording to a NAS on the LAN |
| Notes | No PoE (an external PoE-to-USB-C splitter can be used); fanless for continuous duty; firmware-upgradable |

## Quick Selection Guide

- **RSP1B** – cheapest way in; one antenna, general coverage.
- **RSPdx-R2** – best single-tuner choice for LF/MW/HF DXing (HDR mode, 500 kHz LPF, three antenna inputs).
- **RSPduo** – two independent tuners for diversity reception, phase-coherent work, or monitoring two separate 2 MHz bands at once.
- **nRSP-ST** – remote/unattended stations where you want the receiver at the antenna site and access over LAN or internet without maintaining a separate PC.

---

## Corrections to the Original Document

1. **ADC 14-bit condition** – depends on sample rate (2–6.048 MSPS), not "<2 MHz".
2. **RSP1B dimensions** – 98 × 94 × 35 mm (was 95 × 80 × 30 mm, which are RSP1 figures).
3. **RSPdx-R2 weight** – 315 g (was 340 g).
4. **RSPduo dimensions** – 98 × 94 × 33 mm (was 95 × 80 × 30 mm). The High-Z port is 1 kΩ balanced on Tuner 1; the bias-T is on the Tuner 2 SMA port (not "SMA B").
5. **nRSP-ST bandwidth** – the 192 kHz figure is the **per-channel IQ width in IQ Lite mode**, not the visible bandwidth; all modes give up to 10 MHz of spectrum display.
6. **nRSP-ST HDR** – not listed on the V2.2 datasheet; marked as unconfirmed rather than "Yes".
7. **RSP2 / RSP2pro coverage** – the 50 Ω SMA ports are specified from 1.5 MHz; 1 kHz coverage is via the High-Z port. RSP2pro enclosure is black painted steel.
8. **RSP2 notch filters** – MW and FM only (confirmed); RSP2 filter count is 10 on the SMA ports.
9. **RSP1 reference** – crystal with 10 ppm maximum tolerance (confirmed).
10. **Chipset statement** – Mirics MSi001/MSi2500 is documented for older units only; unconfirmed for current models.
11. **Added** – launch dates, current draw, weights, noise figures, filter band edges, notch attenuation, HDR bands, nRSP-ST compute/network details.

*Launch years marked "approx." and the RSPduo notch FM figure were not confirmed against a datasheet.*
