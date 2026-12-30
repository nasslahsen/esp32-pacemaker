/*
 * Step 1: periodic pacing pulse from a hardware timer
 * Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * - The hardware timer interrupts every 100 us, which gives an exact time base.
 * - Every 60000 / RATE_BPM ms, the interrupt starts a 1 ms pulse on GPIO 23 and lights
 *   the red LED for 40 ms, long enough to be seen.
 * - There is no delay(), so the processor stays free.
 *
 * Wiring: GPIO 23 -> oscilloscope; GPIO 19 -> red LED + 220 ohms -> GND.
 * Board: ESP32 Dev Module, Arduino core for ESP32 3.x. Serial monitor at 115200 baud.
 */
#define PIN_PACE     23   // simulated pacing pulse (oscilloscope)
#define PIN_LED_PACE 19   // red LED

const uint32_t RATE_BPM = 60;                          // pacing rate
const uint32_t PERIOD_TICKS = 600000UL / RATE_BPM;    // in 100 us ticks (10000 = 1 s)

hw_timer_t *timer = NULL;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

volatile uint32_t ticks = 0;            // 100 us ticks since start-up
volatile uint32_t counter = 0;         // ticks since the last pulse
volatile uint16_t pulseTicks = 0;   // time left in the pulse
volatile uint16_t ticksLed = 0;         // time left with the LED on
volatile uint32_t pulseCount = 0;
volatile uint32_t pulseTime = 0; // time of the last pulse [ticks]

// Timer interrupt, every 100 us
void IRAM_ATTR onTimer() {
  portENTER_CRITICAL_ISR(&mux);
  ticks++;
  // End of the pulse and of the LED (counted down before a new start, so the length is exact)
  if (pulseTicks > 0 && --pulseTicks == 0) digitalWrite(PIN_PACE, LOW);
  if (ticksLed > 0 && --ticksLed == 0)             digitalWrite(PIN_LED_PACE, LOW);
  if (++counter >= PERIOD_TICKS) {    // period over: new pulse
    counter = 0;
    digitalWrite(PIN_PACE, HIGH);
    digitalWrite(PIN_LED_PACE, HIGH);
    pulseTicks = 10;                // 10 x 100 us = 1 ms
    ticksLed = 400;                     // 400 x 100 us = 40 ms
    pulseCount++;
    pulseTime = ticks;
  }
  portEXIT_CRITICAL_ISR(&mux);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_PACE, OUTPUT);     digitalWrite(PIN_PACE, LOW);
  pinMode(PIN_LED_PACE, OUTPUT); digitalWrite(PIN_LED_PACE, LOW);

  timer = timerBegin(1000000);              // 1 MHz counter: 1 tick = 1 us
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);          // alarm every 100 us, reloaded

  Serial.printf("\n# Step 1: a pulse every %lu ms (%lu bpm)\n",
                (unsigned long)(PERIOD_TICKS / 10), (unsigned long)RATE_BPM);
}

void loop() {
  // The loop only prints: the timer keeps the pace.
  static uint32_t seen = 0, previous = 0;
  portENTER_CRITICAL(&mux);
  uint32_t n = pulseCount, t = pulseTime;
  portEXIT_CRITICAL(&mux);
  if (n != seen) {
    seen = n;
    Serial.printf("pulse %lu at t = %.1f ms, interval = %.1f ms\n",
                  (unsigned long)n, t / 10.0, (t - previous) / 10.0);
    previous = t;
  }
}
