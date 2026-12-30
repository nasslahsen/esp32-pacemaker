/*
 * Step 4: watching the program with a watchdog
 * Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * - The task watchdog restarts the board if it is not fed for 1 s.
 * - loop() feeds it on every turn, after its work.
 * - The serial command "bloquer" simulates a freeze (endless loop, watchdog not fed):
 *   the board must restart after 1 s.
 * - At start-up, the cause of the reset is read. After a watchdog reset, a real pacemaker
 *   would start in safe mode. Here it is printed and the yellow LED turns on.
 *
 * Wiring: GPIO 18 -> green LED (program running), GPIO 21 -> yellow LED (watchdog reset).
 * Board: ESP32 Dev Module, Arduino core for ESP32 3.x. Serial monitor at 115200 baud.
 */
#include <esp_task_wdt.h>

#define PIN_LED_ALIVE    18
#define PIN_LED_ALARM 21
const uint32_t WDT_TIMEOUT_MS = 1000;

const char *resetCause() {
  switch (esp_reset_reason()) {
    case ESP_RST_TASK_WDT:
    case ESP_RST_INT_WDT:
    case ESP_RST_WDT:     return "watchdog";
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW:      return "software";
    case ESP_RST_PANIC:   return "error (panic)";
    default:              return "other";
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  pinMode(PIN_LED_ALIVE, OUTPUT);
  pinMode(PIN_LED_ALARM, OUTPUT);

  const char *cause = resetCause();
  Serial.printf("\n# Step 4: start, cause of the reset: %s\n", cause);
  bool afterWatchdog = strcmp(cause, "watchdog") == 0;
  digitalWrite(PIN_LED_ALARM, afterWatchdog ? HIGH : LOW);
  if (afterWatchdog) Serial.println("# watchdog reset: a pacemaker would start in safe mode (VVI 60 bpm)");

  // Watchdog: 1 s, restart (panic) if a watched task does not feed it
  esp_task_wdt_config_t cfg = { .timeout_ms = WDT_TIMEOUT_MS, .idle_core_mask = 0, .trigger_panic = true };
  esp_task_wdt_reconfigure(&cfg);
  esp_task_wdt_add(NULL);              // watches the loop() task
  Serial.println("# type \"bloquer\" to simulate a freeze");
}

void loop() {
  // Simulated work: blink the green LED
  static uint32_t last = 0;
  if (millis() - last >= 500) {
    last = millis();
    digitalWrite(PIN_LED_ALIVE, !digitalRead(PIN_LED_ALIVE));
  }

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd == "bloquer") {
      Serial.printf("# simulated freeze at t = %lu ms: restart expected within %lu s\n",
                    (unsigned long)millis(), (unsigned long)(WDT_TIMEOUT_MS / 1000));
      while (true) { delay(100); }     // the watchdog is no longer fed
    }
  }

  esp_task_wdt_reset();                // feed the watchdog, once per turn
}
