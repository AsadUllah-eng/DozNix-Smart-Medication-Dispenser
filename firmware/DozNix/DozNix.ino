/*
 * DozNix - six-compartment medication dispenser prototype (ESP32-S3, Arduino IDE)
 * Libraries: Adafruit GFX, Adafruit SSD1306, Rtc by Makuna, ESP32Servo
 *
 * Gate: hinged flap, pulled open by thread, closed by a spring/rubber band.
 *       Servo 0 deg = OPEN, 90 deg = CLOSED. No gate sensor, so "closed" is only a command.
 * Carousel: open-loop 28BYJ-48. No home sensor, so the position is only an estimate.
 * HC-SR04 ECHO must reach GPIO13 through a 1k/2k voltage divider.
 *
 * Control is from the website the ESP32 serves on its own Wi-Fi (page.h).
 * The OLED and buttons are for emergencies: BACK stops, hold CONFIRM 2 s for local control.
 */
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ThreeWire.h>
#include <RtcDS1302.h>
#include <ESP32Servo.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include "page.h"

// ===================== Pins =====================
const int PIN_SDA = 4, PIN_SCL = 5;
const int PIN_SELECT = 17, PIN_CONFIRM = 18, PIN_BACK = 8;
const int PIN_SERVO = 11;
const int PIN_COIL[4] = {6, 7, 15, 16};  // ULN2003 IN1..IN4
const int PIN_RTC_CLK = 2, PIN_RTC_DAT = 9, PIN_RTC_RST = 10;
const int PIN_TRIG = 12, PIN_ECHO = 13;

// ===================== Tuning =====================
const int GATE_OPEN_DEG = 0;
const int GATE_CLOSED_DEG = 90;
const uint32_t STEP_INTERVAL_US = 2000;  // per half-step
const uint32_t SETTLE_MS = 800;
const uint32_t DETECT_TIMEOUT_MS = 8000;
const uint32_t SNOOZE_MS = 5UL * 60UL * 1000UL;
const int DOSE_WINDOW_MIN = 60;          // a dose still counts as due this long after its time
const int JOG_STEPS = 8;
const uint32_t HOLD_MS = 2000;                    // hold CONFIRM to override
const uint32_t OVERRIDE_IDLE_MS = 2UL * 60UL * 1000UL;
const char AP_NAME[] = "DozNix";
const int SPR_MIN = 4036, SPR_MAX = 4156, SPR_STEP = 6;  // half-steps per revolution
// Tray sensor. All sensor distances are in tenths of a millimetre (600 = 60.0 mm).
const int THRESH_MIN = 20, THRESH_MAX = 200;  // 2.0 mm minimum; noise margin still prevents unbounded sensitivity.
const int NOISE_LIMIT = 30;              // empty tray wobbling more than this cannot be zeroed
const int TABLET_MIN = 20;               // allow calibration from a 2 mm measured height; verify for false triggers
const int MEDIAN_N = 7;
const uint32_t PING_MS = 70;             // lets echoes die down inside the small tray
const int CONFIRM_READS = 5;             // consecutive readings needed
const int ERROR_READS = 10;
const int CAL_SAMPLES = 50;              // about 4 s
const int LABEL_LEN = 14;  // Website also accepts 14 characters.
const char CHARSET[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

// ===================== Types =====================
struct Slot { char label[LABEL_LEN + 1]; uint8_t hour, minute, enabled; };
struct Config {
  Slot slot[6];
  uint16_t stepsPerRev, threshold, baseline, noise, smallestTablet;  // tray values in 0.1 mm
  uint16_t dropMs, returnMs;
  uint8_t reverse;  // carousel direction
};
struct Button { int pin; bool stable, last; uint32_t changedAt; };

enum State {
  ST_IDLE, ST_MENU, ST_DISPENSE_PICK, ST_STATUS, ST_CAL_TRAY, ST_ALIGN_JOG, ST_ALIGN_SET,
  ST_DUE, ST_GATE_CHECK, ST_MESSAGE,
  ST_ROTATE, ST_SETTLE, ST_DROP, ST_RETURN, ST_WAIT_MED, ST_WAIT_COLLECT
};
enum Action { DO_DISPENSE, DO_TEST_MOVE, DO_ALIGN };

// ===================== Globals =====================
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
ThreeWire rtcWire(PIN_RTC_DAT, PIN_RTC_CLK, PIN_RTC_RST);  // order: IO, SCLK, CE
RtcDS1302<ThreeWire> rtc(rtcWire);
Servo gateServo;
Preferences prefs;
WebServer server(80);
String apPass;                // random, made on first boot, shown on the OLED
bool overrideMode = false;    // local buttons have control; website is read-only
bool webOk = false, webBack = false;  // virtual CONFIRM / BACK from the website
Config cfg;
uint32_t lastFired[6];   // yyyymmdd of the last dispensed/skipped dose
uint32_t dueDate[6];     // non-zero = dose pending
uint32_t snoozeFrom = 0;
bool snoozed = false;

Button btnSelect = {PIN_SELECT, HIGH, HIGH, 0};
Button btnConfirm = {PIN_CONFIRM, HIGH, HIGH, 0};
Button btnBack = {PIN_BACK, HIGH, HIGH, 0};

State state = ST_IDLE;
uint32_t stateAt = 0;
int cursor = 0;

// Gate and carousel safety state
bool gateCommandClosed = true;
bool gateFlushConfirmed = false;  // only the user can set this
bool demoGateReady = false;       // manual demo gate requires a fresh physical close confirmation
bool demoGateNeedsConfirm = false;
uint32_t gateClosedAt = 0;
int8_t position = -1;             // estimated compartment 0..5 at the opening; -1 = unknown

// Motion
int stepsLeft = 0, phase = 0;
bool interlockStop = false;  // a move was cut short by the gate interlock
bool skipArmed = false;      // first BACK on the DOSE DUE screen
uint32_t lastStepUs = 0;
int target = 0;
Action action = DO_DISPENSE;

// Tray sensor
int distance = -1;            // filtered distance in 0.1 mm (e.g. 600 = 60.0 mm)
int lastRawDistance = -1;
uint32_t validReadingCount = 0;
int window[MEDIAN_N];
int windowCount = 0, windowAt = 0;
bool freshReading = false;
int presentCount = 0, emptyCount = 0, errorCount = 0;
int calSample[CAL_SAMPLES];
int calCount = 0;
bool calSampling = false, calTablet = false;
uint32_t newPassAt = 0;       // non-zero: restart Wi-Fi with the new password

// Message screen
const char *msg1 = "", *msg2 = "", *msg3 = "";
uint32_t msgTimeout = 0;

// ===================== Gate =====================
void gateOpen() {
  gateCommandClosed = false;
  gateFlushConfirmed = false;
  demoGateReady = false;
  gateServo.write(GATE_OPEN_DEG);
}

void gateClose() {
  gateServo.write(GATE_CLOSED_DEG);
  gateCommandClosed = true;
  gateClosedAt = millis();
}

bool rotationAllowed() {
  return gateCommandClosed && gateFlushConfirmed && millis() - gateClosedAt >= cfg.returnMs;
}

// ===================== Stepper =====================
void coilsOff() {
  for (int i = 0; i < 4; i++) digitalWrite(PIN_COIL[i], LOW);
}

// The only place that energizes the motor, so the gate interlock lives here.
void stepperService() {
  if (stepsLeft <= 0) return;
  if (!rotationAllowed()) { stepsLeft = 0; interlockStop = true; coilsOff(); return; }
  if (micros() - lastStepUs < STEP_INTERVAL_US) return;
  lastStepUs = micros();
  static const uint8_t SEQ[8] = {0b0001, 0b0011, 0b0010, 0b0110, 0b0100, 0b1100, 0b1000, 0b1001};
  phase = (phase + (cfg.reverse ? 7 : 1)) % 8;
  for (int i = 0; i < 4; i++) digitalWrite(PIN_COIL[i], (SEQ[phase] >> i) & 1);
  stepsLeft--;
}

// Differences of cumulative positions, so rounding never drifts over many turns.
int stepsBetween(int from, int to, int stepsPerRev) {
  int end = to >= from ? to : to + 6;
  return (long)end * stepsPerRev / 6 - (long)from * stepsPerRev / 6;
}

void savePosition(int8_t p) {
  position = p;
  prefs.putChar("pos", p);
}

// ===================== Storage =====================
void saveConfig() { prefs.putBytes("cfg", &cfg, sizeof(cfg)); }
void saveFired() { prefs.putBytes("fired", lastFired, sizeof(lastFired)); }

void loadStorage() {
  prefs.begin("doznix", false);
  if (prefs.getBytesLength("cfg") == sizeof(cfg)) {
    prefs.getBytes("cfg", &cfg, sizeof(cfg));
  } else {
    memset(&cfg, 0, sizeof(cfg));
    for (int i = 0; i < 6; i++) {
      snprintf(cfg.slot[i].label, sizeof(cfg.slot[i].label), "MED %d", i + 1);
      cfg.slot[i].hour = 8;
    }
    cfg.stepsPerRev = 4096;
    cfg.threshold = 50;  // initial 5.0 mm detection threshold
    cfg.baseline = 0;  // 0 = not calibrated
    cfg.dropMs = 3000;
    cfg.returnMs = 2000;
    cfg.reverse = 1;
    saveConfig();
    prefs.putChar("pos", -1);  // new settings or direction: the carousel must be realigned
  }
  if (prefs.getBytesLength("fired") == sizeof(lastFired)) prefs.getBytes("fired", lastFired, sizeof(lastFired));
  position = prefs.getChar("pos", -1);
  if (position < -1 || position > 5) position = -1;
}

// ===================== RTC =====================
bool rtcValid() { return rtc.IsDateTimeValid() && rtc.GetIsRunning(); }

uint32_t dateKey(const RtcDateTime &t) { return t.Year() * 10000UL + t.Month() * 100UL + t.Day(); }

int daysInMonth(int year, int month) {
  const int d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return d[month - 1] + (month == 2 && year % 4 == 0 ? 1 : 0);  // valid for 2000-2099
}

void checkSchedule() {
  if (!rtcValid()) return;
  RtcDateTime now = rtc.GetDateTime();
  int nowMin = now.Hour() * 60 + now.Minute();
  uint32_t today = dateKey(now);
  for (int i = 0; i < 6; i++) {
    const Slot &s = cfg.slot[i];
    int late = nowMin - (s.hour * 60 + s.minute);
    if (s.enabled && lastFired[i] != today && late >= 0 && late <= DOSE_WINDOW_MIN) dueDate[i] = today;
  }
}

int pendingSlot() {
  for (int i = 0; i < 6; i++)
    if (dueDate[i]) return i;
  return -1;
}

void markDoseHandled(int i) {
  if (!dueDate[i]) return;
  lastFired[i] = dueDate[i];
  dueDate[i] = 0;
  saveFired();
}

// ===================== Buttons and sensor =====================
bool pressed(Button &b) {
  bool raw = digitalRead(b.pin);
  if (raw != b.last) { b.last = raw; b.changedAt = millis(); }
  if (raw != b.stable && millis() - b.changedAt >= 30) {
    b.stable = raw;
    return raw == LOW;
  }
  return false;
}

int pingTenths() {
  // HC-SR04: one short trigger pulse, then measure the ECHO high time.
  // 10 ms timeout is ample for this ~6 cm tray geometry and avoids long blocking waits.
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(3);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  const unsigned long echoUs = pulseIn(PIN_ECHO, HIGH, 10000UL);
  if (echoUs == 0) return -1;

  // Convert echo round-trip time to tenths of a millimetre:
  // distance = time * 343 mm/s / 2. Result = echoUs * 1.715.
  const int d = (int)((echoUs * 1715UL + 500UL) / 1000UL);
  if (d < 200 || d > 10000) return -1;  // HC-SR04 practical range: 20 mm to 1 m
  return d;
}

void sortInts(int *v, int n) {  // insertion sort
  for (int i = 1; i < n; i++)
    for (int j = i; j > 0 && v[j] < v[j - 1]; j--) {
      int t = v[j]; v[j] = v[j - 1]; v[j - 1] = t;
    }
}

int median(const int *v, int n) {
  int c[CAL_SAMPLES];
  memcpy(c, v, n * sizeof(int));
  sortInts(c, n);
  return c[n / 2];
}

// How close to the empty distance still counts as empty.
int emptyBand(int noise, int threshold) {
  // Keep the "empty" band tight: just wider than echo jitter (2x noise, at least 0.8 mm) and never
  // more than half the detection threshold. A wide band used to swallow small tablets, so the
  // tray still read "Tray Empty" while the graph was clearly moving.
  return min(max(noise * 2, 8), threshold / 2);
}

int thresholdFor(int noise, int smallestTablet) {
  // Trigger at roughly 55% of the measured smallest tablet height, with a noise margin.
  int byTablet = (smallestTablet * 55) / 100;
  int byNoise = noise * 3 + 5;
  return constrain(max(byTablet, byNoise), THRESH_MIN, THRESH_MAX);
}

// Learn whether medicine creates a closer or farther echo for this sensor placement.
// Store the direction in bit 15 of smallestTablet; the lower bits keep its magnitude.
// This leaves the persisted Config structure unchanged and preserves old calibrations.
bool tabletEchoFarther() { return (cfg.smallestTablet & 0x8000u) != 0; }
int tabletEchoMagnitude() { return (int)(cfg.smallestTablet & 0x7fffu); }
int normalizedTabletHeight(int rawHeight) { return tabletEchoFarther() ? -rawHeight : rawHeight; }
void setTabletEchoCalibration(int signedHeight) {
  cfg.smallestTablet = (uint16_t)abs(signedHeight);
  if (signedHeight < 0) cfg.smallestTablet |= 0x8000u;
}

void resetTrayCounts() { presentCount = emptyCount = errorCount = windowCount = windowAt = 0; }

void sensorService() {
  static uint32_t lastRead = 0;
  if (stepsLeft > 0 || millis() - lastRead < PING_MS) return;
  lastRead = millis();

  const int raw = pingTenths();
  if (raw < 0) {
    // An occasional missed echo is normal. Only declare a fault after a run of misses.
    if (errorCount < ERROR_READS) errorCount++;
    // A tablet can scatter the echo away. Lost echoes are NOT evidence of an empty tray,
    // so drop any "empty" confidence instead of keeping a stale Tray Empty.
    emptyCount = 0;
    if (errorCount >= ERROR_READS) {
      presentCount = emptyCount = windowCount = windowAt = 0;
      distance = -1;
    }
    return;
  }

  errorCount = 0;
  lastRawDistance = raw;
  validReadingCount++;
  window[windowAt] = raw;
  windowAt = (windowAt + 1) % MEDIAN_N;
  if (windowCount < MEDIAN_N) windowCount++;
  if (windowCount < MEDIAN_N) return;

  distance = median(window, MEDIAN_N);
  freshReading = true;
  if (!cfg.baseline) return;

  // Normalize either closer-echo or farther-echo geometry into positive medicine height.
  const int rawHeight = (int)cfg.baseline - distance;
  const int height = normalizedTabletHeight(rawHeight);
  const int band = emptyBand(cfg.noise, cfg.threshold);

  // Classification with hysteresis:
  //  - height >= threshold              -> medicine; confirmed after CONFIRM_READS in a row
  //  - once confirmed, medicine stays until height falls below half the threshold
  //  - |height| <= band                 -> empty (needs CONFIRM_READS in a row)
  //  - anything in between              -> "possible object"; never reported as empty
  const bool latched = presentCount >= CONFIRM_READS;
  if (height >= cfg.threshold || (latched && height >= cfg.threshold / 2)) {
    if (presentCount < CONFIRM_READS) presentCount++;
    emptyCount = 0;
  } else if (abs(height) <= band) {
    if (emptyCount < CONFIRM_READS) emptyCount++;
    presentCount = 0;
  } else {
    if (presentCount > 0 && !latched) presentCount--;  // one wobbly reading does not erase progress
    if (latched) presentCount = 0;                      // fell out of the hold zone but not yet empty
    emptyCount = 0;
  }

  // Very slow baseline correction (temperature drift) only while the device is idle and the tray
  // is confirmed empty AND the reading is within plain noise of the floor. A tablet resting just
  // inside the empty band must never be learned as the new floor.
  static uint32_t lastNudge = 0;
  if ((state == ST_IDLE || state == ST_MENU) &&
      emptyCount >= CONFIRM_READS && distance != cfg.baseline &&
      abs(height) <= max((int)cfg.noise, 5) &&
      millis() - lastNudge >= 3000) {
    lastNudge = millis();
    if (distance > cfg.baseline) cfg.baseline++;
    else if (cfg.baseline > 0) cfg.baseline--;
  }
}

const char *trayText() {
  if (errorCount >= ERROR_READS) return "Sensor Error";
  if (!cfg.baseline) return "Not calibrated";
  if (presentCount >= CONFIRM_READS) return "Medicine Detected";
  if (emptyCount >= CONFIRM_READS) return "Tray Empty";
  const int height = normalizedTabletHeight((int)cfg.baseline - distance);
  if (distance >= 0 && abs(height) > emptyBand(cfg.noise, cfg.threshold)) return "Possible object";
  return "Reading sensor...";
}

void startCalibration(bool tablet) {
  calTablet = tablet;
  calCount = 0;
  calSampling = true;
  freshReading = false;
  resetTrayCounts();
}

// ===================== State helpers =====================
void enter(State s) {
  state = s;
  stateAt = millis();
  cursor = 0;
  skipArmed = false;
}

void showMessage(const char *a, const char *b = "", const char *c = "", uint32_t timeout = 0) {
  msg1 = a; msg2 = b; msg3 = c; msgTimeout = timeout;
  enter(ST_MESSAGE);
}

void home() { enter(overrideMode ? ST_MENU : ST_IDLE); }

void startMove(int steps) {
  stepsLeft = steps;
  interlockStop = false;
  lastStepUs = micros();
}

// Every carousel movement is requested here.
void request(Action a) {
  action = a;
  if (a != DO_ALIGN && position < 0) { showMessage("Align", "first", "Position unknown"); return; }
  if (a == DO_DISPENSE) {
    if (!cfg.baseline) { showMessage("Zero tray", "first", "Empty tray not saved"); return; }
    if (errorCount >= ERROR_READS) { showMessage("Sensor", "Error", "Check HC-SR04"); return; }
    if (emptyCount < CONFIRM_READS) { showMessage("Empty the", "tray", "Or zero it again"); return; }
  }
  if (!gateFlushConfirmed) { enter(ST_GATE_CHECK); return; }
  if (a == DO_ALIGN) { enter(ST_ALIGN_JOG); return; }
  if (a == DO_TEST_MOVE) target = (position + 1) % 6;
  int steps = stepsBetween(position, target, cfg.stepsPerRev);
  savePosition(-1);  // stays unknown if power fails or the move is stopped
  enter(ST_ROTATE);
  startMove(steps);
}

// ===================== Schedule and clock =====================
void saveSlot(int i, const Slot &next) {
  Slot &s = cfg.slot[i];
  const Slot old = s;
  s = next;
  saveConfig();
  // Renaming must not drop a pending dose.
  if (s.hour == old.hour && s.minute == old.minute && s.enabled == old.enabled) return;
  dueDate[i] = 0;
  // A time already past today starts tomorrow instead of firing immediately.
  lastFired[i] = 0;
  if (rtcValid()) {
    RtcDateTime now = rtc.GetDateTime();
    if (s.hour * 60 + s.minute <= now.Hour() * 60 + now.Minute()) lastFired[i] = dateKey(now);
  }
  saveFired();
}

void setClock(const RtcDateTime &t) {
  rtc.SetIsWriteProtected(false);
  rtc.SetIsRunning(true);
  rtc.SetDateTime(t);
  if (rtcValid()) showMessage("Clock set");
  else showMessage("Clock", "error", "Check wiring/battery");
}

// ===================== Input handling =====================
void listInput(bool sel, int count) {
  if (sel) cursor = (cursor + 1) % count;
}

void handleState(bool sel, bool ok, bool back) {
  uint32_t elapsed = millis() - stateAt;
  switch (state) {
    case ST_IDLE:
      break;  // the website drives; a due dose is shown there

    case ST_MENU:
      if (snoozed && millis() - snoozeFrom >= SNOOZE_MS) snoozed = false;
      if (!snoozed && pendingSlot() >= 0) { enter(ST_DUE); break; }
      listInput(sel, 4);
      if (back || (ok && cursor == 3)) { overrideMode = false; home(); }
      else if (ok && cursor == 0) enter(ST_DISPENSE_PICK);
      else if (ok && cursor == 1) request(DO_ALIGN);
      else if (ok) enter(ST_STATUS);
      break;

    case ST_DISPENSE_PICK:
      listInput(sel, 6);
      if (ok) { target = cursor; request(DO_DISPENSE); }
      if (back) home();
      break;

    case ST_STATUS:
      if (back || ok) home();
      break;

    case ST_CAL_TRAY: {
      if (back) { calSampling = false; home(); break; }
      if (errorCount >= ERROR_READS || elapsed >= 10000) {
        calSampling = false;
        showMessage("Sensor", "Error", "Calibration stopped");
        break;
      }
      if (!calSampling || !freshReading) break;
      freshReading = false;
      calSample[calCount++] = distance;
      if (calCount < CAL_SAMPLES) break;
      calSampling = false;
      int mid = median(calSample, CAL_SAMPLES);
      if (!calTablet) {  // empty tray
        int deviations[CAL_SAMPLES];
        for (int i = 0; i < CAL_SAMPLES; i++) deviations[i] = abs(calSample[i] - mid);
        int noise = median(deviations, CAL_SAMPLES) * 2;
        if (noise > NOISE_LIMIT) { showMessage("Unsteady", "reading", "Fix sensor mount"); break; }
        noise = max(noise, 5);  // minimum assumed noise = 0.5 mm
        cfg.baseline = mid;
        cfg.noise = noise;
        // Tablet heights are relative to the floor, so an earlier measurement stays valid.
        if (tabletEchoMagnitude() >= max(TABLET_MIN, 2 * noise)) {
          cfg.threshold = thresholdFor(noise, tabletEchoMagnitude());
        } else {
          cfg.smallestTablet = 0;
          cfg.threshold = constrain(max(THRESH_MIN, noise * 3 + 5), THRESH_MIN, THRESH_MAX);
        }
        saveConfig();
        resetTrayCounts();
        showMessage("Tray", "zeroed", "Now measure tablet");
      } else {
        int signedHeight = (int)cfg.baseline - mid;
        int magnitude = abs(signedHeight);
        if (magnitude < max(TABLET_MIN, 3 * (int)cfg.noise)) {
          showMessage("No clear tablet", "echo", "Aim sensor at tablet");
          break;
        }
        // Measure tablet direction as well as magnitude; a farther echo is valid.
        setTabletEchoCalibration(signedHeight);
        cfg.threshold = thresholdFor(cfg.noise, magnitude);
        saveConfig();
        resetTrayCounts();
        showMessage("Tablet", "seen", "Sensitivity set");
      }
      break;
    }

    case ST_ALIGN_JOG:
      // Let the last half-step finish before releasing the coils.
      if (stepsLeft > 0 || micros() - lastStepUs < STEP_INTERVAL_US) break;
      coilsOff();
      if (sel || btnSelect.stable == LOW) {  // hold SELECT to keep moving
        if (position >= 0) savePosition(-1);
        startMove(JOG_STEPS);
      }
      if (ok) enter(ST_ALIGN_SET);
      if (back) home();
      break;

    case ST_ALIGN_SET:
      listInput(sel, 6);
      if (ok) { savePosition(cursor); showMessage("Position", "saved"); }
      if (back) enter(ST_ALIGN_JOG);
      break;

    case ST_DUE: {
      int i = pendingSlot();
      if (i < 0) { home(); break; }
      if (ok) { snoozed = true; snoozeFrom = millis(); target = i; request(DO_DISPENSE); }
      else if (sel) { snoozed = true; snoozeFrom = millis(); home(); }
      else if (back) {
        if (skipArmed) { markDoseHandled(i); home(); }
        else skipArmed = true;
      }
      break;
    }

    case ST_GATE_CHECK:
      if (back) showMessage("Fix the", "flap", "Carousel locked");
      else if (ok && millis() - gateClosedAt >= cfg.returnMs) { gateFlushConfirmed = true; demoGateReady = true; request(action); }
      break;

    case ST_MESSAGE:
      if (ok || back || (msgTimeout && elapsed >= msgTimeout)) home();
      break;

    // ---------- Dispensing sequence ----------
    case ST_ROTATE:
      if (interlockStop) {
        showMessage("Stopped", "", "Align before use");
      } else if (back) {
        stepsLeft = 0;
        coilsOff();
        showMessage("Stopped", "", "Align before use");
      } else if (stepsLeft == 0) {
        enter(ST_SETTLE);
      }
      break;

    case ST_SETTLE:
      if (back) { coilsOff(); showMessage("Stopped", "", "Align before use"); break; }
      if (elapsed < SETTLE_MS) break;
      coilsOff();
      savePosition(target);  // every path below leaves this state, so NVS is written once
      if (action == DO_TEST_MOVE) { showMessage("Move done", "", "Check alignment"); break; }
      // Re-check after the move: never open onto a full tray or a dead sensor.
      // Only confirmed problems abort: a single bad echo must not.
      if (presentCount >= CONFIRM_READS || errorCount >= ERROR_READS) { showMessage("Check", "tray"); break; }
      markDoseHandled(target);  // before opening: never dispense the same dose twice
      gateOpen();
      enter(ST_DROP);
      break;

    case ST_DROP:
      if (back || elapsed >= cfg.dropMs) {
        gateClose();
        if (back) showMessage("Cancelled", "", "Check tray and flap");
        else enter(ST_RETURN);
      }
      break;

    case ST_RETURN:
      if (back) { showMessage("Cancelled", "", "Check tray and flap"); break; }
      if (elapsed >= cfg.returnMs) { resetTrayCounts(); enter(ST_WAIT_MED); }
      break;

    case ST_WAIT_MED:
      if (back) showMessage("Cancelled", "", "Check the tray");
      else if (errorCount >= ERROR_READS) showMessage("Sensor", "Error", "Check the tray");
      else if (presentCount >= CONFIRM_READS) enter(ST_WAIT_COLLECT);
      else if (elapsed >= DETECT_TIMEOUT_MS) showMessage("Nothing", "seen", "Check tray/carousel");
      break;

    case ST_WAIT_COLLECT:
      if (back) showMessage("Not", "confirmed", "Pickup not detected");
      else if (errorCount >= ERROR_READS) showMessage("Sensor", "Error", "Check the tray");
      else if (emptyCount >= CONFIRM_READS)
        showMessage("Collection", "Detected", "Not proof swallowed", 5000);
      break;
  }
}

// ===================== Website =====================
const char *webState() {
  switch (state) {
    case ST_IDLE: return "idle";
    case ST_MESSAGE: return "message";
    case ST_GATE_CHECK: return "gate";
    case ST_ROTATE: case ST_SETTLE: return "turning";
    case ST_DROP: case ST_RETURN: return "dropping";
    case ST_WAIT_MED: return "checking";
    case ST_WAIT_COLLECT: return "collect";
    case ST_CAL_TRAY: return "zeroing";
    case ST_ALIGN_JOG: return "align";
    default: return "local";
  }
}

void sendStatus() {
  char clock[24] = "";
  if (rtcValid()) {
    RtcDateTime t = rtc.GetDateTime();
    snprintf(clock, sizeof(clock), "%04u-%02u-%02u %02u:%02u", t.Year(), t.Month(), t.Day(), t.Hour(), t.Minute());
  }
  static char j[2048];  // about 900 bytes used; fields are all bounded
  int n = snprintf(j, sizeof(j),
    "{\"state\":\"%s\",\"override\":%s,\"clock\":\"%s\",\"position\":%d,\"gate\":\"%s\",\"gateReady\":%s,\"tray\":\"%s\","
    "\"distance\":%d,\"rawDistance\":%d,\"height\":%d,\"baseline\":%u,\"noise\":%u,\"band\":%d,\"threshold\":%u,\"smallest\":%u,\"tabletFarther\":%s,"
    "\"validReads\":%lu,\"presentReads\":%d,\"emptyReads\":%d,\"errors\":%d,"
    "\"steps\":%u,\"reverse\":%u,\"drop\":%u,\"ret\":%u,\"due\":%d,\"message\":[\"%s\",\"%s\",\"%s\"],\"slots\":[",
    webState(), overrideMode ? "true" : "false", clock, position, gateCommandClosed ? "CLOSED" : "OPEN",
    (demoGateReady && gateCommandClosed && millis() - gateClosedAt >= cfg.returnMs) ? "true" : "false",
    trayText(), distance, lastRawDistance, (cfg.baseline && distance >= 0) ? (int)cfg.baseline - distance : 0,
    cfg.baseline, cfg.noise, emptyBand(cfg.noise, cfg.threshold), cfg.threshold, tabletEchoMagnitude(),
    tabletEchoFarther() ? "true" : "false",
    (unsigned long)validReadingCount, presentCount, emptyCount, errorCount,
    cfg.stepsPerRev, cfg.reverse, cfg.dropMs, cfg.returnMs, pendingSlot(), msg1, msg2, msg3);
  for (int i = 0; i < 6 && n < (int)sizeof(j); i++) {
    const Slot &s = cfg.slot[i];
    n += snprintf(j + n, sizeof(j) - n, "%s{\"label\":\"%s\",\"hour\":%u,\"minute\":%u,\"on\":%u}",
                  i ? "," : "", s.label, s.hour, s.minute, s.enabled);
  }
  if (n < (int)sizeof(j)) snprintf(j + n, sizeof(j) - n, "]}");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

// Reads an integer argument and rejects anything missing, non-numeric or out of range.
bool intArg(const char *name, int low, int high, int &out) {
  String v = server.arg(name);
  if (!v.length() || v.length() > 5) return false;
  for (char c : v)
    if (!isDigit(c)) return false;
  out = v.toInt();
  return out >= low && out <= high;
}

void reply(int code, const char *text) { server.send(code, "text/plain", text); }

void handleCommand() {
  // A custom header cannot be sent cross-site without permission, which blocks forged requests.
  if (server.header("X-DozNix") != "1") { reply(403, "Forbidden"); return; }
  String c = server.arg("c");
  bool moving = state == ST_ROTATE || state == ST_SETTLE || state == ST_DROP || state == ST_RETURN ||
                state == ST_WAIT_MED || state == ST_WAIT_COLLECT || state == ST_CAL_TRAY;

  if (c == "stop") {  // always allowed, even during local override
    if (moving || state == ST_GATE_CHECK) webBack = true;
    else if (state == ST_ALIGN_JOG) { stepsLeft = 0; coilsOff(); home(); }
    else if (!gateCommandClosed) {
      // If the gate was opened manually for a demo, STOP commands it closed.
      gateClose();
      gateFlushConfirmed = false;
      demoGateReady = false;
      demoGateNeedsConfirm = true;
      showMessage("Gate close cmd", "Inspect flap", "Confirm if flat");
    }
    reply(200, "OK");
    return;
  }
  if (overrideMode) { reply(409, "Local override is active on the device"); return; }

  if (c == "ok") {  // persistent header button: user confirms the flap is physically flat
    if (!gateCommandClosed) { reply(409, "Gate is commanded open; close and inspect it first"); return; }
    if (millis() - gateClosedAt < cfg.returnMs) { reply(409, "Wait for the flap return interval, then inspect it"); return; }
    if (state == ST_GATE_CHECK) {
      gateFlushConfirmed = true;
      demoGateReady = true;
      webOk = true;  // lets the state machine continue the requested carousel action
    } else if (state == ST_MESSAGE) {
      if (demoGateNeedsConfirm) {
        gateFlushConfirmed = true;
        demoGateReady = true;
        demoGateNeedsConfirm = false;
      }
      webOk = true;  // dismiss the message after accepting the physical confirmation
    } else if (state == ST_IDLE) {
      // The header confirmation is also available from every other menu while idle.
      gateFlushConfirmed = true;
      demoGateReady = true;
      demoGateNeedsConfirm = false;
    } else {
      reply(409, "Dispenser is busy; wait until movement finishes");
      return;
    }
    reply(200, "Flap confirmation accepted");
    return;
  }

  int a, b, d, e, f;
  if (c == "jog" || c == "setpos") {
    if (state != ST_ALIGN_JOG || stepsLeft > 0) { reply(409, "Start Align first"); return; }
    if (c == "jog") {
      if (!intArg("n", JOG_STEPS, JOG_STEPS * 8, a)) { reply(400, "Bad step count"); return; }
      if (position >= 0) savePosition(-1);
      startMove(a);
    } else {
      if (!intArg("n", 0, 5, a)) { reply(400, "Bad compartment"); return; }
      coilsOff();
      savePosition(a);
      showMessage("Position", "saved");
    }
    reply(200, "OK");
    return;
  }

  // Everything below needs the dispenser to be free.
  if (state != ST_IDLE && state != ST_MESSAGE) { reply(409, "Dispenser is busy"); return; }

  if (c == "gateclose") {
    // Release the thread so the spring/rubber band can return the hinged flap.
    // A human must inspect the flap and explicitly confirm it is physically flat.
    gateClose();
    gateFlushConfirmed = false;
    demoGateReady = false;
    demoGateNeedsConfirm = true;
    showMessage("Inspect gate", "Confirm flap", "only if fully flat");
  } else if (c == "gateopen") {
    // Manual gate testing is permitted only after a recent physical close confirmation.
    if (!gateCommandClosed) { reply(409, "Gate is already commanded open"); return; }
    if (!demoGateReady || !gateFlushConfirmed) { reply(409, "Close and physically confirm the flap first"); return; }
    if (stepsLeft > 0 || millis() - gateClosedAt < cfg.returnMs) { reply(409, "Wait for the gate return interval"); return; }
    gateOpen();
    demoGateReady = false;
    demoGateNeedsConfirm = false;
    showMessage("Gate opened", "Demo mode", "Close and inspect flap");
  } else if (c == "dispense") {
    if (!intArg("n", 0, 5, a)) { reply(400, "Bad compartment"); return; }
    target = a;
    request(DO_DISPENSE);
  } else if (c == "testmove") {
    request(DO_TEST_MOVE);
  } else if (c == "align") {
    request(DO_ALIGN);
  } else if (c == "trayzero") {
    startCalibration(false);
    enter(ST_CAL_TRAY);
  } else if (c == "tablet") {
    if (!cfg.baseline) { reply(409, "Zero the empty tray first"); return; }
    startCalibration(true);
    enter(ST_CAL_TRAY);
  } else if (c == "skip") {
    if (!intArg("n", 0, 5, a) || !dueDate[a]) { reply(400, "No due dose"); return; }
    markDoseHandled(a);
    home();
  } else if (c == "slot") {
    if (!intArg("n", 0, 5, a) || !intArg("hour", 0, 23, b) || !intArg("minute", 0, 59, d) || !intArg("on", 0, 1, e)) {
      reply(400, "Bad schedule");
      return;
    }
    Slot s;
    String name = server.arg("label");
    name.toUpperCase();
    int k = 0;
    for (char ch : name)
      if (k < LABEL_LEN && ch && strchr(CHARSET, ch)) s.label[k++] = ch;  // letters, digits, space only
    while (k < LABEL_LEN) s.label[k++] = ' ';
    s.label[LABEL_LEN] = 0;
    s.hour = b;
    s.minute = d;
    s.enabled = e;
    saveSlot(a, s);
    showMessage("Saved");
  } else if (c == "clock") {
    if (!intArg("year", 2025, 2040, a) || !intArg("month", 1, 12, b) || !intArg("day", 1, 31, d) ||
        !intArg("hour", 0, 23, e) || !intArg("minute", 0, 59, f) || d > daysInMonth(a, b)) {
      reply(400, "Bad date or time");
      return;
    }
    setClock(RtcDateTime(a, b, d, e, f, 0));
  } else if (c == "steps") {
    if (!intArg("n", SPR_MIN, SPR_MAX, a)) { reply(400, "Steps out of range"); return; }
    cfg.stepsPerRev = a;
    saveConfig();
    showMessage("Saved");
  } else if (c == "threshold") {
    if (!intArg("n", THRESH_MIN, THRESH_MAX, a)) { reply(400, "Sensitivity out of range"); return; }
    // Never allow a threshold below three times the measured noise plus margin.
    cfg.threshold = max(a, cfg.noise * 3 + 5);
    cfg.threshold = min((int)cfg.threshold, THRESH_MAX);
    saveConfig();
    resetTrayCounts();
    showMessage("Saved");
  } else if (c == "timing") {
    if (!intArg("drop", 1000, 10000, a) || !intArg("ret", 1500, 6000, b)) { reply(400, "Time out of range"); return; }
    cfg.dropMs = a;
    cfg.returnMs = b;
    saveConfig();
    showMessage("Saved");
  } else if (c == "reverse") {
    if (!intArg("n", 0, 1, a)) { reply(400, "Bad direction"); return; }
    if (cfg.reverse != a) {
      cfg.reverse = a;
      saveConfig();
      savePosition(-1);  // numbering must be checked again
      showMessage("Align", "again", "Direction changed");
    }
  } else if (c == "pass") {
    String next = server.arg("n");
    bool good = next.length() >= 8 && next.length() <= 16;
    for (char ch : next)
      if (ch < 33 || ch > 126) good = false;
    if (!good) { reply(400, "Use 8 to 16 characters, no spaces"); return; }
    apPass = next;
    prefs.putString("pass", apPass);
    newPassAt = millis() | 1;  // after the reply has gone out
  } else {
    reply(400, "Unknown command");
    return;
  }
  reply(200, "OK");
}

void startWebsite() {
  WiFi.mode(WIFI_AP);  // radio on first, so esp_random() is truly random
  apPass = prefs.getString("pass", "");
  if (apPass.length() < 8) {
    char p[9];
    snprintf(p, sizeof(p), "%08lu", (unsigned long)(esp_random() % 100000000UL));
    apPass = p;
    prefs.putString("pass", apPass);
  }
  if (!WiFi.softAP(AP_NAME, apPass.c_str())) Serial.println("Wi-Fi failed to start");
  static const char *headers[] = {"X-DozNix"};
  server.collectHeaders(headers, 1);
  server.on("/", HTTP_GET, []() { server.send_P(200, "text/html", PAGE); });
  server.on("/api/status", HTTP_GET, sendStatus);
  server.on("/api/cmd", HTTP_POST, handleCommand);
  server.enableDelay(false);  // the default 1 ms sleep would disturb step timing
  server.begin();
}

// ===================== Display =====================
// Every screen: small title, two big lines (10 characters each), up to two small hint lines.
void screen(const char *title, const char *big1, const char *big2 = "", const char *hint = "") {
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.print(title);
  oled.setTextSize(2);
  oled.setCursor(0, 12);
  oled.print(big1);
  oled.setCursor(0, 30);
  oled.print(big2);
  oled.setTextSize(1);
  oled.setCursor(0, 48);
  oled.print(hint);
}

void draw() {
  char t[24], b[16] = "";
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  switch (state) {
    case ST_IDLE: {
      int due = pendingSlot();
      oled.setCursor(0, 0);
      if (due >= 0) oled.printf("DOSE DUE: comp %d", due + 1);
      else oled.print("Use the website");
      oled.printf("\n\nWiFi: %s\nPass:%s\n192.168.4.1\n\nHold OK: override", AP_NAME, apPass.c_str());
      break;
    }
    case ST_MENU: {
      static const char *const items[] = {"Dispense", "Align", "Status", "Exit"};
      snprintf(t, sizeof(t), "OVERRIDE %d/4", cursor + 1);
      screen(t, items[cursor], "", "SEL=next  OK=open");
      break;
    }
    case ST_DISPENSE_PICK: {
      const Slot &s = cfg.slot[cursor];
      snprintf(t, sizeof(t), "DISPENSE %d/6", cursor + 1);
      if (s.enabled) snprintf(b, sizeof(b), "%02d:%02d", s.hour, s.minute);
      else strcpy(b, "off");
      screen(t, s.label, b, "SEL=next  OK=choose");
      break;
    }
    case ST_STATUS: {
      oled.setCursor(0, 0);
      if (rtcValid()) {
        RtcDateTime now = rtc.GetDateTime();
        oled.printf("%02u/%02u/%04u  %02u:%02u\n\n", now.Day(), now.Month(), now.Year(), now.Hour(), now.Minute());
      } else {
        oled.print("Clock not set\n\n");
      }
      if (position < 0) oled.println("Comp: unknown");
      else oled.printf("Comp: %d (estimate)\n", position + 1);
      oled.printf("Gate cmd: %s\n", gateCommandClosed ? "CLOSED" : "OPEN");
      oled.printf("%s\n\n", trayText());
      if (position < 0) oled.print("Needs align");
      else if (errorCount >= ERROR_READS) oled.print("Sensor fault");
      else if (!cfg.baseline || !rtcValid()) oled.print("Setup incomplete");
      else oled.print("Ready");
      break;
    }
    case ST_CAL_TRAY:
      snprintf(b, sizeof(b), "%d/%d", calCount, CAL_SAMPLES);
      screen("TRAY SENSOR", calTablet ? "Tablet" : "Zeroing", b, "Keep still / BACK=cancel");
      break;
    case ST_ALIGN_JOG:
      screen("ALIGN", "Turn to", "opening", "Hold SEL to turn\nOK=done  BACK=exit");
      break;
    case ST_ALIGN_SET:
      snprintf(b, sizeof(b), "%d", cursor + 1);
      screen("OVER THE OPENING", "Number", b, "SEL=change OK=save");
      break;
    case ST_DUE: {
      int i = pendingSlot();
      if (i < 0) break;
      snprintf(t, sizeof(t), "DOSE DUE  comp %d", i + 1);
      screen(t, cfg.slot[i].label, "Give now?",
             skipArmed ? "BACK again = SKIP" : "OK=yes  SEL=later\nBACK=skip");
      break;
    }
    case ST_GATE_CHECK: screen("CHECK THE GATE", "Flap flat?", "", "OK=yes  BACK=no"); break;
    case ST_MESSAGE: screen("", msg1, msg2, msg3); break;
    case ST_ROTATE: screen("", "Turning", "", "BACK=STOP"); break;
    case ST_SETTLE: screen("", "Wait..."); break;
    case ST_DROP: screen("", "Gate", "opening", "BACK=cancel"); break;
    case ST_RETURN: screen("", "Gate", "closing"); break;
    case ST_WAIT_MED: screen("", "Checking", "tray", "BACK=cancel"); break;
    case ST_WAIT_COLLECT: screen("Medicine detected", "Take your", "medicine", "BACK=give up"); break;
  }
  oled.display();
}

// ===================== DozNix branded boot splash =====================
// Six orbiting points represent the six-compartment carousel.
void drawBootSplash() {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  // Geometric hexagon mark, centered above the wordmark.
  oled.drawLine(64, 3, 78, 11, SSD1306_WHITE);
  oled.drawLine(78, 11, 78, 27, SSD1306_WHITE);
  oled.drawLine(78, 27, 64, 35, SSD1306_WHITE);
  oled.drawLine(64, 35, 50, 27, SSD1306_WHITE);
  oled.drawLine(50, 27, 50, 11, SSD1306_WHITE);
  oled.drawLine(50, 11, 64, 3, SSD1306_WHITE);
  oled.fillCircle(64, 7, 2, SSD1306_WHITE);
  oled.fillCircle(75, 13, 2, SSD1306_WHITE);
  oled.fillCircle(75, 25, 2, SSD1306_WHITE);
  oled.fillCircle(64, 31, 2, SSD1306_WHITE);
  oled.fillCircle(53, 25, 2, SSD1306_WHITE);
  oled.fillCircle(53, 13, 2, SSD1306_WHITE);
  // Capsule at the center of the six-position carousel.
  oled.drawRoundRect(58, 15, 12, 8, 4, SSD1306_WHITE);
  oled.drawLine(64, 16, 64, 22, SSD1306_WHITE);
  oled.setTextSize(2);
  oled.setCursor(18, 39);
  oled.print("DozNix");
  oled.setTextSize(1);
  oled.setCursor(15, 57);
  oled.print("SMART MEDICATION SYSTEM");
  oled.display();
  delay(1400);
}

// ===================== Self-check =====================
void selfCheck() {
  int total = 0;
  for (int i = 0; i < 6; i++) total += stepsBetween(i, (i + 1) % 6, 4096);
  bool ok = total == 4096 && stepsBetween(2, 2, 4096) == 0 && daysInMonth(2028, 2) == 29 && daysInMonth(2027, 2) == 28;
  const int sample[5] = {805, 799, 1500, 801, 300};  // two bad echoes must not move the median
  ok = ok && median(sample, 5) == 801 && thresholdFor(5, 35) == 20 && emptyBand(5, 20) == 10;
  Serial.println(ok ? "Self-check OK" : "SELF-CHECK FAILED");
}

// ===================== Setup / loop =====================
void setup() {
  // Safe outputs first: motor off, gate commanded closed.
  for (int i = 0; i < 4; i++) pinMode(PIN_COIL[i], OUTPUT);
  coilsOff();
  gateServo.setPeriodHertz(50);
  gateServo.attach(PIN_SERVO, 500, 2400);
  gateClose();

  Serial.begin(115200);
  pinMode(PIN_SELECT, INPUT_PULLUP);
  pinMode(PIN_CONFIRM, INPUT_PULLUP);
  pinMode(PIN_BACK, INPUT_PULLUP);
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);

  // The S3 default I2C pins (8, 9) are used by other parts here, so set them explicitly.
  Wire.begin(PIN_SDA, PIN_SCL);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, 0x3C, true, false)) {
    Serial.println("OLED init failed: check wiring and address");
    while (true) delay(1000);
  }

  drawBootSplash();
  rtc.Begin();  // the time is never set automatically
  loadStorage();
  selfCheck();
  startWebsite();
  enter(ST_IDLE);
}

void loop() {
  bool sel = pressed(btnSelect);
  bool ok = pressed(btnConfirm);
  bool back = pressed(btnBack);
  bool anyButton = sel || ok || back;

  server.handleClient();  // shortcut: a stalled client can pause the loop; BACK waits until it returns
  if (webOk) ok = true;
  if (webBack) back = true;
  webOk = webBack = false;

  // Emergency override: hold CONFIRM while the dispenser is free.
  static bool holdUsed = false;
  static uint32_t lastButton = 0;
  if (anyButton || btnSelect.stable == LOW) lastButton = millis();
  if (btnConfirm.stable == HIGH) holdUsed = false;
  else if (!holdUsed && millis() - btnConfirm.changedAt >= HOLD_MS && (state == ST_IDLE || state == ST_MESSAGE)) {
    holdUsed = true;
    overrideMode = true;
    lastButton = millis();
    enter(ST_MENU);
  }
  // A forgotten override must not lock out the website. Never cuts a running sequence.
  if (overrideMode && millis() - lastButton >= OVERRIDE_IDLE_MS &&
      (state == ST_MENU || state == ST_DISPENSE_PICK || state == ST_STATUS || state == ST_MESSAGE || state == ST_DUE)) {
    overrideMode = false;
    home();
  }

  if (newPassAt && millis() - newPassAt >= 1000) {
    newPassAt = 0;
    WiFi.softAP(AP_NAME, apPass.c_str());
  }

  stepperService();
  sensorService();

  static uint32_t lastCheck = 0;
  if (stepsLeft == 0 && millis() - lastCheck >= 1000) {
    lastCheck = millis();
    checkSchedule();
  }

  State before = state;
  handleState(sel, ok, back);

  // Screen transfers take ~25 ms, so never redraw while the motor is stepping.
  static uint32_t lastDraw = 0;
  bool changed = sel || ok || back || state != before;
  if (state == ST_ROTATE ? state != before : stepsLeft == 0 && (changed || millis() - lastDraw >= 250)) {
    lastDraw = millis();
    draw();
  }
}