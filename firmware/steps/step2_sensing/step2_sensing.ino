/*
 * Step 2: reading the signal and sensing the beats
 * Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * - The timer (100 us) plays an ECG on the DAC (GPIO 25): this is the simulated heart.
 * - A wire brings this signal back to the ADC (GPIO 34): this is the sensing channel.
 * - Every 2 ms (500 Hz), loop() reads the ADC and looks for a rising threshold crossing
 *   outside the refractory period, so each QRS is sensed once.
 * - Each QRS gives a green flash, an RR interval and a heart rate (mean of 4 RR).
 * - The samples go to the computer over UART as CSV: t_ms,adc,evt.
 *
 * Wiring: GPIO 25 -> GPIO 34 (wire); GPIO 18 -> green LED + 220 ohms -> GND.
 * Serial commands: "coeur <bpm>" (heart rate), "seuil <0-4095>" (threshold), "traces 0|1".
 * Board: ESP32 Dev Module, Arduino core for ESP32 3.x. Serial monitor at 115200 baud.
 */
#include "ecg_wave.h"

// 0: real board, the ADC reads the DAC through the wire GPIO 25 -> 34.
// 1: Wokwi simulator (no DAC): the sample being played is read directly.
#define SOFTWARE_LOOPBACK 0
volatile byte lastDac = BASELINE;   // last sample sent to the DAC

#define PIN_DAC_ECG    25
#define PIN_ADC_ECG    34
#define PIN_LED_SENSE 18

// Settings
uint32_t heartBpm   = 75;    // rate of the simulated heart
int      threshold      = 2500;  // sensing threshold (12-bit ADC: 0 to 4095)
uint32_t refractoryMs     = 250;   // refractory period after a QRS [ms]
bool     traces     = true;  // send CSV to the computer

// Shared with the interrupt
hw_timer_t *timer = NULL;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t t_ms = 0;          // time base [ms]
volatile uint8_t  subTicks = 0;     // 10 x 100 us = 1 ms
volatile uint8_t  ticksAcq = 0;      // 20 x 100 us = 2 ms
volatile uint32_t samplesPending = 0;  // samples waiting for loop()
volatile int      sampleTicks = 23;       // 100 us ticks per ECG sample
volatile int      delayIndex = 0;
volatile int      sampleIndex = 0;

// Number of 100 us ticks per sample for a given rate
int ticksFor(uint32_t bpm) {
  int n = (int)((600000UL + bpm * NECGSamples / 2) / (bpm * NECGSamples));   // rounded: 60 s / (bpm x 350) / 100 us
  return n < 1 ? 1 : n;
}

void IRAM_ATTR onTimer() {
  portENTER_CRITICAL_ISR(&mux);
  if (++subTicks >= 10) { subTicks = 0; t_ms++; }
  // Simulated heart: one ECG sample every sampleTicks x 100 us
  if (++delayIndex >= sampleTicks) {
    delayIndex = 0;
    lastDac = EcgWaveForm[sampleIndex];
    dacWrite(PIN_DAC_ECG, lastDac);
    if (++sampleIndex >= NECGSamples) sampleIndex = 0;
  }
  // Ask for a sample every 2 ms
  if (++ticksAcq >= 20) { ticksAcq = 0; samplesPending++; }
  portEXIT_CRITICAL_ISR(&mux);
}

// Handles one sample: sensing, RR, heart rate
void handleSample(uint32_t t) {
  static int previous = 0;
  static uint32_t lastQrs = 0;
  static uint32_t rrHist[4] = {0};
  static int nRR = 0, iRR = 0;
  static uint32_t ledUntil = 0;

#if SOFTWARE_LOOPBACK
  int x = lastDac * 16;               // 8 bits -> about 12 bits
#else
  int x = analogRead(PIN_ADC_ECG);
#endif
  char evt = 0;

  // Rising threshold crossing, outside the refractory period
  bool outsideRefractory = (t - lastQrs) >= refractoryMs;
  if (outsideRefractory && previous < threshold && x >= threshold) {
    evt = 'S';
    if (lastQrs > 0) {
      uint32_t rr = t - lastQrs;                        // RR interval [ms]
      rrHist[iRR] = rr; iRR = (iRR + 1) % 4; if (nRR < 4) nRR++;
      uint32_t sum = 0;
      for (int k = 0; k < nRR; k++) sum += rrHist[k];
      float fc = 60000.0f * nRR / sum;                   // heart rate = 60000 / mean RR [bpm]
      if (!traces) Serial.printf("# QRS at t = %lu ms, RR = %lu ms, heart rate = %.1f bpm\n",
                                 (unsigned long)t, (unsigned long)rr, fc);
    }
    lastQrs = t;
    digitalWrite(PIN_LED_SENSE, HIGH);
    ledUntil = t + 60;
  }
  previous = x;
  if (ledUntil && (int32_t)(t - ledUntil) >= 0) { digitalWrite(PIN_LED_SENSE, LOW); ledUntil = 0; }

  // To the computer: one line per sample
  if (traces) {
    if (evt) Serial.printf("%lu,%d,%c\n", (unsigned long)t, x, evt);
    else     Serial.printf("%lu,%d,\n", (unsigned long)t, x);
  }
}

void handleCommand(String line) {
  line.trim();
  int sp = line.indexOf(' ');
  String name = sp < 0 ? line : line.substring(0, sp);
  long v = sp < 0 ? -1 : line.substring(sp + 1).toInt();
  if (name == "coeur" && v >= 20 && v <= 200) {
    heartBpm = v;
    portENTER_CRITICAL(&mux); sampleTicks = ticksFor(heartBpm); portEXIT_CRITICAL(&mux);
    Serial.printf("# OK coeur %ld bpm\n", v);
  } else if (name == "seuil" && v >= 500 && v <= 4000) {
    threshold = v; Serial.printf("# OK seuil %ld\n", v);
  } else if (name == "traces" && (v == 0 || v == 1)) {
    traces = v; if (traces) Serial.println("t_ms,adc,evt");
  } else {
    Serial.println("# ERROR: coeur 20-200, seuil 500-4000, traces 0|1");
  }
}

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  Serial.setTimeout(50);              // read commands without blocking for long
  pinMode(PIN_LED_SENSE, OUTPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_ADC_ECG, ADC_11db);   // range: 0 to about 3.1 V
  dacWrite(PIN_DAC_ECG, BASELINE);                // first DAC access, outside the interrupt
  sampleTicks = ticksFor(heartBpm);

  timer = timerBegin(1000000);                      // 1 MHz
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);                  // every 100 us

  Serial.printf("\n# Step 2: heart %lu bpm, threshold %d, refractory period %lu ms\n",
                (unsigned long)heartBpm, threshold, (unsigned long)refractoryMs);
  if (traces) Serial.println("t_ms,adc,evt");
}

void loop() {
  // One sample per 2 ms tick of the timer
  portENTER_CRITICAL(&mux);
  bool due = samplesPending > 0;
  if (due) samplesPending--;
  uint32_t t = t_ms;
  portEXIT_CRITICAL(&mux);
  if (due) handleSample(t);

  if (Serial.available()) handleCommand(Serial.readStringUntil('\n'));
}
