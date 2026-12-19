# Firmware notes

- Target: ESP32-S3, Arduino framework.
- Main sketch: `firmware/DozNix/DozNix.ino`.
- Embedded dashboard: `firmware/DozNix/page.h` (included by the sketch as `page.h`).
- The dashboard preview is extracted to `web/dashboard-preview.html` for review; edit `page.h` as the source of truth for firmware deployments, then refresh the preview.
- The persistent header control sends the `ok` command. Firmware-side checks require a closed gate command, elapsed return time, and an idle/message/gate-check state before accepting the confirmation.
- Gate closure remains a human visual confirmation because there is no gate-position sensor.
- Carousel step position is open-loop and must be treated as an estimate.

Sensor direction calibration: tablet calibration now records whether medicine yields a closer or farther HC-SR04 echo. Re-run empty-tray zero and tablet measurement after moving the sensor.
