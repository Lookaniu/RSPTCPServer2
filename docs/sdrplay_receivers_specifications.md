# SDRplay Receivers Specification Comparison

All SDRplay receivers share a receive-only Mirics chipset architecture (MSi001/MSi2500) supporting up to 10 MHz of real-time visible bandwidth across Windows, macOS, Linux, and Raspberry Pi.

## Currently Active Models

| Parameter | RSP1B | RSPdx-R2 | RSPduo | nRSP-ST |
|---|---|---|---|---|
| **Production Status** | Current | Current | Current | Current |
| **Tuner Architecture** | Single tuner | Single tuner | Dual independent tuners | Single tuner + built-in host computer |
| **Frequency Coverage** | 1 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz |
| **Max Visible Bandwidth** | 10 MHz | 10 MHz | 10 MHz (single) / 2 × 2 MHz (dual) | 10 MHz (Full IQ) / 192 kHz (IQ Lite) |
| **ADC Resolution** | 14-bit (<2 MHz); 12/10/8-bit above | 14-bit (<2 MHz); 12/10/8-bit above | 14-bit (<2 MHz); 12/10/8-bit above | 14-bit (<2 MHz); 12/10/8-bit above |
| **TCXO Stability** | ±0.5 ppm | ±0.5 ppm | ±0.5 ppm | ±0.5 ppm |
| **Antenna Ports** | 1 × 50Ω SMA | 2 × 50Ω SMA, 1 × 50Ω BNC (up to 200 MHz) | 2 × 50Ω SMA, 1 × High-Z (1 kHz – 30 MHz) | 2 × 50Ω SMA, 1 × 50Ω BNC (up to 200 MHz) |
| **Bias-T Power** | 4.7V (max 100 mA) | 4.7V (max 100 mA) on SMA B | 4.7V (max 100 mA) on SMA B | 4.7V (max 100 mA) on SMA B |
| **Preselection Filters** | 11 built-in | 12 built-in (adds <500 kHz LPF) | 11 built-in per tuner | 12 built-in (adds <500 kHz LPF) |
| **Notch Filters** | MW, FM, DAB (software-selectable) | MW, FM, DAB (software-selectable) | MW, FM, DAB (software-selectable) | MW, FM, DAB (software-selectable) |
| **HDR Mode (<2 MHz)** | No | Yes (enhanced LF/MF dynamic range) | No | Yes (enhanced LF/MF dynamic range) |
| **External Clock I/O** | None | 24 MHz reference input | 24 MHz reference input & output | 24 MHz reference input |
| **Host Interface** | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) | Ethernet, Wi-Fi, USB 2.0 (Type-B) |
| **Power Source** | USB bus-powered | USB bus-powered | USB bus-powered | External 5.1V / 3A DC (USB-C PSU included) |
| **Enclosure** | Black painted steel | Black painted steel | Black painted steel | Black painted steel |
| **Dimensions & Weight** | 95 × 80 × 30 mm / 315 g | 113 × 94 × 35 mm / 340 g | 95 × 80 × 30 mm / 315 g | 200 × 105 × 40 mm / 800 g |

## Discontinued Legacy Models

| Parameter | RSP1 | RSP1A | RSP2 | RSP2pro | RSPdx |
|---|---|---|---|---|---|
| **Production Status** | Discontinued | Discontinued (replaced by RSP1B) | Discontinued (replaced by RSPdx) | Discontinued (replaced by RSPdx) | Discontinued (replaced by RSPdx-R2) |
| **Tuner Architecture** | Single tuner | Single tuner | Single tuner | Single tuner | Single tuner |
| **Frequency Coverage** | 10 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz | 1 kHz – 2 GHz |
| **Max Visible Bandwidth** | 10 MHz | 10 MHz | 10 MHz | 10 MHz | 10 MHz |
| **ADC Resolution** | 12-bit | 14-bit (<2 MHz) | 12-bit | 12-bit | 14-bit (<2 MHz) |
| **TCXO Stability** | ±10 ppm (crystal) | ±0.5 ppm | ±0.5 ppm | ±0.5 ppm | ±0.5 ppm |
| **Antenna Ports** | 1 × 50Ω SMA | 1 × 50Ω SMA | 2 × 50Ω SMA, 1 × High-Z (up to 30 MHz) | 2 × 50Ω SMA, 1 × High-Z (up to 30 MHz) | 2 × 50Ω SMA, 1 × 50Ω BNC (up to 200 MHz) |
| **Bias-T Power** | None | 4.7V (max 100 mA) | 4.7V (max 100 mA) on SMA B | 4.7V (max 100 mA) on SMA B | 4.7V (max 100 mA) on SMA B |
| **Preselection Filters** | 8 built-in | 11 built-in | 10 built-in | 10 built-in | 12 built-in (adds <500 kHz LPF) |
| **Notch Filters** | None | MW, FM, DAB | MW, FM | MW, FM | MW, FM, DAB |
| **HDR Mode (<2 MHz)** | No | No | No | No | Yes |
| **External Clock I/O** | None | None | 24 MHz reference input & output | 24 MHz reference input & output | 24 MHz reference input |
| **Host Interface** | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) | USB 2.0 (Type-B) |
| **Power Source** | USB bus-powered | USB bus-powered | USB bus-powered | USB bus-powered | USB bus-powered |
| **Enclosure** | Unshielded plastic | RF-coated plastic | RF-coated plastic | Rugged metal | Black painted steel |
