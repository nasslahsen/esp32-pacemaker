/*
 * Étape 3 (Q17 à Q22) : stimulation à la demande (mode VVI)
 * Projet pacemaker connecté, module Systèmes embarqués (Atman Jbari), UM6SS 2026-2027
 * Auteurs : Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 *
 * Règle imposée par l'énoncé (partie 2.3) :
 * - une impulsion est déclenchée si aucun battement n'est détecté pendant une durée
 *   prédéfinie (intervalle d'échappement T_ech = 60000 / freq) ;
 * - si un battement est détecté avant, la stimulation est inhibée ;
 * - le délai est réglable (paramètre freq, Q20), par la liaison série (Q21).
 * Le temps écoulé depuis le dernier événement (Q18) est depuisEvt = t - dernierEvt.
 * Anomalies signalées (Q22) : pause, signal plat, tachycardie -> LED jaune.
 *
 * Câblage : GPIO 25 -> GPIO 34 (fil) ; GPIO 23 -> oscilloscope ;
 *           LED + 220 ohms -> GND : rouge GPIO 19, verte GPIO 18, jaune GPIO 21.
 * Commandes : freq <bpm>, seuil <n>, refr <ms>, coeur <bpm>,
 *             mode_coeur normal|bloc|asystolie, traces 0|1, etat.
 * Carte : ESP32 Dev Module, core Arduino ESP32 3.x. Moniteur série à 115200 bauds.
 */
#include "ecg_tp2.h"

// 0 : carte réelle, l'ADC lit le DAC par le fil GPIO 25 -> 34.
// 1 : simulateur Wokwi (DAC non simulé) : on lit directement l'échantillon joué.
#define BOUCLE_LOGICIELLE 0
volatile byte dernierDAC = LIGNE_BASE;   // dernier échantillon envoyé au DAC

#define PIN_DAC_ECG    25
#define PIN_ADC_ECG    34
#define PIN_STIM       23
#define PIN_LED_STIM   19
#define PIN_LED_DETECT 18
#define PIN_LED_ALARME 21

enum ModeCoeur { C_NORMAL, C_BLOC, C_ASYSTOLIE };
const char *NOM_COEUR[] = { "normal", "bloc", "asystolie" };

// Paramètres réglables
uint32_t freqStim = 60;     // fréquence de stimulation [bpm] -> T_ech = 60000 / freqStim
int      seuil    = 2500;   // seuil de détection
uint32_t refrMs   = 250;    // période réfractaire [ms]
uint32_t freqMax     = 120;    // au-dessus : alarme de tachycardie [bpm]
uint32_t coeurBpm = 75;     // rythme du cœur simulé
bool     traces   = false;  // CSV vers le PC

// Partagé avec l'interruption
hw_timer_t *timer = NULL;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t t_ms = 0;
volatile uint8_t  sousTicks = 0, ticksAcq = 0;
volatile uint32_t acqEnAttente = 0;
volatile int      NTimer = 23, indexDelai = 0, indSample = 0;
volatile bool     battementJoue = true;    // le cycle en cours contient un battement
volatile uint32_t nbCycles = 0;
volatile uint8_t  modeCoeur = C_NORMAL;
volatile bool     demandeCapture = false;  // le cœur simulé répond à la stimulation
volatile uint16_t ticksImpulsion = 0, ticksLed = 0;

// État (loop)
uint32_t dernierEvt = 0, dernierQRS = 0, nbDetectes = 0, nbStimules = 0;
uint32_t rr = 0; float fc = 0;

int ntimerPour(uint32_t bpm) {
  int n = (int)((600000UL + bpm * NECGSamples / 2) / (bpm * NECGSamples));   // arrondi
  return n < 1 ? 1 : n;
}

void IRAM_ATTR onTimer() {
  portENTER_CRITICAL_ISR(&mux);
  if (++sousTicks >= 10) { sousTicks = 0; t_ms++; }
  // Capture : après une impulsion, le cœur simulé repart du début du QRS
  if (demandeCapture) {
    demandeCapture = false;
    indSample = QRS_DEBUT; indexDelai = 0; battementJoue = true;
  }
  if (++indexDelai >= NTimer) {
    indexDelai = 0;
    dernierDAC = battementJoue ? EcgWaveForm[indSample] : LIGNE_BASE;
    dacWrite(PIN_DAC_ECG, dernierDAC);
    if (++indSample >= NECGSamples) {
      indSample = 0;
      nbCycles++;
      if (modeCoeur == C_NORMAL)    battementJoue = true;
      else if (modeCoeur == C_BLOC) battementJoue = (nbCycles % 3) != 0;  // 1 battement sur 3 manque
      else                          battementJoue = false;                // asystolie
    }
  }
  if (ticksImpulsion > 0 && --ticksImpulsion == 0) digitalWrite(PIN_STIM, LOW);
  if (ticksLed > 0 && --ticksLed == 0)             digitalWrite(PIN_LED_STIM, LOW);
  if (++ticksAcq >= 20) { ticksAcq = 0; acqEnAttente++; }
  portEXIT_CRITICAL_ISR(&mux);
}

void delivrerStimulation() {
  portENTER_CRITICAL(&mux);
  digitalWrite(PIN_STIM, HIGH);
  digitalWrite(PIN_LED_STIM, HIGH);
  ticksImpulsion = 10;     // 1 ms
  ticksLed = 400;          // 40 ms
  demandeCapture = true;
  portEXIT_CRITICAL(&mux);
}

void noterEvenement(uint32_t t) {
  // RR entre deux événements ventriculaires (détectés ou stimulés), FC sur 4 RR
  static uint32_t precedentEvt = 0, hist[4] = {0};
  static int n = 0, i = 0;
  if (precedentEvt > 0) {
    rr = t - precedentEvt;
    hist[i] = rr; i = (i + 1) % 4; if (n < 4) n++;
    uint32_t s = 0; for (int k = 0; k < n; k++) s += hist[k];
    fc = 60000.0f * n / s;
  }
  precedentEvt = t;
}

void traiterEchantillon(uint32_t t) {
  static int precedent = 0;
  static uint32_t ledVerteJusqua = 0, debutPlat = 0;
#if BOUCLE_LOGICIELLE
  int x = dernierDAC * 16;               // 8 bits -> environ 12 bits
#else
  int x = analogRead(PIN_ADC_ECG);
#endif
  char evt = 0;

  uint32_t depuisEvt = t - dernierEvt;            // temps écoulé depuis le dernier événement (Q18)
  uint32_t intervalleEchap = 60000UL / freqStim;  // intervalle d'échappement [ms]

  // 1. Détection : franchissement montant du seuil hors période réfractaire
  if (depuisEvt >= refrMs && precedent < seuil && x >= seuil) {
    evt = 'S';                                    // battement spontané : stimulation inhibée
    dernierEvt = t; dernierQRS = t; nbDetectes++;
    digitalWrite(PIN_LED_DETECT, HIGH); ledVerteJusqua = t + 60;
  }
  // 2. Stimulation : rien détecté pendant l'intervalle d'échappement
  else if (depuisEvt >= intervalleEchap) {
    evt = 'P';
    delivrerStimulation();
    dernierEvt = t; nbStimules++;
  }
  if (evt) noterEvenement(t);
  precedent = x;
  if (ledVerteJusqua && (int32_t)(t - ledVerteJusqua) >= 0) { digitalWrite(PIN_LED_DETECT, LOW); ledVerteJusqua = 0; }

  // 3. Anomalies du signal (Q22)
  bool pause = t > 5000 && (t - dernierQRS) > 3000;            // aucun battement spontané depuis 3 s
  if (x < 50) { if (!debutPlat) debutPlat = t; } else debutPlat = 0;
  bool plat = debutPlat && (t - debutPlat) > 1000;            // signal nul depuis 1 s
  bool tachy = fc > freqMax && (t - dernierQRS) < 3000;          // rythme spontané trop rapide
  digitalWrite(PIN_LED_ALARME, (pause || plat || tachy) ? HIGH : LOW);

  if (traces) {
    if (evt) Serial.printf("%lu,%d,%c\n", (unsigned long)t, x, evt);
    else     Serial.printf("%lu,%d,\n", (unsigned long)t, x);
  } else if (evt) {
    Serial.printf("# %s a t = %lu ms, RR = %lu ms, FC = %.1f bpm%s%s%s\n",
                  evt == 'S' ? "QRS detecte" : "STIMULATION", (unsigned long)t,
                  (unsigned long)rr, fc, pause ? " [pause]" : "", plat ? " [signal plat]" : "",
                  tachy ? " [tachycardie]" : "");
  }
}

void afficherEtat() {
  Serial.printf("# freq=%lu bpm (T_ech=%lu ms) seuil=%d refr=%lu ms | coeur=%s %lu bpm\n",
                (unsigned long)freqStim, (unsigned long)(60000UL / freqStim), seuil,
                (unsigned long)refrMs, NOM_COEUR[modeCoeur], (unsigned long)coeurBpm);
  Serial.printf("# FC=%.1f bpm RR=%lu ms detectes=%lu stimules=%lu\n",
                fc, (unsigned long)rr, (unsigned long)nbDetectes, (unsigned long)nbStimules);
}

// Interface série (Q21) : "nom valeur", valeurs contrôlées avant d'être appliquées
void traiterCommande(String ligne) {
  ligne.trim();
  if (!ligne.length()) return;
  int sp = ligne.indexOf(' ');
  String nom = sp < 0 ? ligne : ligne.substring(0, sp);
  String val = sp < 0 ? "" : ligne.substring(sp + 1);
  long v = val.toInt();
  const char *err = NULL;
  // Valeur numerique : chiffres seulement (toInt() lirait "30x" comme 30)
  bool entier = val.length() > 0;
  for (unsigned i = 0; i < val.length(); i++) if (!isDigit(val[i])) entier = false;
  if ((nom == "freq" || nom == "seuil" || nom == "refr" || nom == "coeur") && !entier) {
    Serial.println("# ERREUR valeur entiere attendue");
    return;
  }

  if (nom == "etat") { afficherEtat(); return; }
  else if (nom == "freq") {
    if (v < 30 || v > 120) err = "freq : 30 a 120 bpm";
    else if (60000L / v <= (long)refrMs) err = "freq trop haute pour la periode refractaire";
    else freqStim = v;
  } else if (nom == "seuil") {
    if (v < 1500 || v > 4000) err = "seuil : 1500 a 4000"; else seuil = v;
  } else if (nom == "refr") {
    if (v < 250 || v > 500) err = "refr : 250 a 500 ms";
    else if (v >= (long)(60000UL / freqStim)) err = "refr doit rester plus courte que T_ech";
    else refrMs = v;
  } else if (nom == "coeur") {
    if (v < 20 || v > 200) err = "coeur : 20 a 200 bpm";
    else { coeurBpm = v; portENTER_CRITICAL(&mux); NTimer = ntimerPour(v); portEXIT_CRITICAL(&mux); }
  } else if (nom == "mode_coeur") {
    int m = -1;
    for (int k = 0; k < 3; k++) if (val == NOM_COEUR[k]) m = k;
    if (m < 0) err = "mode_coeur : normal, bloc, asystolie"; else modeCoeur = m;
  } else if (nom == "traces") {
    traces = (v != 0); if (traces) Serial.println("t_ms,adc,evt");
    return;
  } else err = "commandes : freq, seuil, refr, coeur, mode_coeur, traces, etat";

  if (err) Serial.printf("# ERREUR %s\n", err);
  else     Serial.printf("# OK %s %s\n", nom.c_str(), val.c_str());
}

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  Serial.setTimeout(50);
  pinMode(PIN_STIM, OUTPUT);       digitalWrite(PIN_STIM, LOW);
  pinMode(PIN_LED_STIM, OUTPUT);   digitalWrite(PIN_LED_STIM, LOW);
  pinMode(PIN_LED_DETECT, OUTPUT); digitalWrite(PIN_LED_DETECT, LOW);
  pinMode(PIN_LED_ALARME, OUTPUT); digitalWrite(PIN_LED_ALARME, LOW);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_ADC_ECG, ADC_11db);
  dacWrite(PIN_DAC_ECG, LIGNE_BASE);
  NTimer = ntimerPour(coeurBpm);

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);

  Serial.println("\n# Etape 3 : stimulation a la demande (VVI)");
  afficherEtat();
}

void loop() {
  portENTER_CRITICAL(&mux);
  bool aFaire = acqEnAttente > 0;
  if (aFaire) acqEnAttente--;
  uint32_t t = t_ms;
  portEXIT_CRITICAL(&mux);
  if (aFaire) traiterEchantillon(t);

  if (Serial.available()) traiterCommande(Serial.readStringUntil('\n'));
}
