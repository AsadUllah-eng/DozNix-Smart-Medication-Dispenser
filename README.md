# DozNix — Smart Medication Dispenser Prototype

DozNix is an ESP32-S3-based, six-compartment rotating-carousel medication dispenser prototype. The firmware combines an OLED/button interface, a stepper-driven carousel, a servo-operated hinged flap, a DS1302 real-time clock, an HC-SR04 collection-tray sensor, and a local Wi-Fi control dashboard.

> **Prototype notice:** DozNix is an educational engineering prototype, not a certified medical device. Do not use it to manage real medication or rely on it for clinical care. A tray sensor can indicate a possible object/presence change; it cannot identify medicine or prove that anyone swallowed it. The flap has no position sensor, and carousel position is open-loop/estimated.

## Repository layout

```text
DozNix/
├── firmware/
│   └── DozNix/
│       ├── DozNix.ino       # ESP32-S3 Arduino firmware
│       └── page.h           # Embedded local dashboard served by the ESP32
├── web/
│   └── dashboard-preview.html  # Extracted dashboard for browser preview
├── docs/
│   ├── hardware-and-mechanism.md
│   └── original-project-notes.txt
├── assets/
│   └── DozNix-Circuit-Wiring-Diagram.pdf
├── .gitignore
└── README.md
```
## Live Project Website
https://doznix.netlify.app

## Developer Portfolio
https://asadullah-robotics-eng-portfolio.netlify.app
## Features represented in this prototype

- Six medication schedule slots stored by the firmware.
- OLED menu and physical SELECT / CONFIRM / BACK controls.
- 28BYJ-48 stepper motor with ULN2003 driver for carousel movement.
- Hinged dispensing flap pulled open by a servo/thread and returned by a spring or elastic band.
- DS1302 RTC scheduling support.
- HC-SR04 tray distance monitoring with baseline calibration and configurable detection threshold.
- ESP32 local Wi-Fi access point and browser dashboard.
- Dashboard sections for overview, medication plan, tray sensor, device settings, and demo controls.
- Persistent **“FLAP IS FLAT — CONTINUE”** button in the dashboard header, visible across menu sections. Clicking it sends the physical-confirmation command; the firmware rejects it if the gate has an open command, the return interval has not elapsed, or the device is busy.
- STOP control and carousel/gate interlocks.

## Hardware and GPIO map

| Component | Signal | ESP32-S3 GPIO |
|---|---|---:|
| OLED I²C | SDA | 4 |
| OLED I²C | SCL | 5 |
| SELECT button | Signal to GND | 17 |
| CONFIRM button | Signal to GND | 18 |
| BACK button | Signal to GND | 8 |
| Servo | Signal | 11 |
| ULN2003 | IN1 | 6 |
| ULN2003 | IN2 | 7 |
| ULN2003 | IN3 | 15 |
| ULN2003 | IN4 | 16 |
| DS1302 RTC | CLK | 2 |
| DS1302 RTC | DAT | 9 |
| DS1302 RTC | RST | 10 |
| HC-SR04 | TRIG | 12 |
| HC-SR04 | ECHO | 13 through a 1 kΩ / 2 kΩ divider |

See [`docs/hardware-and-mechanism.md`](docs/hardware-and-mechanism.md) and [`assets/DozNix-Circuit-Wiring-Diagram.pdf`](assets/DozNix-Circuit-Wiring-Diagram.pdf) for wiring, power, and mechanical details.

### Important electrical notes

- Power the servo and ULN2003/28BYJ-48 from a suitable regulated external 5 V supply.
- Connect external supply ground to ESP32-S3 ground (common ground).
- Power the OLED from 3.3 V.
- HC-SR04 ECHO is a 5 V signal: use the specified divider before GPIO13. Never connect ECHO directly to an ESP32 GPIO.
- Verify the DS1302 module's voltage requirements before connecting it.
- The current documented build leaves the active buzzer disconnected because a suitable transistor driver is not part of the confirmed hardware setup.

## Firmware setup (Arduino IDE)

1. Install the ESP32 board support package and select the correct ESP32-S3 board.
2. Open `firmware/DozNix/DozNix.ino` in Arduino IDE. Keep `page.h` in the same sketch folder.
3. Install these libraries:
   - Adafruit GFX Library
   - Adafruit SSD1306
   - Rtc by Makuna (DS1302 support)
   - ESP32Servo
4. The ESP32 core supplies `WiFi`, `WebServer`, `Preferences`, and `Wire`.
5. Check the board's exposed GPIO labels against the pin map before wiring.
6. Upload the sketch and open the OLED/serial output as appropriate for your board.
7. Connect a phone or computer to the DozNix Wi-Fi access point. The access-point password is shown by the device firmware/OLED.
8. Open `http://192.168.4.1/` in a browser.

The `web/dashboard-preview.html` file is a static preview of the embedded dashboard. It is not a standalone connected app; API calls work when served by the ESP32 firmware.

## Gate confirmation and movement safety

The servo orientation in this physical build is **0° = OPEN** and **90° = CLOSED**. The servo pulls the thread to open the hinged flap; it does not push the flap closed. The spring/elastic return is relied on to bring the flap back flush.

1. Command the gate closed (90°).
2. Allow the configured return interval to elapse.
3. Visually inspect that the flap is physically flat and closed.
4. Click **FLAP IS FLAT — CONTINUE** in the persistent dashboard header.
5. Only then proceed with carousel movement.

The button records a human confirmation; it is not a sensor reading. Never click it unless the flap has actually been inspected. Do not rotate the carousel while the flap is open or closure is uncertain. The stepper has no home sensor or encoder, so its position estimate can be lost after missed steps, jams, power loss, or manual movement. Re-align the carousel when position is uncertain.

## Known limitations

- No physical gate-position sensor.
- No carousel homing sensor or encoder; position is estimated from commanded steps.
- HC-SR04 readings depend on target size, position, angle, and reflections. Calibrate with the actual tray and test object.
- Tray detection does not identify a pill and does not prove ingestion.
- No claim of cloud connectivity, caregiver alerts, or medically validated dose scheduling is made by this repository.
- Firmware has not been compiled against every possible ESP32-S3 board/core combination or verified on your exact hardware from this packaging step. Perform staged bench testing before running the mechanism.

## Suggested staged bring-up

1. ESP32-S3 + OLED only.
2. Add the three buttons and verify menu navigation.
3. Test DS1302 timekeeping.
4. Test servo with external 5 V and common ground; keep the carousel stationary.
5. Test the 28BYJ-48/ULN2003 unloaded and verify direction.
6. Test HC-SR04 with the ECHO divider and calibrate the empty tray.
7. Integrate the mechanism and verify the close → inspect → confirm → rotate sequence using an inert demo object.

## Contributing

For hardware or firmware changes, include the board variant, ESP32 Arduino core version, library versions, wiring changes, and a reproducible test result. Keep prototype limitations explicit and do not remove the gate-confirmation interlock without a documented safety review.

## License

No license is currently specified. Unless the repository owner adds one, all rights are reserved by default.


## Ultrasonic medicine detection — closer or farther echoes

The firmware now learns the echo direction during **Measure tablet** calibration. Depending on sensor position and tray geometry, medicine may produce a shorter distance (closer echo) or a longer distance (farther echo). Both are supported; the measured direction is stored without changing the Preferences Config structure.

If medicine is present but the dashboard reports a negative delta or alignment warning:
1. Empty the collection tray completely.
2. Keep the sensor and tray fixed, then run **1 · Zero empty tray**.
3. Place the smallest tablet at its actual landing position.
4. Run **2 · Measure smallest tablet**. Firmware learns the sign and magnitude.
5. Remove the tablet and verify **Tray Empty**.
6. Put it back and verify **Medicine Detected** after five consecutive readings.

Do not compensate for a wrong baseline by simply lowering the threshold. If the tablet echo is not repeatable, adjust sensor aim and mounting first. The HC-SR04 measures distance only; it cannot identify medicine or prove ingestion. Existing saved calibrations are treated as closer-echo calibrations; recalibrate after changing sensor placement.
