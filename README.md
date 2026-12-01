# STM32 Real-Time PPG Heart Rate & SpO2 Monitor (MQTT IoT)

Embedded pulse oximeter and heart-rate monitor built on **STM32F103C8T6**, **MAX30102**, **ILI9341 2.4" SPI TFT**, and **ESP-01 (ESP8266)** streaming live PPG telemetry over **MQTT v3.1.1** to a WebSocket web dashboard.

![Live Hardware Demo](docs/live_demo.png)

## Repository Structure

```text
├── firmware/       # STM32CubeIDE project (Cortex-M3 @ 64 MHz, HAL + register drivers)
├── hardware/       # KiCad 2-layer schematic, PCB layout, and Gerber fabrication files
├── web/            # Standalone MQTT-over-WebSocket dashboard (no external dependencies)
└── docs/           # System diagrams and assembled PCB photos
```

## Key Features

- **Optical PPG Acquisition (`max30102.c`):** Reads 18-bit Red (660 nm) and IR (880 nm) FIFO samples at 25 Hz (100 Hz internal ADC with 4x hardware averaging).
- **On-Chip Signal Processing (`filter.c`, `main.c`):**
  - Exponential DC baseline tracking (`alpha = 0.1`) and finger-presence window check.
  - First-order cascaded Band-Pass IIR filter (`0.5 - 4.5 Hz` at `fs = 25 Hz`).
  - Adaptive systolic peak detector with two-way refractory clamping (`300 - 600 ms`) and 8-beat RR interval moving average.
  - Cycle-by-cycle peak-to-peak (`max - min`) Ratio-of-Ratios SpO2 estimation with EMA smoothing.
- **DMA-Accelerated TFT UI (`ili9341.c`, `ui_tft.c`):** 8 Mbps SPI1 + `DMA1_Channel3` sweep-line PPG waveform rendering (~1.2 ms/frame).
- **Non-Blocking MQTT Client (`esp01.c`):** Raw OASIS MQTT v3.1.1 packet framing (`CONNECT`, `PUBLISH`, `PINGREQ`) over ESP-01 transparent UART-TCP passthrough (`AT+CIPMODE=1`).

## Hardware Pinout

| STM32 Pin | Peripheral / Mode | Connected Module | Description |
| :--- | :--- | :--- | :--- |
| `PB6`, `PB7` | `I2C1_SCL`, `SDA` | MAX30102 `SCL`, `SDA` | Hardware I2C1 (100 kHz Standard Mode) |
| `PB5` | GPIO Input Pull-Up | MAX30102 `INT` | Active-low FIFO data ready |
| `PA5`, `PA7` | `SPI1_SCK`, `MOSI` + DMA | ILI9341 TFT | Pixel & command bus (8 Mbps) |
| `PA2`, `PA3`, `PA4` | GPIO Output | ILI9341 `DC`, `RST`, `CS` | Display control lines |
| `PA9`, `PA10` | `USART1_TX`, `RX` | ESP-01 `RXD`, `TXD` | 115200 8N1 AT / MQTT stream |
| `PA0`, `PA1` | GPIO Output | `LED`, `Buzzer` | Auxiliary status/alarm outputs |

![Assembled PCB](docs/hardware_assembled.jpg)

## Quick Start

1. **Configure Wi-Fi & MQTT credentials:**
   Copy `firmware/Core/Inc/app_config.example.h` to `firmware/Core/Inc/app_config.h` and set your 2.4 GHz Wi-Fi SSID, password, broker host, and MQTT topic:
   ```c
   #define WIFI_SSID   "your_wifi_ssid"
   #define WIFI_PASS   "your_wifi_password"
   #define MQTT_HOST   "broker.emqx.io"
   #define MQTT_TOPIC  "ysinh/lam/monitor"
   ```
2. **Build & Flash:**
   Open `firmware/` in **STM32CubeIDE**, build (`Ctrl + B`), and flash via **ST-Link SWD**.
3. **Open Web Dashboard:**
   Open `web/index.html` in any modern browser, verify the WebSocket broker (`wss://broker.emqx.io:8084/mqtt`) and topic, and place your finger steadily on the MAX30102 sensor.
