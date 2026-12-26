/*
 * Étape 4 (Q16, Q38) : surveillance du programme par le watchdog
 * Projet pacemaker connecté, module Systèmes embarqués (Atman Jbari), UM6SS 2026-2027
 * Auteurs : Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * Principe :
 * - le watchdog de tâches (TWDT) redémarre la carte s'il n'est pas réarmé en 1 s ;
 * - loop() le réarme à chaque tour, après son travail utile ;
 * - la commande série "bloquer" simule un blocage (boucle infinie sans réarmement) :
 *   la carte doit redémarrer au bout de 1 s ;
 * - au démarrage, on lit la cause du reset : après un reset par watchdog, un vrai
 *   pacemaker repartirait en mode de sécurité (ici on l'affiche et on allume la LED jaune).
 *
 * Câblage : GPIO 18 -> LED verte (le programme tourne), GPIO 21 -> LED jaune (reset watchdog).
 * Carte : ESP32 Dev Module, core Arduino ESP32 3.x. Moniteur série à 115200 bauds.
 */
#include <esp_task_wdt.h>

#define PIN_LED_VIE    18
#define PIN_LED_ALARME 21
const uint32_t DELAI_WDT_MS = 1000;

const char *causeReset() {
  switch (esp_reset_reason()) {
    case ESP_RST_TASK_WDT:
    case ESP_RST_INT_WDT:
    case ESP_RST_WDT:     return "watchdog";
    case ESP_RST_POWERON: return "mise sous tension";
    case ESP_RST_SW:      return "logiciel";
    case ESP_RST_PANIC:   return "erreur (panic)";
    default:              return "autre";
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  pinMode(PIN_LED_VIE, OUTPUT);
  pinMode(PIN_LED_ALARME, OUTPUT);

  const char *cause = causeReset();
  Serial.printf("\n# Etape 4 : demarrage, cause du reset : %s\n", cause);
  bool apresWatchdog = strcmp(cause, "watchdog") == 0;
  digitalWrite(PIN_LED_ALARME, apresWatchdog ? HIGH : LOW);
  if (apresWatchdog) Serial.println("# reset par watchdog : un pacemaker repartirait en mode securite (VVI 60 bpm)");

  // Watchdog : 1 s, redémarrage (panic) si une tâche surveillée ne le réarme pas
  esp_task_wdt_config_t cfg = { .timeout_ms = DELAI_WDT_MS, .idle_core_mask = 0, .trigger_panic = true };
  esp_task_wdt_reconfigure(&cfg);
  esp_task_wdt_add(NULL);              // surveille la tâche de loop()
  Serial.println("# taper \"bloquer\" pour simuler un blocage");
}

void loop() {
  // Travail utile simulé : faire clignoter la LED verte
  static uint32_t dernier = 0;
  if (millis() - dernier >= 500) {
    dernier = millis();
    digitalWrite(PIN_LED_VIE, !digitalRead(PIN_LED_VIE));
  }

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd == "bloquer") {
      Serial.printf("# blocage simule a t = %lu ms : redemarrage attendu dans %lu s\n",
                    (unsigned long)millis(), (unsigned long)(DELAI_WDT_MS / 1000));
      while (true) { delay(100); }     // plus aucun réarmement
    }
  }

  esp_task_wdt_reset();                // réarmement, une fois par tour
}
