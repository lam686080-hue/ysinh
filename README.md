# Real-Time PPG Heart Rate & SpO2 Monitor (STM32 + MQTT)

Embedded patient monitoring system built around **STM32F103C8T6**, **MAX30102** optical PPG sensor, **2.4" ILI9341 SPI TFT** (DMA-accelerated), and **ESP-01** Wi-Fi module streaming real-time heart rate (BPM), blood oxygen (SpO2), and PPG waveform data to a web dashboard over **MQTT**.

![Live Demo](docs/demo.gif)

| Local TFT Display (2.4" ILI9341) | Remote Web Dashboard (MQTT over WSS) |
| :---: | :---: |
| ![TFT Display Demo](docs/tft_demo.jpg) | ![Web Dashboard Demo](docs/web_dashboard.jpg) |

## System Architecture

![System Block Diagram](docs/block_diagram.png)

## Key Features

- **25 Hz PPG Acquisition**: MAX30102 configured at 100 Hz with 4x sample averaging (25 Hz effective, 18-bit resolution) over **Hardware I2C1** (100 kHz).
- **Signal Processing**: DC tracking + cascaded 1st-order band-pass filter (0.5–4.5 Hz), adaptive refractory peak detection with outlier rejection, and cycle-based peak-to-peak Ratio-of-Ratios SpO2 estimation (`110 - 25 * R`, non-clinical prototype).
- **Smooth Local UI**: 320x240 ILI9341 driven via **SPI1 (8 Mbps) + DMA** with auto-scaled PPG waveform plotting and finger-removal detection.
- **Non-Blocking Wi-Fi & MQTT**: Interrupt-driven 1024-byte UART1 ring buffer and non-blocking AT/MQTT v3.1.1 state machine on ESP-01 publishing compact JSON telemetry (`b`, `s`, `f`, `w`) to `broker.emqx.io`.
- **Zero-Dependency Web Monitor**: Single-file HTML5 Canvas client (`web/index.html`) subscribing via MQTT over WebSocket (`wss://broker.emqx.io:8084/mqtt`).

## Hardware Design & Pinout

| Peripheral | Interface | STM32F103C8T6 Pins | Notes |
| :--- | :--- | :--- | :--- |
| **MAX30102** | Hardware I2C1 (100 kHz) | `PB6` (SCL), `PB7` (SDA), `PB5` (INT) | 3.3V supply, external pull-ups |
| **ILI9341 2.4" TFT** | SPI1 (8 Mbps) + DMA1 Ch3 | `PA5` (SCK), `PA7` (MOSI), `PA4` (CS), `PA2` (DC), `PA3` (RST) | 16-bit RGB565 |
| **ESP-01 (Wi-Fi)** | USART1 (115200 bps) | `PA9` (TX), `PA10` (RX) | AT firmware, 2.4 GHz Wi-Fi |
| **Indicators** | GPIO Output | `PA0` (LED), `PA1` (Buzzer) | Beat feedback |

![Assembled Hardware PCB](docs/hardware_assembled.jpg)

| Schematic | PCB Layout |
| :---: | :---: |
| ![Schematic](docs/schematic.png) | ![PCB Layout](docs/pcb_layout.png) |

## Repository Structure

```text
.
├── firmware/           # STM32CubeIDE project (HAL + CubeMX .ioc)
│   └── Core/
│       ├── Inc/        # app_config.example.h, driver & UI headers
│       └── Src/        # main.c, max30102.c, filter.c, ili9341.c, ui_tft.c, esp01.c
├── hardware/           # KiCad schematic, PCB layout, PDF, and Gerber files
├── web/                # Real-time MQTT WebSocket dashboard (index.html)
└── docs/               # Block diagram, hardware photos, and demo media
```

## Quick Start

1. **Configure Wi-Fi & MQTT**: Copy `firmware/Core/Inc/app_config.example.h` to `firmware/Core/Inc/app_config.h` (git-ignored) and set your 2.4 GHz Wi-Fi SSID, password, and MQTT topic.
2. **Build & Flash**: Open `firmware/` in **STM32CubeIDE**, build, and flash to the STM32F103C8T6 via ST-Link.
3. **Monitor Live Data**: Wait for `MQTT: ONLINE` on the TFT screen, then open `web/index.html` in a browser and click **Reconnect** (default topic: `ysinh/lam/monitor`).
