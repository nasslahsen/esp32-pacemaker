/*
 * Étape 2 (Q12 à Q15, Q32 à Q34, Q37) : acquisition et détection des battements
 * Projet pacemaker connecté, module Systèmes embarqués (Atman Jbari), UM6SS 2026-2027
 * Auteurs : Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * Principe :
 * - le timer (100 us) joue l'ECG du TP2 sur le DAC (GPIO 25) : c'est le cœur simulé ;
 * - un fil ramène ce signal sur l'ADC (GPIO 34) : c'est le canal de détection ;
 * - toutes les 2 ms (500 Hz), loop() lit l'ADC et cherche un franchissement montant
 *   du seuil, hors période réfractaire (une seule détection par QRS) ;
 * - à chaque QRS : LED verte, intervalle RR, fréquence cardiaque (moyenne sur 4 RR) ;
 * - les échantillons partent vers le PC par l'UART en CSV : t_ms,adc,evt.
 *
 * Câblage : GPIO 25 -> GPIO 34 (fil) ; GPIO 18 -> LED verte + 220 ohms -> GND.
 * Commandes série : "coeur <bpm>", "seuil <0-4095>", "traces 0|1".
 * Carte : ESP32 Dev Module, core Arduino ESP32 3.x. Moniteur série à 115200 bauds.
 */
#include "ecg_tp2.h"

// 0 : carte réelle, l'ADC lit le DAC par le fil GPIO 25 -> 34.
// 1 : simulateur Wokwi (DAC non simulé) : on lit directement l'échantillon joué.
#define BOUCLE_LOGICIELLE 0
volatile byte dernierDAC = LIGNE_BASE;   // dernier échantillon envoyé au DAC

#define PIN_DAC_ECG    25
#define PIN_ADC_ECG    34
#define PIN_LED_DETECT 18

// Réglages
uint32_t coeurBpm   = 75;    // rythme du cœur simulé
int      seuil      = 2500;  // seuil de détection (ADC 12 bits : 0 à 4095)
uint32_t refrMs     = 250;   // période réfractaire après un QRS [ms]
bool     traces     = true;  // envoi du CSV vers le PC

// Partagé avec l'interruption
hw_timer_t *timer = NULL;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t t_ms = 0;          // base de temps [ms]
volatile uint8_t  sousTicks = 0;     // 10 x 100 us = 1 ms
volatile uint8_t  ticksAcq = 0;      // 20 x 100 us = 2 ms
volatile uint32_t acqEnAttente = 0;  // échantillons à traiter par loop()
volatile int      NTimer = 23;       // ticks de 100 us par échantillon ECG
volatile int      indexDelai = 0;
volatile int      indSample = 0;

// Nombre de ticks de 100 us par échantillon pour un rythme donné (comme au TP2)
int ntimerPour(uint32_t bpm) {
  int n = (int)((600000UL + bpm * NECGSamples / 2) / (bpm * NECGSamples));   // arrondi   // 60 s / (bpm x 350) / 100 us
  return n < 1 ? 1 : n;
}

void IRAM_ATTR onTimer() {
  portENTER_CRITICAL_ISR(&mux);
  if (++sousTicks >= 10) { sousTicks = 0; t_ms++; }
  // Cœur simulé : un échantillon de l'ECG tous les NTimer x 100 us
  if (++indexDelai >= NTimer) {
    indexDelai = 0;
    dernierDAC = EcgWaveForm[indSample];
    dacWrite(PIN_DAC_ECG, dernierDAC);
    if (++indSample >= NECGSamples) indSample = 0;
  }
  // Demande d'acquisition toutes les 2 ms
  if (++ticksAcq >= 20) { ticksAcq = 0; acqEnAttente++; }
  portEXIT_CRITICAL_ISR(&mux);
}

// Traitement d'un échantillon : détection, RR, fréquence cardiaque
void traiterEchantillon(uint32_t t) {
  static int precedent = 0;
  static uint32_t dernierQRS = 0;
  static uint32_t rrHist[4] = {0};
  static int nRR = 0, iRR = 0;
  static uint32_t ledJusqua = 0;

#if BOUCLE_LOGICIELLE
  int x = dernierDAC * 16;               // 8 bits -> environ 12 bits
#else
  int x = analogRead(PIN_ADC_ECG);
#endif
  char evt = 0;

  // Franchissement montant du seuil, hors période réfractaire (Q13, Q14)
  bool horsRefractaire = (t - dernierQRS) >= refrMs;
  if (horsRefractaire && precedent < seuil && x >= seuil) {
    evt = 'S';
    if (dernierQRS > 0) {
      uint32_t rr = t - dernierQRS;                        // intervalle RR [ms] (Q15)
      rrHist[iRR] = rr; iRR = (iRR + 1) % 4; if (nRR < 4) nRR++;
      uint32_t somme = 0;
      for (int k = 0; k < nRR; k++) somme += rrHist[k];
      float fc = 60000.0f * nRR / somme;                   // FC = 60000 / RR moyen [bpm]
      if (!traces) Serial.printf("# QRS a t = %lu ms, RR = %lu ms, FC = %.1f bpm\n",
                                 (unsigned long)t, (unsigned long)rr, fc);
    }
    dernierQRS = t;
    digitalWrite(PIN_LED_DETECT, HIGH);
    ledJusqua = t + 60;
  }
  precedent = x;
  if (ledJusqua && (int32_t)(t - ledJusqua) >= 0) { digitalWrite(PIN_LED_DETECT, LOW); ledJusqua = 0; }

  // Transmission vers le PC (Q37) : une ligne par échantillon
  if (traces) {
    if (evt) Serial.printf("%lu,%d,%c\n", (unsigned long)t, x, evt);
    else     Serial.printf("%lu,%d,\n", (unsigned long)t, x);
  }
}

void traiterCommande(String ligne) {
  ligne.trim();
  int sp = ligne.indexOf(' ');
  String nom = sp < 0 ? ligne : ligne.substring(0, sp);
  long v = sp < 0 ? -1 : ligne.substring(sp + 1).toInt();
  if (nom == "coeur" && v >= 20 && v <= 200) {
    coeurBpm = v;
    portENTER_CRITICAL(&mux); NTimer = ntimerPour(coeurBpm); portEXIT_CRITICAL(&mux);
    Serial.printf("# OK coeur %ld bpm\n", v);
  } else if (nom == "seuil" && v >= 500 && v <= 4000) {
    seuil = v; Serial.printf("# OK seuil %ld\n", v);
  } else if (nom == "traces" && (v == 0 || v == 1)) {
    traces = v; if (traces) Serial.println("t_ms,adc,evt");
  } else {
    Serial.println("# ERREUR : coeur 20-200, seuil 500-4000, traces 0|1");
  }
}

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  Serial.setTimeout(50);              // lecture des commandes sans bloquer longtemps
  pinMode(PIN_LED_DETECT, OUTPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_ADC_ECG, ADC_11db);   // plage 0 à environ 3,1 V
  dacWrite(PIN_DAC_ECG, LIGNE_BASE);                // premier accès au DAC hors interruption
  NTimer = ntimerPour(coeurBpm);

  timer = timerBegin(1000000);                      // 1 MHz
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);                  // toutes les 100 us

  Serial.printf("\n# Etape 2 : coeur %lu bpm, seuil %d, refractaire %lu ms\n",
                (unsigned long)coeurBpm, seuil, (unsigned long)refrMs);
  if (traces) Serial.println("t_ms,adc,evt");
}

void loop() {
  // Un échantillon par tick de 2 ms donné par le timer
  portENTER_CRITICAL(&mux);
  bool aFaire = acqEnAttente > 0;
  if (aFaire) acqEnAttente--;
  uint32_t t = t_ms;
  portEXIT_CRITICAL(&mux);
  if (aFaire) traiterEchantillon(t);

  if (Serial.available()) traiterCommande(Serial.readStringUntil('\n'));
}
