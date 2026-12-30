/*
 * Connected pacemaker on an ESP32 (VVI mode)
 * Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <esp_task_wdt.h>
#include "web_page.h"
#include "detection.h"

// ---- Pins ----
#define PIN_DAC_ECG    25
#define PIN_ADC_ECG    34
#define PIN_RATE_KNOB 36
#define PIN_ADC_BATT   39
#define PIN_PACE       23
#define PIN_LED_PACE   19
#define PIN_LED_SENSE 18
#define PIN_LED_ALARM 21

// ---- ECG waveform ----
const byte EcgWaveForm[] = {
48,48,48,48,48,48,48,48,48,48,50,50,50,50,50,50,51,51,51,51,51,53,53,53,55,55,55,55,57,57,59,
61,61,61,63,63,65,65,65,67,67,67,69,69,69,69,69,69,67,67,67,65,65,65,63,61,61,61,59,57,55,55,
55,55,53,53,53,53,53,53,53,53,53,53,53,53,51,51,51,51,51,51,51,51,51,51,51,48,48,48,48,44,44,
42,42,40,38,36,34,30,28,26,24,22,22,22,24,26,30,36,42,51,61,71,83,99,114,130,148,165,185,201
,216,230,240,248,250,255,252,246,238,226,210,195,177,157,138,120,102,85,69,53,40,30,20,14,
8,4,2,2,2,4,6,10,12,14,18,22,24,28,32,34,38,40,42,42,44,44,44,46,46,46,48,48,48,48,48,48,48,48,
48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,50,50,50,50,50,50,51,51,51,51,52,52,54,54,
55,56,57,58,59,61,63,63,64,66,66,68,69,69,71,71,73,73,75,75,77,77,78,78,79,79,80,80,80,80,80,
80,79,79,78,78,77,76,75,75,74,73,72,71,70,67,67,66,65,63,62,60,59,57,56,55,54,52,52,52,51,51,
51,50,50,50,49,49,49,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,
48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,
48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48
};
const int NECGSamples = 350;
const int QRS_START   = 92;
const byte BASELINE = 48;

// ---- Pacing modes (NBG code) ----
enum PacingMode    { PM_VVI = 0, PM_VOO = 1, PM_OOO = 2 };
const char *PACING_NAMES[] = { "VVI", "VOO", "OOO" };

enum HeartMode { HEART_NORMAL = 0, HEART_BLOCK = 1, HEART_ASYSTOLE = 2, HEART_UNPLUGGED = 3 };
const char *HEART_NAMES[] = { "normal", "bloc", "asystolie", "debranche" };

// ---- Settings ----
struct Settings {
  uint8_t  pacingMode;
  uint16_t pacingRate;
  uint16_t threshold;
  bool     adaptive;
  uint16_t refractory;
  uint16_t maxRate;
  uint8_t  heartMode;
  uint16_t heartRate;
  bool     capture;
  bool     rateKnob;
  bool     battFromAdc;
  uint16_t simBatt_mV;
};
const Settings DEFAULT_SETTINGS = { PM_VVI, 60, 2500, true, 250, 120, HEART_NORMAL, 75, true, false, false, 3900 };
Settings P = DEFAULT_SETTINGS;
Preferences nvs;
const uint32_t NVS_VERSION = 4;

// ---- Shared with the interrupt ----
hw_timer_t *timer = NULL;
portMUX_TYPE timerMux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t acqTask = NULL;

volatile uint32_t t_ms = 0;
volatile uint16_t subTicks = 0;
volatile uint8_t  ticksAcq = 0;
volatile int      sampleTicks = 23;
volatile int      delayIndex = 0;
volatile int      sampleIndex = 0;
volatile bool     beatPlayed = true;
volatile uint32_t cycleCount = 0;
volatile uint8_t  heartModeIsr = HEART_NORMAL;
volatile bool     captureRequest = false;
volatile bool     beatPaced = false;
volatile uint32_t waitTicks = 0;
const int         QRS_TICKS = 23;
volatile uint16_t pulseTicks = 0;
volatile uint16_t paceLedTicks = 0;
volatile uint32_t lateSamples = 0;

// Interrupt every 100 us: clock in ms, ECG on the DAC, end of the pulse, wake-up of the acquisition task
void IRAM_ATTR onTimer() {
  BaseType_t wake = pdFALSE;
  portENTER_CRITICAL_ISR(&timerMux);

  // 10 interrupts = 1 ms
  if (++subTicks >= 10) { subTicks = 0; t_ms++; }

  // capture: the DAC jumps to the QRS, like a ventricle that answers the pulse
  if (captureRequest) {
    captureRequest = false;
    sampleIndex = QRS_START;
    delayIndex = 0;
    beatPlayed = true;
    beatPaced = true;
    waitTicks = 0;
  }

  // a paced QRS plays at a fixed speed; sampleTicks sets the rate of the simulated heart
  int ticksPerSample = beatPaced && sampleTicks > QRS_TICKS ? QRS_TICKS : sampleTicks;
  if (waitTicks > 0) {
    waitTicks--;
  }
  else if (++delayIndex >= ticksPerSample) {
    delayIndex = 0;
    byte v;
    if (heartModeIsr == HEART_UNPLUGGED) v = 0;
    else v = beatPlayed ? EcgWaveForm[sampleIndex] : BASELINE;
    dacWrite(PIN_DAC_ECG, v);
    if (++sampleIndex >= NECGSamples) {
      sampleIndex = 0;
      cycleCount++;
      if (beatPaced) {
        beatPaced = false;
        if (sampleTicks > QRS_TICKS) waitTicks = (uint32_t)(NECGSamples - QRS_START) * (sampleTicks - QRS_TICKS);
        dacWrite(PIN_DAC_ECG, BASELINE);
      }
      if (heartModeIsr == HEART_NORMAL)         beatPlayed = true;
      else if (heartModeIsr == HEART_BLOCK)      beatPlayed = (cycleCount % 3) != 0;
      else                                  beatPlayed = false;
    }
  }

  if (pulseTicks > 0 && --pulseTicks == 0) digitalWrite(PIN_PACE, LOW);
  if (paceLedTicks > 0 && --paceLedTicks == 0)     digitalWrite(PIN_LED_PACE, LOW);

  portEXIT_CRITICAL_ISR(&timerMux);

  // every 2 ms (500 Hz): wake the acquisition task
  if (++ticksAcq >= 20) {
    ticksAcq = 0;
    if (acqTask) vTaskNotifyGiveFromISR(acqTask, &wake);
  }
  if (wake) portYIELD_FROM_ISR();
}

uint32_t now() {
  portENTER_CRITICAL(&timerMux);
  uint32_t t = t_ms;
  portEXIT_CRITICAL(&timerMux);
  return t;
}

// ---- Pacemaker state ----
struct State {
  uint32_t lastEvent;
  uint32_t lastQrs;
  uint32_t rr;
  float    bpm;
  uint32_t sensedCount, pacedCount, inhibitedCount;
  int      adc;
  char     lastEventType;
  uint16_t batt_mV;
  uint8_t  battLevel;
  uint32_t alarmFlags;
};
volatile State E = {};
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;

#define ALARM_TACHY      (1u << 0)
#define ALARM_PAUSE      (1u << 1)
#define ALARM_SIGNAL     (1u << 2)
#define ALARM_SATURATION (1u << 3)
#define ALARM_BATT_ERI   (1u << 4)
#define ALARM_BATT_EOL   (1u << 5)
#define ALARM_LATE     (1u << 6)

const int BUFFER_SIZE = 2048;
struct Sample { uint32_t t; uint16_t adc; char evt; };
Sample buffer[BUFFER_SIZE];
volatile uint32_t writePos = 0;
uint32_t serialPos = 0;
bool serialTraces = false;
bool serialJson = false;

// ---- Pacing ----
// 1 ms pulse on GPIO 23, red LED on for 40 ms; the interrupt ends both
void deliverPulse() {
  portENTER_CRITICAL(&timerMux);
  digitalWrite(PIN_PACE, HIGH);
  digitalWrite(PIN_LED_PACE, HIGH);
  pulseTicks = 10;
  paceLedTicks   = 400;
  if (P.capture) captureRequest = true;
  portEXIT_CRITICAL(&timerMux);
}

// ---- Acquisition, sensing and VVI algorithm ----
void acquisitionTask(void *) {
  esp_task_wdt_add(NULL);
  Detector detector;
  uint32_t flatStart = 0, satStart = 0;
  int windowMin = 4095, windowMax = 0; uint32_t windowStart = 0;
  uint32_t rrHist[4] = {0}; int nRR = 0, iRR = 0;
  uint32_t senseLedUntil = 0;
  uint32_t lastT = 0;

  for (;;) {
    // wait for the interrupt; without it, the watchdog is not fed
    uint32_t n = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
    if (n == 0) continue;
    if (n > 1) lateSamples += n - 1;
    esp_task_wdt_reset();

    uint32_t t = now();
    int x = analogRead(PIN_ADC_ECG);
    char evt = 0;
    uint32_t alarms = E.alarmFlags & (ALARM_BATT_ERI | ALARM_BATT_EOL);

    uint32_t sinceEvent = t - E.lastEvent;
    uint32_t escapeInterval = 60000UL / P.pacingRate;

    // when the setting changes, the height of the beats is learned again
    if (detector.adaptive != P.adaptive) { detector.adaptive = P.adaptive; detector.restart(x); }
    detector.fixedThreshold = P.threshold;

    if (P.pacingMode == PM_VVI || P.pacingMode == PM_OOO) {
      // QRS sensed outside the refractory period (T wave, afterpotential): pacing is inhibited
      if (detector.sample(x, sinceEvent, P.refractory)) {
        evt = 'S';
        portENTER_CRITICAL(&stateMux);
        E.lastQrs = t;
        E.lastEvent = t;
        E.lastEventType = 'S';
        E.sensedCount++;
        if (P.pacingMode == PM_VVI) E.inhibitedCount++;
        portEXIT_CRITICAL(&stateMux);
        digitalWrite(PIN_LED_SENSE, HIGH);
        senseLedUntil = t + 60;
      }
    } else {
      detector.restart(x);
    }

    // no event during the escape interval: pace
    if (evt != 'S' && (P.pacingMode == PM_VVI || P.pacingMode == PM_VOO) && sinceEvent >= escapeInterval) {
      evt = 'P';
      deliverPulse();
      portENTER_CRITICAL(&stateMux);
      E.lastEvent = t;
      E.lastEventType = 'P';
      E.pacedCount++;
      portEXIT_CRITICAL(&stateMux);
    }
    if (evt) {
      if (lastT > 0) {
        uint32_t rr = t - lastT;
        rrHist[iRR] = rr; iRR = (iRR + 1) % 4; if (nRR < 4) nRR++;
        uint32_t s = 0; for (int k = 0; k < nRR; k++) s += rrHist[k];
        portENTER_CRITICAL(&stateMux);
        E.rr = rr;
        // heart rate averaged over the last 4 RR intervals
        E.bpm = 60000.0f * nRR / s;
        portEXIT_CRITICAL(&stateMux);
      }
      lastT = t;
    }
    if (senseLedUntil && (int32_t)(t - senseLedUntil) >= 0) {
      digitalWrite(PIN_LED_SENSE, LOW);
      senseLedUntil = 0;
    }

    // ---- Signal alarms ----
    if (E.bpm > P.maxRate && t - E.lastQrs < 3000) alarms |= ALARM_TACHY;
    // pause: no QRS sensed for 3 s
    if (P.pacingMode != PM_VOO && t > 5000 && t - E.lastQrs > 3000) alarms |= ALARM_PAUSE;
    if (x < windowMin) windowMin = x;
    if (x > windowMax) windowMax = x;
    static bool flatSignal = false;
    if (t - windowStart >= 2000) {
      flatSignal = (windowMax - windowMin) < 100;
      windowMin = 4095; windowMax = 0; windowStart = t;
    }
    if (flatSignal) alarms |= ALARM_SIGNAL;
    if (x < 50) { if (!flatStart) flatStart = t; if (t - flatStart > 1000) alarms |= ALARM_SIGNAL; }
    else flatStart = 0;
    if (x > 4050) { if (!satStart) satStart = t; if (t - satStart > 500) alarms |= ALARM_SATURATION; }
    else satStart = 0;
    if (lateSamples > 0) alarms |= ALARM_LATE;

    portENTER_CRITICAL(&stateMux);
    E.adc = x;
    E.alarmFlags = alarms;
    portEXIT_CRITICAL(&stateMux);

    uint32_t p = writePos;
    // ring buffer read by the serial link and the web server
    buffer[p % BUFFER_SIZE] = { t, (uint16_t)x, evt };
    writePos = p + 1;
  }
}

// ---- Simulated heart ----
void applyHeartRate() {
  float ts = 60.0f / (NECGSamples * (float)P.heartRate);
  int n = (int)(ts / 100e-6f + 0.5f);
  if (n < 1) n = 1;
  portENTER_CRITICAL(&timerMux);
  sampleTicks = n;
  heartModeIsr = P.heartMode;
  portEXIT_CRITICAL(&timerMux);
}

// ---- Battery ----
const uint16_t BATT_ERI_mV = 3500, BATT_EOL_mV = 3300, BATT_HYST_mV = 50;

void watchBattery() {
  uint16_t v;
  if (P.battFromAdc) {
    uint32_t s = 0;
    for (int k = 0; k < 16; k++) s += analogReadMilliVolts(PIN_ADC_BATT);
    v = (s / 16) * 2;
  } else {
    v = P.simBatt_mV;
  }
  uint8_t level = E.battLevel;
  if (v < BATT_EOL_mV) level = 2;
  else if (v < BATT_ERI_mV) level = (level == 2 && v < BATT_EOL_mV + BATT_HYST_mV) ? 2 : 1;
  else if (v >= BATT_ERI_mV + BATT_HYST_mV) level = 0;

  if (level == 2 && E.battLevel != 2) {
    P.pacingMode = PM_VVI; P.pacingRate = 60; P.refractory = 250;
    Serial.println(F("# WARNING battery at end of life: safe mode, VVI 60 bpm"));
  }
  portENTER_CRITICAL(&stateMux);
  E.batt_mV = v;
  E.battLevel = level;
  uint32_t a = E.alarmFlags & ~(ALARM_BATT_ERI | ALARM_BATT_EOL);
  if (level == 1) a |= ALARM_BATT_ERI;
  if (level == 2) a |= ALARM_BATT_EOL;
  E.alarmFlags = a;
  portEXIT_CRITICAL(&stateMux);
}

// ---- Checking and saving the settings ----
// Same check for serial, web and MQTT: returns NULL if accepted, or the error message
const char *setSetting(const String &name, const String &val) {
  long v = val.toInt();
  bool locked = (E.battLevel == 2);
  if (locked && name != "batterie" && name != "batt_adc" && name != "coeur" && name != "mode_coeur" && name != "pot")
    return "battery at end of life: settings locked";

  // Numbers must be digits only (toInt() would read "30x" as 30)
  if (name != "mode" && name != "mode_coeur") {
    bool isNumber = val.length() > 0 && val != "-";
    for (unsigned i = 0; i < val.length(); i++)
      if (!isDigit(val[i]) && !(i == 0 && val[i] == '-')) isNumber = false;
    if (!isNumber) return "whole number expected";
  }

  if (name == "mode") {
    String m = val; m.toUpperCase();
    if (m == "VVI") P.pacingMode = PM_VVI; else if (m == "VOO") P.pacingMode = PM_VOO;
    else if (m == "OOO") P.pacingMode = PM_OOO; else return "mode: VVI, VOO or OOO";
  } else if (name == "freq") {
    if (v < 30 || v > 120) return "pacing rate must be 30 to 120 bpm";
    if (60000L / v <= P.refractory) return "pacing rate too high for the refractory period";
    P.pacingRate = v;
  } else if (name == "seuil") {
    if (v < 1500 || v > 4000) return "sensing threshold must be 1500 to 4000";
    P.threshold = v;
  } else if (name == "seuil_auto") {
    if (v != 0 && v != 1) return "adaptive threshold must be 0 or 1";
    P.adaptive = v;
  } else if (name == "refr") {
    if (v < 250 || v > 500) return "refractory period must be 250 to 500 ms";
    if (v >= 60000L / P.pacingRate) return "refractory period must be shorter than the escape interval";
    if (v >= 60000L / P.maxRate) return "refractory period must be shorter than the RR of the tachycardia alarm";
    P.refractory = v;
  } else if (name == "fmax") {
    if (v < 100 || v > 200) return "tachycardia alarm must be 100 to 200 bpm";
    if (P.refractory >= 60000L / v) return "tachycardia alarm too high for the refractory period";
    P.maxRate = v;
  } else if (name == "coeur") {
    if (v < 20 || v > 200) return "heart rate must be 20 to 200 bpm";
    P.heartRate = v; P.rateKnob = false;
  } else if (name == "mode_coeur") {
    int m = -1;
    for (int k = 0; k < 4; k++) if (val == HEART_NAMES[k]) m = k;
    if (m < 0) return "unknown heart: use normal, bloc, asystolie or debranche";
    P.heartMode = m;
  } else if (name == "capture") {
    P.capture = (v != 0);
  } else if (name == "pot") {
    P.rateKnob = (v != 0);
  } else if (name == "batt_adc") {
    P.battFromAdc = (v != 0);
  } else if (name == "batterie") {
    if (v < 2500 || v > 4500) return "battery must be 2500 to 4500 mV";
    P.simBatt_mV = v; P.battFromAdc = false;
  } else {
    return "unknown setting";
  }
  applyHeartRate();
  return NULL;
}

void saveSettings() {
  nvs.putUInt("version", NVS_VERSION);
  nvs.putBytes("param", &P, sizeof(P));
}

void loadSettings() {
  if (nvs.getUInt("version", 0) == NVS_VERSION && nvs.getBytesLength("param") == sizeof(P)) {
    nvs.getBytes("param", &P, sizeof(P));
  } else {
    P = DEFAULT_SETTINGS;
  }
}

// ---- Serial interface ----
bool networkCommand(const String &name, const String &val);
String networkJson();

void printStatus() {
  Serial.printf("# mode=%s rate=%u bpm threshold=%u adaptive=%d refractory=%u ms alarm=%u | heart=%s %u bpm capture=%d\n",
    PACING_NAMES[P.pacingMode], P.pacingRate, P.threshold, P.adaptive, P.refractory, P.maxRate,
    HEART_NAMES[P.heartMode], P.heartRate, P.capture);
  Serial.printf("# heart rate=%.1f bpm RR=%lu ms sensed=%lu paced=%lu battery=%u mV alarms=0x%02lX\n",
    E.bpm, (unsigned long)E.rr, (unsigned long)E.sensedCount, (unsigned long)E.pacedCount,
    E.batt_mV, (unsigned long)E.alarmFlags);
}

void printHelp() {
  Serial.println(F("# Commands: mode VVI|VOO|OOO, freq <pacing bpm>, seuil <threshold 1500-4000>, seuil_auto 0|1 (adaptive threshold), refr <ms>, fmax <alarm bpm>"));
  Serial.println(F("#   coeur <heart bpm>, mode_coeur normal|bloc|asystolie|debranche, capture 0|1, pot 0|1"));
  Serial.println(F("#   batterie <mV>, batt_adc 0|1, traces 0|1, json 0|1, etat (status), sauver (save), defaut (reset), bloquer (freeze), aide (help)"));
  Serial.println(F("#   network: wifi_nom <name>, wifi_mdp <password>, ts_cle <ThingSpeak key>, id <name>, lat <deg>, lon <deg>, reseau (status)"));
}

void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) return;
  int sp = line.indexOf(' ');
  String name = (sp < 0) ? line : line.substring(0, sp);
  String val = (sp < 0) ? "" : line.substring(sp + 1);
  name.toLowerCase(); val.trim();

  if (name == "etat")        printStatus();
  else if (name == "aide")   printHelp();
  else if (name == "traces") { serialTraces = (val.toInt() != 0); serialPos = writePos;
                              if (serialTraces) Serial.println(F("t_ms,adc,evt")); }
  else if (name == "json")   serialJson = (val.toInt() != 0);
  else if (networkCommand(name, val)) {}
  else if (name == "sauver") { saveSettings(); Serial.println(F("# settings saved")); }
  else if (name == "defaut") { P = DEFAULT_SETTINGS; applyHeartRate(); Serial.println(F("# default settings")); }
  else if (name == "bloquer") {
    Serial.println(F("# simulated freeze: the watchdog must restart the board within 1 s"));
    vTaskSuspend(acqTask);
    while (true) { delay(100); }
  } else {
    const char *err = setSetting(name, val);
    if (err) { Serial.print(F("# ERROR ")); Serial.println(err); }
    else     { Serial.print(F("# OK ")); Serial.print(name); Serial.print(' '); Serial.println(val); }
  }
}

// ---- Web server ----
WebServer server(80);
const char *SSID_AP = "Pacemaker-ESP32";
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef MDP_POINT_ACCES
#define MDP_POINT_ACCES "change-me-before-use"
#endif
const char *AP_PASSWORD  = MDP_POINT_ACCES;
const char *bootReason = "";

String stateJson() {
  char b[700];
  uint32_t t = now();
  uint32_t total = E.sensedCount + E.pacedCount;
  snprintf(b, sizeof(b),
    "{\"t_ms\":%lu,\"mode\":\"%s\",\"freq\":%u,\"seuil\":%u,\"seuil_auto\":%d,\"refr\":%u,\"fmax\":%u,"
    "\"coeur\":%u,\"mode_coeur\":\"%s\",\"capture\":%d,\"bpm\":%.1f,\"rr\":%lu,"
    "\"detectes\":%lu,\"stimules\":%lu,\"pct_stim\":%.1f,\"dernier\":\"%c\",\"depuis_evt\":%lu,"
    "\"batt_mV\":%u,\"niveau_batt\":%u,\"anomalies\":%lu,\"retards\":%lu,\"demarrage\":\"%s\"",
    (unsigned long)t, PACING_NAMES[P.pacingMode], P.pacingRate, P.threshold, P.adaptive, P.refractory, P.maxRate,
    P.heartRate, HEART_NAMES[P.heartMode], P.capture, E.bpm, (unsigned long)E.rr,
    (unsigned long)E.sensedCount, (unsigned long)E.pacedCount,
    total ? 100.0f * E.pacedCount / total : 0.0f,
    E.lastEventType ? E.lastEventType : '-', (unsigned long)(t - E.lastEvent),
    E.batt_mV, E.battLevel, (unsigned long)E.alarmFlags, (unsigned long)lateSamples, bootReason);
  return String(b) + networkJson() + "}";
}

String ecgJson() {
  String s; s.reserve(8000);
  s = "{\"t\":[";
  uint32_t stop = writePos;
  uint32_t start = stop > 1500 ? stop - 1500 : 0;
  String adc = "],\"adc\":[", evt = "],\"evt\":[";
  bool isFirst = true;
  for (uint32_t i = start; i < stop; i++) {
    const Sample &e = buffer[i % BUFFER_SIZE];
    bool keep = ((i % 4) == 0) || e.evt;
    if (!keep) continue;
    if (!isFirst) { s += ','; adc += ','; }
    s += e.t; adc += e.adc;
    if (e.evt) { if (evt.length() > 9) evt += ','; evt += '['; evt += e.t; evt += ",\""; evt += e.evt; evt += "\"]"; }
    isFirst = false;
  }
  return s + adc + evt + "]}";
}

void webRoutes() {
  server.on("/", HTTP_GET, []() { server.send_P(200, "text/html", WEB_PAGE); });
  server.on("/api/etat", HTTP_GET, []() { server.send(200, "application/json", stateJson()); });
  server.on("/api/ecg", HTTP_GET, []() { server.send(200, "application/json", ecgJson()); });
  server.on("/api/config", HTTP_POST, []() {
    String errors;
    for (int i = 0; i < server.args(); i++) {
      const char *err = setSetting(server.argName(i), server.arg(i));
      if (err) { errors += err; errors += ". "; }
    }
    if (errors.length()) server.send(400, "application/json", "{\"ok\":false,\"erreur\":\"" + errors + "\"}");
    else { saveSettings(); server.send(200, "application/json", "{\"ok\":true}"); }
  });
  server.onNotFound([]() { server.send(404, "text/plain", "not found"); });
}

#include "connection.h"

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_PACE, OUTPUT);       digitalWrite(PIN_PACE, LOW);
  pinMode(PIN_LED_PACE, OUTPUT);   digitalWrite(PIN_LED_PACE, LOW);
  pinMode(PIN_LED_SENSE, OUTPUT); digitalWrite(PIN_LED_SENSE, LOW);
  pinMode(PIN_LED_ALARM, OUTPUT); digitalWrite(PIN_LED_ALARM, LOW);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_ADC_ECG, ADC_11db);
  analogSetPinAttenuation(PIN_ADC_BATT, ADC_11db);

  switch (esp_reset_reason()) {
    case ESP_RST_TASK_WDT: case ESP_RST_INT_WDT: case ESP_RST_WDT: bootReason = "watchdog"; break;
    case ESP_RST_POWERON: bootReason = "power on"; break;
    case ESP_RST_SW:      bootReason = "software"; break;
    case ESP_RST_PANIC:   bootReason = "watchdog or error (panic)"; break;
    case ESP_RST_BROWNOUT: bootReason = "brownout"; break;
    default:              bootReason = "other"; break;
  }
  nvs.begin("pacemaker", false);
  uint32_t bootCount = nvs.getUInt("demarrages", 0) + 1;
  nvs.putUInt("demarrages", bootCount);
  loadSettings();
  Serial.printf("\n# ESP32 pacemaker: start no. %lu, cause: %s\n", (unsigned long)bootCount, bootReason);
  // after an abnormal restart, start in safe mode
  esp_reset_reason_t r = esp_reset_reason();
  if (r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT || r == ESP_RST_PANIC || r == ESP_RST_BROWNOUT) {
    P.pacingMode = PM_VVI; P.pacingRate = 60;
    Serial.println(F("# abnormal restart: safe mode, VVI 60 bpm"));
  }

  // 1 s watchdog: a freeze is seen within 1 s
  esp_task_wdt_config_t cfg = { .timeout_ms = 1000, .idle_core_mask = 0, .trigger_panic = true };
  esp_task_wdt_reconfigure(&cfg);
  esp_task_wdt_add(NULL);

  applyHeartRate();
  dacWrite(PIN_DAC_ECG, BASELINE);
  E.lastEvent = 0;

  xTaskCreatePinnedToCore(acquisitionTask, "acq", 4096, NULL, 5, &acqTask, 1);

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(SSID_AP, AP_PASSWORD);
  webRoutes();
  server.begin();
  startNetwork();
  Serial.printf("# WiFi \"%s\", dashboard: http://%s/\n", SSID_AP, WiFi.softAPIP().toString().c_str());
  printHelp();
  printStatus();
}

void loop() {
  esp_task_wdt_reset();
  server.handleClient();
  applyMqttCommands();

  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') { handleCommand(line); line = ""; }
    else if (line.length() < 120) line += c;
  }

  if (serialTraces) {
    uint32_t stop = writePos;
    if (stop - serialPos > BUFFER_SIZE) serialPos = stop - BUFFER_SIZE;
    int n = 0;
    while (serialPos < stop && n < 64 && Serial.availableForWrite() > 24) {
      const Sample &e = buffer[serialPos % BUFFER_SIZE];
      Serial.printf("%lu,%u,%c\n", (unsigned long)e.t, e.adc, e.evt ? e.evt : '0');
      serialPos++; n++;
    }
  }

  static uint32_t tSlow = 0, tBatt = 0, tState = 0, tJson = 0;
  uint32_t t = now();
  if (serialJson && t - tJson >= 500 && Serial.availableForWrite() > 1000) {
    tJson = t; Serial.print('J'); Serial.println(stateJson());
  }
  if (t - tSlow >= 200) {
    tSlow = t;
    if (P.rateKnob) {
      uint16_t f = 40 + analogRead(PIN_RATE_KNOB) / 40;
      if (abs((int)f - (int)P.heartRate) > 1) { P.heartRate = f; applyHeartRate(); }
    }
    uint32_t a = E.alarmFlags;
    bool blink = (t / 400) % 2;
    bool led = (a & (ALARM_TACHY | ALARM_PAUSE | ALARM_SIGNAL | ALARM_SATURATION)) ||
               ((a & (ALARM_BATT_ERI | ALARM_BATT_EOL)) && blink);
    digitalWrite(PIN_LED_ALARM, led);
  }
  if (t - tBatt >= 1000) { tBatt = t; watchBattery(); }
  if (!serialTraces && t - tState >= 2000) {
    tState = t;
    Serial.printf("# heart rate=%.0f bpm RR=%lu ms | sensed=%lu paced=%lu | last=%c | battery=%u mV | alarms=0x%02lX\n",
      E.bpm, (unsigned long)E.rr, (unsigned long)E.sensedCount, (unsigned long)E.pacedCount,
      E.lastEventType ? E.lastEventType : '-', E.batt_mV, (unsigned long)E.alarmFlags);
  }
  delay(2);
}
