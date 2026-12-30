/*
 * Step 3: pacing on demand (VVI mode)
 * Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * - A pulse is sent if no beat is sensed during the escape interval (60000 / pacing rate).
 * - If a beat comes first, pacing is inhibited.
 * - The rate can be changed over the serial link.
 * Alarms: pause, flat signal, tachycardia -> yellow LED.
 *
 * Wiring: GPIO 25 -> GPIO 34 (wire); GPIO 23 -> oscilloscope;
 *         LED + 220 ohms -> GND: red GPIO 19, green GPIO 18, yellow GPIO 21.
 * Commands: freq <bpm> (pacing rate), seuil <n> (threshold), refr <ms> (refractory period),
 *           coeur <bpm> (heart rate), mode_coeur normal|bloc|asystolie (heart),
 *           traces 0|1, etat (status).
 * Board: ESP32 Dev Module, Arduino core for ESP32 3.x. Serial monitor at 115200 baud.
 */
#include "ecg_wave.h"

// 0: real board, the ADC reads the DAC through the wire GPIO 25 -> 34.
// 1: Wokwi simulator (no DAC): the sample being played is read directly.
#define SOFTWARE_LOOPBACK 0
volatile byte lastDac = BASELINE;   // last sample sent to the DAC

#define PIN_DAC_ECG    25
#define PIN_ADC_ECG    34
#define PIN_PACE       23
#define PIN_LED_PACE   19
#define PIN_LED_SENSE 18
#define PIN_LED_ALARM 21

enum HeartMode { HEART_NORMAL, HEART_BLOCK, HEART_ASYSTOLE };
const char *HEART_NAMES[] = { "normal", "bloc", "asystolie" };

// Settings
uint32_t pacingRate = 60;     // pacing rate [bpm] -> escape interval = 60000 / pacingRate
int      threshold    = 2500;   // sensing threshold
uint32_t refractoryMs   = 250;    // refractory period [ms]
uint32_t maxRate     = 120;    // tachycardia alarm above this [bpm]
uint32_t heartBpm = 75;     // rate of the simulated heart
bool     traces   = false;  // CSV to the computer

// Shared with the interrupt
hw_timer_t *timer = NULL;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t t_ms = 0;
volatile uint8_t  subTicks = 0, ticksAcq = 0;
volatile uint32_t samplesPending = 0;
volatile int      sampleTicks = 23, delayIndex = 0, sampleIndex = 0;
volatile bool     beatPlayed = true;    // the current cycle holds a beat
volatile uint32_t cycleCount = 0;
volatile uint8_t  heartMode = HEART_NORMAL;
volatile bool     captureRequest = false;  // the simulated heart answers the pulse
volatile uint16_t pulseTicks = 0, ticksLed = 0;

// State (loop)
uint32_t lastEvent = 0, lastQrs = 0, sensedCount = 0, pacedCount = 0;
uint32_t rr = 0; float fc = 0;

int ticksFor(uint32_t bpm) {
  int n = (int)((600000UL + bpm * NECGSamples / 2) / (bpm * NECGSamples));   // rounded
  return n < 1 ? 1 : n;
}

void IRAM_ATTR onTimer() {
  portENTER_CRITICAL_ISR(&mux);
  if (++subTicks >= 10) { subTicks = 0; t_ms++; }
  // Capture: after a pulse, the simulated heart restarts at the QRS
  if (captureRequest) {
    captureRequest = false;
    sampleIndex = QRS_START; delayIndex = 0; beatPlayed = true;
  }
  if (++delayIndex >= sampleTicks) {
    delayIndex = 0;
    lastDac = beatPlayed ? EcgWaveForm[sampleIndex] : BASELINE;
    dacWrite(PIN_DAC_ECG, lastDac);
    if (++sampleIndex >= NECGSamples) {
      sampleIndex = 0;
      cycleCount++;
      if (heartMode == HEART_NORMAL)    beatPlayed = true;
      else if (heartMode == HEART_BLOCK) beatPlayed = (cycleCount % 3) != 0;  // 1 beat in 3 is missing
      else                          beatPlayed = false;                // asystole
    }
  }
  if (pulseTicks > 0 && --pulseTicks == 0) digitalWrite(PIN_PACE, LOW);
  if (ticksLed > 0 && --ticksLed == 0)             digitalWrite(PIN_LED_PACE, LOW);
  if (++ticksAcq >= 20) { ticksAcq = 0; samplesPending++; }
  portEXIT_CRITICAL_ISR(&mux);
}

void deliverPulse() {
  portENTER_CRITICAL(&mux);
  digitalWrite(PIN_PACE, HIGH);
  digitalWrite(PIN_LED_PACE, HIGH);
  pulseTicks = 10;     // 1 ms
  ticksLed = 400;          // 40 ms
  captureRequest = true;
  portEXIT_CRITICAL(&mux);
}

void recordEvent(uint32_t t) {
  // RR between two ventricular events (sensed or paced), heart rate over 4 RR
  static uint32_t previousEvent = 0, hist[4] = {0};
  static int n = 0, i = 0;
  if (previousEvent > 0) {
    rr = t - previousEvent;
    hist[i] = rr; i = (i + 1) % 4; if (n < 4) n++;
    uint32_t s = 0; for (int k = 0; k < n; k++) s += hist[k];
    fc = 60000.0f * n / s;
  }
  previousEvent = t;
}

void handleSample(uint32_t t) {
  static int previous = 0;
  static uint32_t greenLedUntil = 0, flatStart = 0;
#if SOFTWARE_LOOPBACK
  int x = lastDac * 16;               // 8 bits -> about 12 bits
#else
  int x = analogRead(PIN_ADC_ECG);
#endif
  char evt = 0;

  uint32_t sinceEvent = t - lastEvent;            // time since the last event
  uint32_t escapeInterval = 60000UL / pacingRate;  // escape interval [ms]

  // 1. Sensing: rising threshold crossing outside the refractory period
  if (sinceEvent >= refractoryMs && previous < threshold && x >= threshold) {
    evt = 'S';                                    // own beat: pacing inhibited
    lastEvent = t; lastQrs = t; sensedCount++;
    digitalWrite(PIN_LED_SENSE, HIGH); greenLedUntil = t + 60;
  }
  // 2. Pacing: nothing sensed during the escape interval
  else if (sinceEvent >= escapeInterval) {
    evt = 'P';
    deliverPulse();
    lastEvent = t; pacedCount++;
  }
  if (evt) recordEvent(t);
  previous = x;
  if (greenLedUntil && (int32_t)(t - greenLedUntil) >= 0) { digitalWrite(PIN_LED_SENSE, LOW); greenLedUntil = 0; }

  // 3. Signal alarms
  bool pause = t > 5000 && (t - lastQrs) > 3000;            // no own beat for 3 s
  if (x < 50) { if (!flatStart) flatStart = t; } else flatStart = 0;
  bool flat = flatStart && (t - flatStart) > 1000;            // no signal for 1 s
  bool tachy = fc > maxRate && (t - lastQrs) < 3000;          // own rhythm too fast
  digitalWrite(PIN_LED_ALARM, (pause || flat || tachy) ? HIGH : LOW);

  if (traces) {
    if (evt) Serial.printf("%lu,%d,%c\n", (unsigned long)t, x, evt);
    else     Serial.printf("%lu,%d,\n", (unsigned long)t, x);
  } else if (evt) {
    Serial.printf("# %s at t = %lu ms, RR = %lu ms, heart rate = %.1f bpm%s%s%s\n",
                  evt == 'S' ? "QRS sensed" : "PACED", (unsigned long)t,
                  (unsigned long)rr, fc, pause ? " [pause]" : "", flat ? " [flat signal]" : "",
                  tachy ? " [tachycardia]" : "");
  }
}

void printStatus() {
  Serial.printf("# rate=%lu bpm (escape interval=%lu ms) threshold=%d refractory=%lu ms | heart=%s %lu bpm\n",
                (unsigned long)pacingRate, (unsigned long)(60000UL / pacingRate), threshold,
                (unsigned long)refractoryMs, HEART_NAMES[heartMode], (unsigned long)heartBpm);
  Serial.printf("# heart rate=%.1f bpm RR=%lu ms sensed=%lu paced=%lu\n",
                fc, (unsigned long)rr, (unsigned long)sensedCount, (unsigned long)pacedCount);
}

// Serial interface: "name value", checked before being applied
void handleCommand(String line) {
  line.trim();
  if (!line.length()) return;
  int sp = line.indexOf(' ');
  String name = sp < 0 ? line : line.substring(0, sp);
  String val = sp < 0 ? "" : line.substring(sp + 1);
  long v = val.toInt();
  const char *err = NULL;
  // Numbers must be digits only (toInt() would read "30x" as 30)
  bool isNumber = val.length() > 0;
  for (unsigned i = 0; i < val.length(); i++) if (!isDigit(val[i])) isNumber = false;
  if ((name == "freq" || name == "seuil" || name == "refr" || name == "coeur") && !isNumber) {
    Serial.println("# ERROR whole number expected");
    return;
  }

  if (name == "etat") { printStatus(); return; }
  else if (name == "freq") {
    if (v < 30 || v > 120) err = "pacing rate must be 30 to 120 bpm";
    else if (60000L / v <= (long)refractoryMs) err = "pacing rate too high for the refractory period";
    else pacingRate = v;
  } else if (name == "seuil") {
    if (v < 1500 || v > 4000) err = "sensing threshold must be 1500 to 4000"; else threshold = v;
  } else if (name == "refr") {
    if (v < 250 || v > 500) err = "refractory period must be 250 to 500 ms";
    else if (v >= (long)(60000UL / pacingRate)) err = "refractory period must be shorter than the escape interval";
    else refractoryMs = v;
  } else if (name == "coeur") {
    if (v < 20 || v > 200) err = "heart rate must be 20 to 200 bpm";
    else { heartBpm = v; portENTER_CRITICAL(&mux); sampleTicks = ticksFor(v); portEXIT_CRITICAL(&mux); }
  } else if (name == "mode_coeur") {
    int m = -1;
    for (int k = 0; k < 3; k++) if (val == HEART_NAMES[k]) m = k;
    if (m < 0) err = "unknown heart: use normal, bloc or asystolie"; else heartMode = m;
  } else if (name == "traces") {
    traces = (v != 0); if (traces) Serial.println("t_ms,adc,evt");
    return;
  } else err = "commands: freq, seuil, refr, coeur, mode_coeur, traces, etat";

  if (err) Serial.printf("# ERROR %s\n", err);
  else     Serial.printf("# OK %s %s\n", name.c_str(), val.c_str());
}

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  Serial.setTimeout(50);
  pinMode(PIN_PACE, OUTPUT);       digitalWrite(PIN_PACE, LOW);
  pinMode(PIN_LED_PACE, OUTPUT);   digitalWrite(PIN_LED_PACE, LOW);
  pinMode(PIN_LED_SENSE, OUTPUT); digitalWrite(PIN_LED_SENSE, LOW);
  pinMode(PIN_LED_ALARM, OUTPUT); digitalWrite(PIN_LED_ALARM, LOW);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_ADC_ECG, ADC_11db);
  dacWrite(PIN_DAC_ECG, BASELINE);
  sampleTicks = ticksFor(heartBpm);

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);

  Serial.println("\n# Step 3: pacing on demand (VVI)");
  printStatus();
}

void loop() {
  portENTER_CRITICAL(&mux);
  bool due = samplesPending > 0;
  if (due) samplesPending--;
  uint32_t t = t_ms;
  portEXIT_CRITICAL(&mux);
  if (due) handleSample(t);

  if (Serial.available()) handleCommand(Serial.readStringUntil('\n'));
}
