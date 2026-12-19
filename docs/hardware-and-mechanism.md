# DozNix Hardware & Mechanism Handout

**Controller:** ESP32-S3\
**Prototype stage:** Physical hardware integration and testing\
**Purpose:** Reference for wiring, mechanical operation, and firmware
development.

------------------------------------------------------------------------

## 1. Project overview

DozNix is a rotating-carousel medication dispenser prototype. It is
intended to select a medicine compartment, align it with a fixed
dispensing opening, release the medicine into a collection tray, and
monitor whether medicine appears to be collected.

The current work is a basic hardware prototype. Do not assume that
Wi-Fi, a cloud dashboard, caregiver alerts, or a fully validated
medication scheduling system are already implemented.

**Important limitation:** Detecting medicine in the tray and later
detecting its removal does not prove that the person swallowed the
medicine.

## 2. Complete GPIO pin layout

All GPIO assignments below are the agreed prototype assignments. Check
the exact ESP32-S3 board pinout before permanent wiring; board variants
can reserve or expose different pins.

  Component                Module pin / signal                 ESP32-S3 connection
  ------------------------ --------------------- ---------------------------------
  OLED (I²C)               SDA                                              GPIO 4
  OLED (I²C)               SCL                                              GPIO 5
  SELECT button            Signal                                          GPIO 17
  CONFIRM button           Signal                                          GPIO 18
  BACK button              Signal                                           GPIO 8
  SG90 servo               Signal                                          GPIO 11
  ULN2003 stepper driver   IN1                                              GPIO 6
  ULN2003 stepper driver   IN2                                              GPIO 7
  ULN2003 stepper driver   IN3                                             GPIO 15
  ULN2003 stepper driver   IN4                                             GPIO 16
  DS1302 RTC               CLK                                              GPIO 2
  DS1302 RTC               DAT                                              GPIO 9
  DS1302 RTC               RST                                             GPIO 10
  HC-SR04 ultrasonic       TRIG                                            GPIO 12
  HC-SR04 ultrasonic       ECHO                    GPIO 13 through voltage divider

### 2.1 OLED display

Module: 0.96-inch, 128 × 64, I²C OLED (typically SSD1306).

  OLED pin   Connection
  ---------- ------------
  GND        ESP32 GND
  VCC        ESP32 3.3V
  SDA        GPIO 4
  SCL        GPIO 5

Typical I²C address: `0x3C`. Confirm the address if the display does not
initialize.

### 2.2 Three push buttons

Each button connects between its assigned GPIO and GND.

  Button      GPIO Other terminal
  --------- ------ ----------------
  SELECT        17 GND
  CONFIRM       18 GND
  BACK           8 GND

Configure the pins as `INPUT_PULLUP`. A released button reads HIGH; a
pressed button reads LOW. No external pull-up resistor is required for
this arrangement.

Intended controls: - **SELECT:** move through menu items. - **CONFIRM:**
choose an item or confirm an action. - **BACK:** return to the previous
screen or cancel an operation where safe.

Use debouncing in firmware.

### 2.3 SG90 servo and gate linkage

  Servo wire        Connection
  ----------------- -----------------------
  Brown / black     GND
  Red               External regulated 5V
  Orange / yellow   GPIO 11

**The physical servo orientation for this prototype is:** - **0° = GATE
OPEN** - **90° = GATE CLOSED**

This mapping is deliberate and must not be inverted in firmware. At
startup, the firmware should command 90° (closed).

The servo must use a suitable external 5V supply, not an ESP32 GPIO.
Connect the external supply ground to ESP32 GND.

### 2.4 Stepper motor and ULN2003

Motor: 5V 28BYJ-48 stepper motor with ULN2003 driver board.

  ULN2003 pin   Connection
  ------------- -----------------------
  IN1           GPIO 6
  IN2           GPIO 7
  IN3           GPIO 15
  IN4           GPIO 16
  VCC           External regulated 5V
  GND           External supply GND

The 28BYJ-48 motor plugs into the ULN2003 motor connector. Do not power
the motor from an ESP32 GPIO or the 3.3V pin.

Firmware must use a step sequence compatible with the actual motor and
driver wiring. Test direction and movement with the carousel unloaded
before coupling it to the mechanism.

### 2.5 DS1302 real-time clock

The installed RTC is **DS1302**, not DS3231. It uses a three-wire serial
interface, not I²C.

  -----------------------------------------------------------------------
  DS1302 pin                          Connection
  ----------------------------------- -----------------------------------
  VCC                                 3.3V only if the particular module
                                      supports it; verify module
                                      requirements

  GND                                 ESP32 GND

  CLK                                 GPIO 2

  DAT                                 GPIO 9

  RST                                 GPIO 10
  -----------------------------------------------------------------------

Use a DS1302-compatible library. Do not use a DS3231 library or connect
the DS1302 data pins to the OLED I²C bus.

Check the RTC board's power requirements and battery/charging
arrangement before connecting its backup cell. Some DS1302 modules
include a charging circuit that is unsuitable for a non-rechargeable
CR2032 cell.

### 2.6 HC-SR04 ultrasonic sensor

  HC-SR04 pin   Connection
  ------------- -----------------------------------
  VCC           External regulated 5V
  GND           Common GND
  TRIG          GPIO 12
  ECHO          GPIO 13 through a voltage divider

**ECHO voltage divider:** 1. HC-SR04 ECHO → 1kΩ resistor → junction. 2.
Junction → ESP32-S3 GPIO 13. 3. Junction → 2kΩ resistor → GND.

This reduces a nominal 5V ECHO signal to approximately 3.33V. Do not
connect a 5V ECHO output directly to an ESP32-S3 GPIO.

The sensor is intended to monitor the collection tray. Its mounting
position and detection threshold must be tested with the actual tray and
tablets. Ultrasonic readings can be affected by tablet size, shape,
orientation, sensor angle, tray walls, and nearby hands.

### 2.7 Buzzer status

A bare two-wire active buzzer is available, but no transistor driver is
currently available. **Leave the buzzer disconnected and omit buzzer
operation from the current firmware.** The 220Ω resistor alone is not a
substitute for a suitable driver stage. Do not assume the buzzer is safe
to drive directly from an ESP32 GPIO.

------------------------------------------------------------------------

## 3. Power and grounding

The ESP32-S3 may be powered through USB during bench testing. Use a
suitable external regulated 5V supply for the servo and stepper; the
HC-SR04 also requires 5V.

  Load / module        Suggested supply connection
  -------------------- --------------------------------------------------
  ESP32-S3             USB during development
  OLED                 ESP32 3.3V, GND
  DS1302               Module-compatible supply; 3.3V only if supported
  SG90 servo           External regulated 5V
  ULN2003 + 28BYJ-48   External regulated 5V
  HC-SR04              External regulated 5V

**Common ground is essential:** connect the external 5V supply GND to
ESP32 GND and to the grounds of the servo, ULN2003, and HC-SR04. The
OLED and RTC grounds must also share the system ground.

Do not connect external 5V to the ESP32 3.3V pin. Ensure the 5V supply
can handle the servo and stepper current, including startup and movement
loads. Avoid powering motors from the ESP32 board's 3.3V regulator.

------------------------------------------------------------------------

## 4. Mechanical construction and exact operating mechanism

### 4.1 Six-compartment rotating carousel

The dispenser uses a **rotating circular carousel with six separate
medicine compartments**. It is not a bulk hopper.

Known carousel dimensions: - Outer radius: **6 cm** (outer diameter 12
cm). - Inner radius: **2 cm** (inner diameter 4 cm). - Six equal
compartments. - Each compartment occupies **60°**.

The radial storage region lies between the inner and outer circles. The
six compartment boundaries are radial lines from the centre to the outer
rim, with the inner circular region kept as the central hub/clearance
area.

### 4.2 Stationary bottom plate and fixed dispensing opening

The carousel rotates on top of a **stationary bottom plate**. The bottom
plate supports the compartments while the carousel moves.

The stationary plate has one fixed dispensing opening. The carousel's
compartments must remain supported by the plate except when a selected
compartment is positioned over this opening.

The carousel rotates until the selected compartment aligns with the
fixed opening. Only then may the gate be opened.

This arrangement is important: **medicine must not be able to fall out
while the carousel is rotating.** The gate remains closed during all
carousel positioning.

### 4.3 Gate is a hinged flap --- not a sliding latch

The gate is a cardboard flap cut into the floor of each relevant
compartment/opening arrangement as designed in the prototype. One side
remains attached to the surrounding floor and acts as the hinge. The
opposite side is the free edge.

The flap is **not a sliding panel**. Do not design firmware or
mechanical instructions that assume it slides in rails.

A thread is attached to the flap's free edge and connected to the servo
horn. The servo pulls the thread to pull the free edge downward.

**Exact servo and gate relationship:**

    Servo command Physical meaning                                   Gate state
  --------------- -------------------------------------------------- ------------
              90° Thread released / gate's closed command position   CLOSED
               0° Servo pulls thread / flap pulled down              OPEN

The servo mapping above is specific to the actual physical installation
and overrides generic servo examples.

### 4.4 How dispensing must happen

The required mechanical sequence is:

1.  **Start with gate closed:** command servo to 90°. The flap should be
    sitting flush with the compartment floor.
2.  **Keep gate closed during rotation:** the stepper rotates the
    carousel while the flap remains closed. Medicine must remain inside
    its compartment.
3.  **Align the selected compartment:** rotate the carousel so that the
    selected compartment is directly over the fixed opening in the
    stationary bottom plate.
4.  **Stop the carousel:** do not move the stepper while the gate is
    open.
5.  **Open the gate:** command the servo from 90° to 0°. The servo horn
    pulls the thread, drawing the flap's free edge down and opening the
    compartment floor.
6.  **Allow medicine to fall:** keep the carousel stationary while
    medicine drops through the fixed opening into the collection tray.
7.  **Release the gate:** command the servo back from 0° to 90°. The
    thread is released.
8.  **Return the flap flush:** a mechanical return force must bring the
    hinged flap back up to its closed position. The thread can pull the
    flap down, but a loose thread cannot push it back up. The servo
    returning to 90° does **not** prove that the flap has physically
    closed.
9.  **Allow time and check the mechanism:** do not rotate the carousel
    until the flap is expected to be fully returned and flush. If the
    flap sticks or does not close, stop the dispensing sequence and
    require inspection/recovery rather than rotating over an open or
    misaligned gate.

### 4.5 Gate return and flush alignment

The physical problem observed is that the flap can be pulled down by the
servo, but does not reliably return flush after the servo releases the
thread.

The proposed simple mechanical remedy is: - Use a small elastic return
band or suitable spring to pull the flap's free edge upward. - Anchor
the return band to the stationary frame so that its force acts in the
closing direction, not sideways. - Add small support/stop surfaces
beneath the flap or opening edges so the flap rests at the correct flush
height. - Keep the hinge flexible and ensure the flap does not rub
against surrounding cardboard. - Adjust the thread so it is not still
pulling the flap down when the servo is at 90°. - Use enough return
force to close the flap, but not so much that the servo cannot pull it
open.

This is a proposed fix, not a confirmed completed modification. Test the
flap by hand before reconnecting the servo. Do not force the servo
against a jammed flap.

**No gate-position sensor is installed.** Firmware can command the servo
and wait for a configured return interval, but it cannot verify that the
flap is physically flush. Treat gate closure as an unverified mechanical
assumption unless a suitable sensor is added.

### 4.6 Carousel alignment and missed steps

Six equal compartments require 60° between adjacent compartments:

`360° ÷ 6 = 60°`

A typical 28BYJ-48 is often treated as approximately 4096 half-steps per
output-shaft revolution, giving a nominal starting estimate of about 683
half-steps per 60° compartment. This is only an estimate: actual gearbox
ratio, step sequence, load, friction, and missed steps can change the
result. Calibrate against the actual carousel.

A previous test initially aligned the compartments, but the carousel
later became stuck and lost alignment. A stepper motor is open-loop in
this setup: the ESP32 knows the steps it commanded, not whether the
shaft physically completed them. If the motor stalls or skips steps, the
software's assumed position becomes incorrect.

Firmware requirements: - Keep a software compartment index only while
movement is known to have completed without a detected fault. - Do not
claim that commanded steps guarantee actual physical alignment. - Do not
blindly continue dispensing after a jam. - Provide a safe recovery
procedure. - A reliable automatic home position requires a physical
reference, such as a suitable sensor and marker or a mechanical indexing
reference. No such carousel homing sensor is currently included in the
listed GPIO layout. Do not invent one or pretend automatic homing is
implemented. - Until a reliable reference is installed, allow manual
realignment and resetting of the known compartment position after a jam.

------------------------------------------------------------------------

## 5. Intended software operation and menu

The OLED main menu should contain:

1.  **Medication Schedule**
2.  **Dispense Medicine**
3.  **System Status**
4.  **Settings**

Button roles: - SELECT: move through menu items or options. - CONFIRM:
enter/select/confirm. - BACK: return to the previous screen or cancel
safely.

The interface should be readable on a 128×64 display. Use button
debouncing and avoid overly complicated button interactions.

### 5.1 Medication schedule

The DS1302 provides current date and time. Firmware compares the time
against stored medication schedules. The user should be able to
configure schedules and associate them with the appropriate carousel
compartment.

Persistence should be considered so schedules are not lost on power-off.
The exact schedule storage format and user-editing workflow can be
designed in firmware, but must not be represented as already tested.

### 5.2 Dispensing sequence

The intended high-level sequence is:

`Check readiness → gate closed command (90°) → position carousel → stop stepper → open gate (0°) → wait for medicine to fall → close command (90°) → allow mechanical return → monitor tray`

Never rotate the carousel while the gate is open. If the carousel
stalls, stop and require alignment recovery. If the gate may not have
returned flush, do not rotate.

### 5.3 Collection verification using HC-SR04

The sensor monitors the collection tray: - First establish and record a
stable empty-tray baseline. - Take multiple readings rather than relying
on one echo. - A sufficiently consistent distance change may indicate
medicine is present. - A return towards the empty-tray baseline may
indicate medicine has been removed. - Use configurable thresholds and
consecutive-reading confirmation. - Display sensor errors/no-echo
conditions distinctly. - Calibrate using the actual tray and medicine
before relying on the result.

Possible OLED states: - `WAITING FOR MEDICINE` - `MEDICINE DETECTED` -
`WAITING FOR COLLECTION` - `COLLECTION DETECTED` - `SENSOR ERROR`

The HC-SR04 may not reliably detect every small tablet because readings
depend on target size, orientation, distance, and reflections. Do not
claim guaranteed single-tablet detection without testing.

### 5.4 System status

The status screen may show: - RTC date and time. - Software's current
carousel compartment estimate. - Gate command state (OPEN command /
CLOSED command), clearly not physical verification. - Collection sensor
state. - System readiness or fault state.

------------------------------------------------------------------------

## 6. Firmware and development constraints

Any integrated firmware must follow these requirements:

1.  Target the **ESP32-S3** using Arduino IDE.
2.  Preserve every GPIO assignment in this handout unless a pin conflict
    is discovered and explicitly discussed.
3.  Preserve the servo orientation: **0° OPEN, 90° CLOSED**.
4.  Use the actual **DS1302**, not DS3231.
5.  Use the actual six-compartment carousel and fixed stationary
    dispensing opening.
6.  Treat the gate as a hinged flap with one attached hinge side and a
    thread pulling the free edge downward.
7.  Do not describe or code the gate as a sliding latch.
8.  Do not rotate the carousel while the gate is open.
9.  Do not open the gate before the selected compartment is aligned and
    the stepper has stopped.
10. Do not assume the servo/thread can push the flap closed. A
    mechanical return force is needed.
11. Do not claim gate closure is physically verified without a gate
    sensor.
12. Account for missed stepper steps and mechanical jams. Do not pretend
    open-loop step counting detects stalls or guarantees alignment.
13. Do not claim automatic carousel homing without a physical reference
    sensor or indexing mechanism.
14. Calibrate step count per compartment on the real carousel;
    approximately 683 half-steps per 60° is only an initial estimate.
15. Use external regulated 5V for servo and stepper, with common ground.
16. Protect ESP32 GPIOs from 5V signals; HC-SR04 ECHO must use the
    voltage divider.
17. Do not include buzzer operation until a suitable driver is
    available.
18. Keep the current prototype scope honest: do not claim Wi-Fi, cloud
    dashboard, caregiver notifications, or fully validated medication
    scheduling are completed.
19. Provide complete compilable code and list required libraries when
    firmware is requested.
20. Develop and test subsystems incrementally; do not assume every
    module has been fully validated just because it is wired.

## 7. Suggested subsystem test order

1.  OLED initialization and display.
2.  Three buttons and menu navigation.
3.  DS1302 RTC reading and time validation.
4.  HC-SR04 empty-tray and medicine-present measurements.
5.  Servo movement with the gate linkage disconnected or unloaded;
    verify 0° opens and 90° closes according to the physical
    installation.
6.  Test the hinged flap by hand; establish a reliable return and flush
    stop.
7.  Stepper and ULN2003 test with the carousel unloaded.
8.  Calibrate 60° compartment movement.
9.  Test carousel movement with the empty carousel and inspect for
    rubbing or obstruction.
10. Integrate gate and carousel sequence only after independent tests
    pass.
11. Integrate tray collection detection.
12. Add schedule logic after RTC and dispensing tests are reliable.

------------------------------------------------------------------------

## 8. Known limitations and items requiring physical confirmation

-   The gate's elastic/spring return arrangement is proposed; it must be
    physically tested and adjusted.
-   The HC-SR04's ability to detect the actual tablets in the actual
    collection tray is not yet proven.
-   The carousel's exact steps-per-compartment value must be calibrated.
-   No automatic carousel homing sensor is included in the current pin
    map.
-   No gate-position sensor is included.
-   RTC module voltage compatibility and backup-battery charging
    arrangement must be checked on the actual board.
-   The exact ESP32-S3 board variant must be checked for GPIO
    availability.
-   External 5V supply current capacity must be sufficient for the servo
    and stepper.
-   Buzzer remains disconnected.

**Design principle:** The firmware must reflect the physical mechanism
as it actually exists. It must not assume that a motor reached a
position after a jam, that a gate closed because the servo returned, or
that medicine was swallowed because it disappeared from the tray.
