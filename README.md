# APEX Pro — High-Speed Autonomous Line Follower Robot

![Platform](https://img.shields.io/badge/MCU-ESP32%2038--Pin-blue)
![Control](https://img.shields.io/badge/Control-1000Hz%20PID-brightgreen)
![Driver](https://img.shields.io/badge/Driver-TB6612FNG-orange)
![Display](https://img.shields.io/badge/UI-SSD1306%20OLED%20HUD-purple)

A **160 g** autonomous high-speed line follower robot built with an **ESP32 (38-pin)**, **TB6612FNG** motor driver, **6V 1000 RPM N20 motors** (overvolted on a 2S 7.4V LiPo), **25×25 mm Polyurethane (PU) wheels**, and an **8-channel ARC8 curved analog IR sensor array**.

> 📸 *Photos and track test videos coming soon in `media/`.*

---

## Key Features
- **Fixed 1,000 Hz PID Control Loop:** Deterministic `1 ms` loop timing with Wi-Fi/BT disabled and zero OLED I2C blocking during racing.
- **Anti-Wobble Center Soft-Zone:** Softens `Kp` near dead-center (`|error| < 150`) to eliminate straight-line oscillation.
- **Smart L-Bend Edge Recovery:** Uses `lastError` memory to reverse the inside wheel if the line exits the outer edge.
- **1-Second Black Auto-Stop + 6-Pin Manual Stop:** Stops automatically after `1 s` of continuous black (`≥ 6` sensors) or anytime the 6-pin switch is released, saving lap times to Flash (`NVS`).
- **On-Track OLED HUD:** Battery icon & `%`, `MM:SS.mmm` lap timer, 3 tunable profiles (`P1:HYP`, `P2:MED`, `P3:SLW`), and stationary post-calibration line-hold recovery test.
- **Dual Safety Interlock:** 6-pin DPDT switch mechanically disconnects motor `VM` power and signals `GPIO 15`.

---

## Repository Structure
```text
apex-high-speed-lfr-esp32/
├── firmware/
│   ├── apex_lfr_v5_3/apex_lfr_v5_3.ino   # Final competition firmware
│   └── sensor_test/sensor_test.ino       # (Optional) ARC8 analog test sketch
├── hardware/
│   ├── pin_connections.md                # Full wiring diagram & pinout tables
│   └── bom.md                            # Bill of Materials & specs
└── media/                                # Photos & demo videos (coming soon)
```

---

## Documentation
- **[Pin Connections & Power Architecture](hardware/pin_connections.md)**
- **[Bill of Materials (BOM)](hardware/bom.md)**

---

## Required Arduino Libraries
1. `Adafruit SSD1306`
2. `Adafruit GFX Library`
*(Board: `ESP32 Dev Module`)*

---

## Author
**1st-Year ECE Student** — Built as my first embedded systems & autonomous robotics project.