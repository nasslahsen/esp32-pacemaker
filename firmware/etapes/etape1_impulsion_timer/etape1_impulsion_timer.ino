/*
 * Étape 1 (Q11, Q35, Q36) : impulsion de stimulation périodique par timer matériel
 * Projet pacemaker connecté, module Systèmes embarqués (Atman Jbari), UM6SS 2026-2027
 * Auteurs : Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * Principe :
 * - le timer matériel interrompt toutes les 100 us (base de temps exacte) ;
 * - toutes les T = 60000 / FREQ_BPM ms, l'interruption lance une impulsion de 1 ms
 *   sur GPIO 23 et allume la LED rouge 40 ms (assez long pour être vue) ;
 * - aucune temporisation logicielle (pas de delay()) : le processeur reste libre.
 *
 * Câblage : GPIO 23 -> oscilloscope ; GPIO 19 -> LED rouge + 220 ohms -> GND.
 * Carte : ESP32 Dev Module, core Arduino ESP32 3.x. Moniteur série à 115200 bauds.
 */
#define PIN_STIM     23   // impulsion de stimulation simulée (oscilloscope)
#define PIN_LED_STIM 19   // LED rouge

const uint32_t FREQ_BPM = 60;                          // fréquence de stimulation
const uint32_t PERIODE_TICKS = 600000UL / FREQ_BPM;    // en ticks de 100 us (10000 = 1 s)

hw_timer_t *timer = NULL;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

volatile uint32_t ticks = 0;            // ticks de 100 us depuis le démarrage
volatile uint32_t compteur = 0;         // ticks depuis la dernière impulsion
volatile uint16_t ticksImpulsion = 0;   // durée restante de l'impulsion
volatile uint16_t ticksLed = 0;         // durée restante d'allumage de la LED
volatile uint32_t nbImpulsions = 0;
volatile uint32_t instantImpulsion = 0; // instant de la dernière impulsion [ticks]

// Interruption du timer, toutes les 100 us
void IRAM_ATTR onTimer() {
  portENTER_CRITICAL_ISR(&mux);
  ticks++;
  // Fin d'impulsion et de LED (décompte avant un nouveau départ : durée exacte)
  if (ticksImpulsion > 0 && --ticksImpulsion == 0) digitalWrite(PIN_STIM, LOW);
  if (ticksLed > 0 && --ticksLed == 0)             digitalWrite(PIN_LED_STIM, LOW);
  if (++compteur >= PERIODE_TICKS) {    // période écoulée : nouvelle impulsion
    compteur = 0;
    digitalWrite(PIN_STIM, HIGH);
    digitalWrite(PIN_LED_STIM, HIGH);
    ticksImpulsion = 10;                // 10 x 100 us = 1 ms
    ticksLed = 400;                     // 400 x 100 us = 40 ms
    nbImpulsions++;
    instantImpulsion = ticks;
  }
  portEXIT_CRITICAL_ISR(&mux);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_STIM, OUTPUT);     digitalWrite(PIN_STIM, LOW);
  pinMode(PIN_LED_STIM, OUTPUT); digitalWrite(PIN_LED_STIM, LOW);

  timer = timerBegin(1000000);              // compteur à 1 MHz : 1 tick = 1 us
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);          // alarme toutes les 100 us, rechargée

  Serial.printf("\n# Etape 1 : impulsion toutes les %lu ms (%lu bpm)\n",
                (unsigned long)(PERIODE_TICKS / 10), (unsigned long)FREQ_BPM);
}

void loop() {
  // La boucle ne fait qu'afficher : la cadence est tenue par le timer.
  static uint32_t vues = 0, precedent = 0;
  portENTER_CRITICAL(&mux);
  uint32_t n = nbImpulsions, t = instantImpulsion;
  portEXIT_CRITICAL(&mux);
  if (n != vues) {
    vues = n;
    Serial.printf("impulsion %lu a t = %.1f ms, intervalle = %.1f ms\n",
                  (unsigned long)n, t / 10.0, (t - precedent) / 10.0);
    precedent = t;
  }
}
