# Hardware Wiring & Pin Connections

**Microcontroller:** ESP32 38-Pin (`ESP-WROOM-32`)  
**Build Type:** Dual-deck perforated zero-board with socketed modules  
**Firmware Match:** `v5.3`

---

## 1. Power Architecture

```text
[2S 7.4V 800mAh LiPo (+)]
        │
        ▼
[Master SPST Slide Switch]
        │
        ├───► [Buck Converter IN (+)] ──► Regulated +5.0V OUT
        │                                     ├──► ESP32 (VIN)
        │                                     ├──► ARC8 Sensor (+5V)
        │                                     └──► OLED Display (VCC)
        │
        ├───► [3:1 Voltage Divider: 2× 330Ω + 1× 330Ω] ──► ESP32 GPIO 0 (Battery %)
        │
        └───► [DPDT 6-Pin Run Switch: Pole 2] ──► TB6612FNG (VM) + 470µF Cap to GND
```

---

## 2. ARC8 8-Channel Analog Line Sensor

> **Orientation:** Looking at the sensor silkscreen, **Pin 7 is Far Left** and **Pin 0 is Far Right**.

| ARC8 Pin | Position | ESP32 Pin | ADC Channel |
| :--- | :--- | :--- | :--- |
| `+5V` | Power | Buck `+5.0V` | — |
| `GND` | Ground | Common `GND` | — |
| `Pin 7` | Far Left | `GPIO 36 (VP)` | ADC1_CH0 |
| `Pin 6` | Left | `GPIO 39 (VN)` | ADC1_CH3 |
| `Pin 5` | Mid Left | `GPIO 34` | ADC1_CH6 |
| `Pin 4` | Center Left | `GPIO 35` | ADC1_CH7 |
| `Pin 3` | Center Right | `GPIO 32` | ADC1_CH4 |
| `Pin 2` | Mid Right | `GPIO 33` | ADC1_CH5 |
| `Pin 1` | Right | `GPIO 25` | ADC2_CH8 |
| `Pin 0` | Far Right | `GPIO 26` | ADC2_CH9 |

---

## 3. TB6612FNG Dual Motor Driver

| TB6612FNG Pin | Connected To | Description |
| :--- | :--- | :--- |
| `VM` | DPDT Switch Pin 5 | Direct `+7.4V` battery rail |
| `VCC` | ESP32 `3V3` | Clean `3.3V` logic supply |
| `STBY` | ESP32 `3V3` | Always enabled (hardwired) |
| `GND` (both) | Common `GND` | `470 µF` cap across `VM` & `GND` |
| `PWMA` | `GPIO 18` | Left motor PWM speed |
| `AIN1` | `GPIO 5` | Left motor direction 1 |
| `AIN2` | `GPIO 17` | Left motor direction 2 |
| `PWMB` | `GPIO 19` | Right motor PWM speed |
| `BIN1` | `GPIO 16` | Right motor direction 1 |
| `BIN2` | `GPIO 4` | Right motor direction 2 |
| `AO1 / AO2` | Left N20 Motor | `0.1 µF` ceramic cap across terminals |
| `BO1 / BO2` | Right N20 Motor | `0.1 µF` ceramic cap across terminals |

---

## 4. OLED Display, Buttons & Buzzer

| Component | Pin | ESP32 Pin | Notes |
| :--- | :--- | :--- | :--- |
| **0.96" OLED (SSD1306)** | `SDA` | `GPIO 21` | I2C Data (400 kHz) |
| **0.96" OLED (SSD1306)** | `SCL` | `GPIO 22` | I2C Clock (400 kHz) |
| **Button 1 (UP)** | Signal | `GPIO 27` | Active LOW to `GND` |
| **Button 2 (SELECT)** | Signal | `GPIO 14` | Active LOW to `GND` |
| **Button 3 (DOWN)** | Signal | `GPIO 13` | Active LOW to `GND` |
| **Active Buzzer** | `(+)` | `GPIO 23` | `(-)` to `GND` |
| **Status LED** | Built-in | `GPIO 2` | Onboard ESP32 LED |

---

## 5. DPDT 6-Pin Self-Locking Run Switch (Dual Interlock)

| Pole | Pin | Connected To | Purpose |
| :--- | :--- | :--- | :--- |
| **Pole 1 (Logic)** | Pin 1 (NC) | Not Connected | — |
| **Pole 1 (Logic)** | Pin 2 (COM) | `GPIO 15` | Active LOW (`INPUT_PULLUP`) |
| **Pole 1 (Logic)** | Pin 3 (NO) | Common `GND` | Latched = `LOW` (Armed) |
| **Pole 2 (Power)** | Pin 4 (NC) | Not Connected | — |
| **Pole 2 (Power)** | Pin 5 (COM) | TB6612FNG `VM` | Cuts motor power when released |
| **Pole 2 (Power)** | Pin 6 (NO) | Battery `+7.4V` | After Master Slide Switch |

---

## 6. Battery % Voltage Divider (3:1 Ratio)

> Safe limit on ESP32 ADC is **3.3 V**. At full charge (`8.4 V`), the 3:1 divider outputs **`2.80 V`**.

```text
Battery + (after slide switch) ──[330 Ω]──[330 Ω]──┬──► ESP32 GPIO 0
                                                   │
                                                [330 Ω]
                                                   │
                                              Common GND
```

*Note: Because `GPIO 0` is a boot-strap pin, turn ON the battery slide switch (or unplug the `GPIO 0` jumper) when booting on USB power alone.*
