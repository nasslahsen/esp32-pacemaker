/*
 * Pacemaker connecté sur ESP32 (mode VVI)
 * Systèmes embarqués, UM6SS 2026-2027 : Oumayma Nasslahsen, Frédy-Guélor Mve Oyono
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <esp_task_wdt.h>
#include "page_web.h"
#include "detection.h"

// ---- Affectation des broches ----
#define PIN_DAC_ECG    25
#define PIN_ADC_ECG    34
#define PIN_POT_RYTHME 36
#define PIN_ADC_BATT   39
#define PIN_STIM       23
#define PIN_LED_STIM   19
#define PIN_LED_DETECT 18
#define PIN_LED_ALARME 21

// ---- Forme d'onde ECG du TP2 ----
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
const int QRS_DEBUT   = 92;
const byte LIGNE_BASE = 48;

// ---- Modes NBG ----
enum ModePM    { PM_VVI = 0, PM_VOO = 1, PM_OOO = 2 };
const char *NOM_MODE_PM[] = { "VVI", "VOO", "OOO" };

enum ModeCoeur { C_NORMAL = 0, C_BLOC = 1, C_ASYSTOLIE = 2, C_DEBRANCHE = 3 };
const char *NOM_MODE_COEUR[] = { "normal", "bloc", "asystolie", "debranche" };

// ---- Paramètres réglables ----
struct Parametres {
  uint8_t  modePM;
  uint16_t freqStim;
  uint16_t seuil;
  bool     seuilAuto;
  uint16_t refractaire;
  uint16_t freqMax;
  uint8_t  modeCoeur;
  uint16_t freqCoeur;
  bool     capture;
  bool     potRythme;
  bool     battADC;
  uint16_t battSim_mV;
};
const Parametres PARAM_DEFAUT = { PM_VVI, 60, 2500, true, 250, 120, C_NORMAL, 75, true, false, false, 3900 };
Parametres P = PARAM_DEFAUT;
Preferences nvs;
const uint32_t NVS_VERSION = 4;

// ---- Variables partagées avec l'interruption ----
hw_timer_t *timer = NULL;
portMUX_TYPE timerMux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t tacheAcq = NULL;

volatile uint32_t t_ms = 0;
volatile uint16_t sousTicks = 0;
volatile uint8_t  ticksAcq = 0;
volatile int      NTimer = 23;
volatile int      IndexDelayTimer = 0;
volatile int      ind_sample = 0;
volatile bool     battementJoue = true;
volatile uint32_t nbCycles = 0;
volatile uint8_t  modeCoeurISR = C_NORMAL;
volatile bool     demandeCapture = false;
volatile bool     battementStimule = false;
volatile uint32_t ticksAttente = 0;
const int         NTIMER_QRS = 23;
volatile uint16_t ticksImpulsion = 0;
volatile uint16_t ticksLedStim = 0;
volatile uint32_t acqEnRetard = 0;

// Interruption toutes les 100 us : horloge en ms, DAC de l'ECG, fin d'impulsion, réveil de l'acquisition
void IRAM_ATTR onTimer() {
  BaseType_t reveil = pdFALSE;
  portENTER_CRITICAL_ISR(&timerMux);

  // 10 interruptions = 1 ms
  if (++sousTicks >= 10) { sousTicks = 0; t_ms++; }

  // capture : le DAC repart au QRS pour simuler un ventricule qui répond à l'impulsion
  if (demandeCapture) {
    demandeCapture = false;
    ind_sample = QRS_DEBUT;
    IndexDelayTimer = 0;
    battementJoue = true;
    battementStimule = true;
    ticksAttente = 0;
  }

  // QRS stimulé joué à vitesse fixe ; NTimer règle la fréquence du cœur simulé
  int nEch = battementStimule && NTimer > NTIMER_QRS ? NTIMER_QRS : NTimer;
  if (ticksAttente > 0) {
    ticksAttente--;
  }
  else if (++IndexDelayTimer >= nEch) {
    IndexDelayTimer = 0;
    byte v;
    if (modeCoeurISR == C_DEBRANCHE) v = 0;
    else v = battementJoue ? EcgWaveForm[ind_sample] : LIGNE_BASE;
    dacWrite(PIN_DAC_ECG, v);
    if (++ind_sample >= NECGSamples) {
      ind_sample = 0;
      nbCycles++;
      if (battementStimule) {
        battementStimule = false;
        if (NTimer > NTIMER_QRS) ticksAttente = (uint32_t)(NECGSamples - QRS_DEBUT) * (NTimer - NTIMER_QRS);
        dacWrite(PIN_DAC_ECG, LIGNE_BASE);
      }
      if (modeCoeurISR == C_NORMAL)         battementJoue = true;
      else if (modeCoeurISR == C_BLOC)      battementJoue = (nbCycles % 3) != 0;
      else                                  battementJoue = false;
    }
  }

  if (ticksImpulsion > 0 && --ticksImpulsion == 0) digitalWrite(PIN_STIM, LOW);
  if (ticksLedStim > 0 && --ticksLedStim == 0)     digitalWrite(PIN_LED_STIM, LOW);

  portEXIT_CRITICAL_ISR(&timerMux);

  // toutes les 2 ms (500 Hz) : réveiller la tâche d'acquisition
  if (++ticksAcq >= 20) {
    ticksAcq = 0;
    if (tacheAcq) vTaskNotifyGiveFromISR(tacheAcq, &reveil);
  }
  if (reveil) portYIELD_FROM_ISR();
}

uint32_t maintenant() {
  portENTER_CRITICAL(&timerMux);
  uint32_t t = t_ms;
  portEXIT_CRITICAL(&timerMux);
  return t;
}

// ---- État du stimulateur ----
struct Etat {
  uint32_t dernierEvt;
  uint32_t dernierQRS;
  uint32_t rr;
  float    bpm;
  uint32_t nbDetectes, nbStimules, nbInhibes;
  int      adc;
  char     dernierEvtType;
  uint16_t batt_mV;
  uint8_t  niveauBatt;
  uint32_t anomalies;
};
volatile Etat E = {};
portMUX_TYPE etatMux = portMUX_INITIALIZER_UNLOCKED;

#define ANO_TACHY      (1u << 0)
#define ANO_PAUSE      (1u << 1)
#define ANO_SIGNAL     (1u << 2)
#define ANO_SATURATION (1u << 3)
#define ANO_BATT_ERI   (1u << 4)
#define ANO_BATT_EOL   (1u << 5)
#define ANO_RETARD     (1u << 6)

const int TAILLE_TAMPON = 2048;
struct Echantillon { uint32_t t; uint16_t adc; char evt; };
Echantillon tampon[TAILLE_TAMPON];
volatile uint32_t posEcriture = 0;
uint32_t posSerie = 0;
bool tracesSerie = false;
bool jsonSerie = false;

// ---- Stimulation ----
// Impulsion de 1 ms sur GPIO 23 et LED rouge 40 ms ; la fin est gérée par l'interruption
void delivrerStimulation() {
  portENTER_CRITICAL(&timerMux);
  digitalWrite(PIN_STIM, HIGH);
  digitalWrite(PIN_LED_STIM, HIGH);
  ticksImpulsion = 10;
  ticksLedStim   = 400;
  if (P.capture) demandeCapture = true;
  portEXIT_CRITICAL(&timerMux);
}

// ---- Acquisition, détection et algorithme VVI ----
void tacheAcquisition(void *) {
  esp_task_wdt_add(NULL);
  Detecteur detecteur;
  uint32_t debutPlat = 0, debutSat = 0;
  int minFen = 4095, maxFen = 0; uint32_t debutFen = 0;
  uint32_t rrHist[4] = {0}; int nRR = 0, iRR = 0;
  uint32_t ledDetectJusqua = 0;
  uint32_t dernierT = 0;

  for (;;) {
    // attendre le réveil de l'interruption ; sans réveil, le watchdog n'est pas réarmé
    uint32_t n = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
    if (n == 0) continue;
    if (n > 1) acqEnRetard += n - 1;
    esp_task_wdt_reset();

    uint32_t t = maintenant();
    int x = analogRead(PIN_ADC_ECG);
    char evt = 0;
    uint32_t ano = E.anomalies & (ANO_BATT_ERI | ANO_BATT_EOL);

    uint32_t depuisEvt = t - E.dernierEvt;
    uint32_t intervalleEchap = 60000UL / P.freqStim;

    // au changement de réglage, l'amplitude des battements est apprise de nouveau
    if (detecteur.automatique != P.seuilAuto) { detecteur.automatique = P.seuilAuto; detecteur.recommencer(x); }
    detecteur.seuilFixe = P.seuil;

    if (P.modePM == PM_VVI || P.modePM == PM_OOO) {
      // QRS détecté hors de la période réfractaire (onde T, post-potentiel) : la stimulation est inhibée
      if (detecteur.echantillon(x, depuisEvt, P.refractaire)) {
        evt = 'S';
        portENTER_CRITICAL(&etatMux);
        E.dernierQRS = t;
        E.dernierEvt = t;
        E.dernierEvtType = 'S';
        E.nbDetectes++;
        if (P.modePM == PM_VVI) E.nbInhibes++;
        portEXIT_CRITICAL(&etatMux);
        digitalWrite(PIN_LED_DETECT, HIGH);
        ledDetectJusqua = t + 60;
      }
    } else {
      detecteur.recommencer(x);
    }

    // aucun événement depuis l'intervalle d'échappement : stimuler
    if (evt != 'S' && (P.modePM == PM_VVI || P.modePM == PM_VOO) && depuisEvt >= intervalleEchap) {
      evt = 'P';
      delivrerStimulation();
      portENTER_CRITICAL(&etatMux);
      E.dernierEvt = t;
      E.dernierEvtType = 'P';
      E.nbStimules++;
      portEXIT_CRITICAL(&etatMux);
    }
    if (evt) {
      if (dernierT > 0) {
        uint32_t rr = t - dernierT;
        rrHist[iRR] = rr; iRR = (iRR + 1) % 4; if (nRR < 4) nRR++;
        uint32_t s = 0; for (int k = 0; k < nRR; k++) s += rrHist[k];
        portENTER_CRITICAL(&etatMux);
        E.rr = rr;
        // FC moyennée sur les 4 derniers intervalles RR
        E.bpm = 60000.0f * nRR / s;
        portEXIT_CRITICAL(&etatMux);
      }
      dernierT = t;
    }
    if (ledDetectJusqua && (int32_t)(t - ledDetectJusqua) >= 0) {
      digitalWrite(PIN_LED_DETECT, LOW);
      ledDetectJusqua = 0;
    }

    // ---- Anomalies du signal ----
    if (E.bpm > P.freqMax && t - E.dernierQRS < 3000) ano |= ANO_TACHY;
    // pause : aucun QRS détecté depuis 3 s
    if (P.modePM != PM_VOO && t > 5000 && t - E.dernierQRS > 3000) ano |= ANO_PAUSE;
    if (x < minFen) minFen = x;
    if (x > maxFen) maxFen = x;
    static bool signalPlat = false;
    if (t - debutFen >= 2000) {
      signalPlat = (maxFen - minFen) < 100;
      minFen = 4095; maxFen = 0; debutFen = t;
    }
    if (signalPlat) ano |= ANO_SIGNAL;
    if (x < 50) { if (!debutPlat) debutPlat = t; if (t - debutPlat > 1000) ano |= ANO_SIGNAL; }
    else debutPlat = 0;
    if (x > 4050) { if (!debutSat) debutSat = t; if (t - debutSat > 500) ano |= ANO_SATURATION; }
    else debutSat = 0;
    if (acqEnRetard > 0) ano |= ANO_RETARD;

    portENTER_CRITICAL(&etatMux);
    E.adc = x;
    E.anomalies = ano;
    portEXIT_CRITICAL(&etatMux);

    uint32_t p = posEcriture;
    // tampon circulaire lu par la liaison série et le serveur web
    tampon[p % TAILLE_TAMPON] = { t, (uint16_t)x, evt };
    posEcriture = p + 1;
  }
}

// ---- Cœur simulé ----
void appliquerRythmeCoeur() {
  float ts = 60.0f / (NECGSamples * (float)P.freqCoeur);
  int n = (int)(ts / 100e-6f + 0.5f);
  if (n < 1) n = 1;
  portENTER_CRITICAL(&timerMux);
  NTimer = n;
  modeCoeurISR = P.modeCoeur;
  portEXIT_CRITICAL(&timerMux);
}

// ---- Batterie ----
const uint16_t BATT_ERI_mV = 3500, BATT_EOL_mV = 3300, BATT_HYST_mV = 50;

void surveillerBatterie() {
  uint16_t v;
  if (P.battADC) {
    uint32_t s = 0;
    for (int k = 0; k < 16; k++) s += analogReadMilliVolts(PIN_ADC_BATT);
    v = (s / 16) * 2;
  } else {
    v = P.battSim_mV;
  }
  uint8_t niv = E.niveauBatt;
  if (v < BATT_EOL_mV) niv = 2;
  else if (v < BATT_ERI_mV) niv = (niv == 2 && v < BATT_EOL_mV + BATT_HYST_mV) ? 2 : 1;
  else if (v >= BATT_ERI_mV + BATT_HYST_mV) niv = 0;

  if (niv == 2 && E.niveauBatt != 2) {
    P.modePM = PM_VVI; P.freqStim = 60; P.refractaire = 250;
    Serial.println(F("# ALERTE batterie fin de vie : mode securite VVI 60 bpm"));
  }
  portENTER_CRITICAL(&etatMux);
  E.batt_mV = v;
  E.niveauBatt = niv;
  uint32_t a = E.anomalies & ~(ANO_BATT_ERI | ANO_BATT_EOL);
  if (niv == 1) a |= ANO_BATT_ERI;
  if (niv == 2) a |= ANO_BATT_EOL;
  E.anomalies = a;
  portEXIT_CRITICAL(&etatMux);
}

// ---- Validation et sauvegarde des paramètres ----
// Même contrôle pour la série, le web et MQTT : renvoie NULL si accepté, sinon le message d'erreur
const char *reglerParametre(const String &nom, const String &val) {
  long v = val.toInt();
  bool verrou = (E.niveauBatt == 2);
  if (verrou && nom != "batterie" && nom != "batt_adc" && nom != "coeur" && nom != "mode_coeur" && nom != "pot")
    return "battery at end of life: settings locked";

  // Valeur numérique : chiffres seulement (toInt() lirait "30x" comme 30)
  if (nom != "mode" && nom != "mode_coeur") {
    bool entier = val.length() > 0 && val != "-";
    for (unsigned i = 0; i < val.length(); i++)
      if (!isDigit(val[i]) && !(i == 0 && val[i] == '-')) entier = false;
    if (!entier) return "whole number expected";
  }

  if (nom == "mode") {
    String m = val; m.toUpperCase();
    if (m == "VVI") P.modePM = PM_VVI; else if (m == "VOO") P.modePM = PM_VOO;
    else if (m == "OOO") P.modePM = PM_OOO; else return "mode: VVI, VOO or OOO";
  } else if (nom == "freq") {
    if (v < 30 || v > 120) return "pacing rate must be 30 to 120 bpm";
    if (60000L / v <= P.refractaire) return "pacing rate too high for the refractory period";
    P.freqStim = v;
  } else if (nom == "seuil") {
    if (v < 1500 || v > 4000) return "sensing threshold must be 1500 to 4000";
    P.seuil = v;
  } else if (nom == "seuil_auto") {
    if (v != 0 && v != 1) return "adaptive threshold must be 0 or 1";
    P.seuilAuto = v;
  } else if (nom == "refr") {
    if (v < 250 || v > 500) return "refractory period must be 250 to 500 ms";
    if (v >= 60000L / P.freqStim) return "refractory period must be shorter than the escape interval";
    if (v >= 60000L / P.freqMax) return "refractory period must be shorter than the RR of the tachycardia alarm";
    P.refractaire = v;
  } else if (nom == "fmax") {
    if (v < 100 || v > 200) return "tachycardia alarm must be 100 to 200 bpm";
    if (P.refractaire >= 60000L / v) return "tachycardia alarm too high for the refractory period";
    P.freqMax = v;
  } else if (nom == "coeur") {
    if (v < 20 || v > 200) return "heart rate must be 20 to 200 bpm";
    P.freqCoeur = v; P.potRythme = false;
  } else if (nom == "mode_coeur") {
    int m = -1;
    for (int k = 0; k < 4; k++) if (val == NOM_MODE_COEUR[k]) m = k;
    if (m < 0) return "unknown heart: use normal, bloc, asystolie or debranche";
    P.modeCoeur = m;
  } else if (nom == "capture") {
    P.capture = (v != 0);
  } else if (nom == "pot") {
    P.potRythme = (v != 0);
  } else if (nom == "batt_adc") {
    P.battADC = (v != 0);
  } else if (nom == "batterie") {
    if (v < 2500 || v > 4500) return "battery must be 2500 to 4500 mV";
    P.battSim_mV = v; P.battADC = false;
  } else {
    return "unknown setting";
  }
  appliquerRythmeCoeur();
  return NULL;
}

void sauverParametres() {
  nvs.putUInt("version", NVS_VERSION);
  nvs.putBytes("param", &P, sizeof(P));
}

void chargerParametres() {
  if (nvs.getUInt("version", 0) == NVS_VERSION && nvs.getBytesLength("param") == sizeof(P)) {
    nvs.getBytes("param", &P, sizeof(P));
  } else {
    P = PARAM_DEFAUT;
  }
}

// ---- Interface série ----
bool commandeReseau(const String &nom, const String &val);
String jsonReseau();

void afficherEtat() {
  Serial.printf("# mode=%s freq=%u bpm seuil=%u auto=%d refr=%u ms fmax=%u | coeur=%s %u bpm capture=%d\n",
    NOM_MODE_PM[P.modePM], P.freqStim, P.seuil, P.seuilAuto, P.refractaire, P.freqMax,
    NOM_MODE_COEUR[P.modeCoeur], P.freqCoeur, P.capture);
  Serial.printf("# FC=%.1f bpm RR=%lu ms detectes=%lu stimules=%lu batterie=%u mV anomalies=0x%02lX\n",
    E.bpm, (unsigned long)E.rr, (unsigned long)E.nbDetectes, (unsigned long)E.nbStimules,
    E.batt_mV, (unsigned long)E.anomalies);
}

void aide() {
  Serial.println(F("# Commandes : mode VVI|VOO|OOO, freq <bpm>, seuil <1500-4000>, seuil_auto 0|1, refr <ms>, fmax <bpm>"));
  Serial.println(F("#   coeur <bpm>, mode_coeur normal|bloc|asystolie|debranche, capture 0|1, pot 0|1"));
  Serial.println(F("#   batterie <mV>, batt_adc 0|1, traces 0|1, json 0|1, etat, sauver, defaut, bloquer, aide"));
  Serial.println(F("#   reseau : wifi_nom <reseau>, wifi_mdp <mot de passe>, ts_cle <cle ThingSpeak>, id <nom>, lat <deg>, lon <deg>, reseau"));
}

void traiterCommande(String ligne) {
  ligne.trim();
  if (ligne.length() == 0) return;
  int sp = ligne.indexOf(' ');
  String nom = (sp < 0) ? ligne : ligne.substring(0, sp);
  String val = (sp < 0) ? "" : ligne.substring(sp + 1);
  nom.toLowerCase(); val.trim();

  if (nom == "etat")        afficherEtat();
  else if (nom == "aide")   aide();
  else if (nom == "traces") { tracesSerie = (val.toInt() != 0); posSerie = posEcriture;
                              if (tracesSerie) Serial.println(F("t_ms,adc,evt")); }
  else if (nom == "json")   jsonSerie = (val.toInt() != 0);
  else if (commandeReseau(nom, val)) {}
  else if (nom == "sauver") { sauverParametres(); Serial.println(F("# parametres sauvegardes")); }
  else if (nom == "defaut") { P = PARAM_DEFAUT; appliquerRythmeCoeur(); Serial.println(F("# parametres par defaut")); }
  else if (nom == "bloquer") {
    Serial.println(F("# blocage simule : le watchdog doit redemarrer la carte dans 1 s"));
    vTaskSuspend(tacheAcq);
    while (true) { delay(100); }
  } else {
    const char *err = reglerParametre(nom, val);
    if (err) { Serial.print(F("# ERREUR ")); Serial.println(err); }
    else     { Serial.print(F("# OK ")); Serial.print(nom); Serial.print(' '); Serial.println(val); }
  }
}

// ---- Serveur web embarqué ----
WebServer serveur(80);
const char *SSID_AP = "Pacemaker-ESP32";
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef MDP_POINT_ACCES
#define MDP_POINT_ACCES "a-changer-avant-usage"
#endif
const char *MDP_AP  = MDP_POINT_ACCES;
const char *raisonDemarrage = "";

String jsonEtat() {
  char b[700];
  uint32_t t = maintenant();
  uint32_t total = E.nbDetectes + E.nbStimules;
  snprintf(b, sizeof(b),
    "{\"t_ms\":%lu,\"mode\":\"%s\",\"freq\":%u,\"seuil\":%u,\"seuil_auto\":%d,\"refr\":%u,\"fmax\":%u,"
    "\"coeur\":%u,\"mode_coeur\":\"%s\",\"capture\":%d,\"bpm\":%.1f,\"rr\":%lu,"
    "\"detectes\":%lu,\"stimules\":%lu,\"pct_stim\":%.1f,\"dernier\":\"%c\",\"depuis_evt\":%lu,"
    "\"batt_mV\":%u,\"niveau_batt\":%u,\"anomalies\":%lu,\"retards\":%lu,\"demarrage\":\"%s\"",
    (unsigned long)t, NOM_MODE_PM[P.modePM], P.freqStim, P.seuil, P.seuilAuto, P.refractaire, P.freqMax,
    P.freqCoeur, NOM_MODE_COEUR[P.modeCoeur], P.capture, E.bpm, (unsigned long)E.rr,
    (unsigned long)E.nbDetectes, (unsigned long)E.nbStimules,
    total ? 100.0f * E.nbStimules / total : 0.0f,
    E.dernierEvtType ? E.dernierEvtType : '-', (unsigned long)(t - E.dernierEvt),
    E.batt_mV, E.niveauBatt, (unsigned long)E.anomalies, (unsigned long)acqEnRetard, raisonDemarrage);
  return String(b) + jsonReseau() + "}";
}

String jsonEcg() {
  String s; s.reserve(8000);
  s = "{\"t\":[";
  uint32_t fin = posEcriture;
  uint32_t debut = fin > 1500 ? fin - 1500 : 0;
  String adc = "],\"adc\":[", evt = "],\"evt\":[";
  bool premier = true;
  for (uint32_t i = debut; i < fin; i++) {
    const Echantillon &e = tampon[i % TAILLE_TAMPON];
    bool garder = ((i % 4) == 0) || e.evt;
    if (!garder) continue;
    if (!premier) { s += ','; adc += ','; }
    s += e.t; adc += e.adc;
    if (e.evt) { if (evt.length() > 9) evt += ','; evt += '['; evt += e.t; evt += ",\""; evt += e.evt; evt += "\"]"; }
    premier = false;
  }
  return s + adc + evt + "]}";
}

void routesWeb() {
  serveur.on("/", HTTP_GET, []() { serveur.send_P(200, "text/html", PAGE_WEB); });
  serveur.on("/api/etat", HTTP_GET, []() { serveur.send(200, "application/json", jsonEtat()); });
  serveur.on("/api/ecg", HTTP_GET, []() { serveur.send(200, "application/json", jsonEcg()); });
  serveur.on("/api/config", HTTP_POST, []() {
    String erreurs;
    for (int i = 0; i < serveur.args(); i++) {
      const char *err = reglerParametre(serveur.argName(i), serveur.arg(i));
      if (err) { erreurs += err; erreurs += ". "; }
    }
    if (erreurs.length()) serveur.send(400, "application/json", "{\"ok\":false,\"erreur\":\"" + erreurs + "\"}");
    else { sauverParametres(); serveur.send(200, "application/json", "{\"ok\":true}"); }
  });
  serveur.onNotFound([]() { serveur.send(404, "text/plain", "introuvable"); });
}

#include "connexion.h"

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_STIM, OUTPUT);       digitalWrite(PIN_STIM, LOW);
  pinMode(PIN_LED_STIM, OUTPUT);   digitalWrite(PIN_LED_STIM, LOW);
  pinMode(PIN_LED_DETECT, OUTPUT); digitalWrite(PIN_LED_DETECT, LOW);
  pinMode(PIN_LED_ALARME, OUTPUT); digitalWrite(PIN_LED_ALARME, LOW);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_ADC_ECG, ADC_11db);
  analogSetPinAttenuation(PIN_ADC_BATT, ADC_11db);

  switch (esp_reset_reason()) {
    case ESP_RST_TASK_WDT: case ESP_RST_INT_WDT: case ESP_RST_WDT: raisonDemarrage = "watchdog"; break;
    case ESP_RST_POWERON: raisonDemarrage = "power on"; break;
    case ESP_RST_SW:      raisonDemarrage = "software"; break;
    case ESP_RST_PANIC:   raisonDemarrage = "watchdog or error (panic)"; break;
    case ESP_RST_BROWNOUT: raisonDemarrage = "brownout"; break;
    default:              raisonDemarrage = "other"; break;
  }
  nvs.begin("pacemaker", false);
  uint32_t nbDemarrages = nvs.getUInt("demarrages", 0) + 1;
  nvs.putUInt("demarrages", nbDemarrages);
  chargerParametres();
  Serial.printf("\n# Pacemaker ESP32 : demarrage n.%lu, cause : %s\n", (unsigned long)nbDemarrages, raisonDemarrage);
  // après un redémarrage anormal, repartir en mode de sécurité
  esp_reset_reason_t r = esp_reset_reason();
  if (r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT || r == ESP_RST_PANIC || r == ESP_RST_BROWNOUT) {
    P.modePM = PM_VVI; P.freqStim = 60;
    Serial.println(F("# redemarrage anormal : mode securite VVI 60 bpm"));
  }

  // watchdog de 1 s : un blocage est vu en 1 s au plus
  esp_task_wdt_config_t cfg = { .timeout_ms = 1000, .idle_core_mask = 0, .trigger_panic = true };
  esp_task_wdt_reconfigure(&cfg);
  esp_task_wdt_add(NULL);

  appliquerRythmeCoeur();
  dacWrite(PIN_DAC_ECG, LIGNE_BASE);
  E.dernierEvt = 0;

  xTaskCreatePinnedToCore(tacheAcquisition, "acq", 4096, NULL, 5, &tacheAcq, 1);

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTimer);
  timerAlarm(timer, 100, true, 0);

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(SSID_AP, MDP_AP);
  routesWeb();
  serveur.begin();
  demarrerReseau();
  Serial.printf("# WiFi \"%s\", tableau de bord : http://%s/\n", SSID_AP, WiFi.softAPIP().toString().c_str());
  aide();
  afficherEtat();
}

void loop() {
  esp_task_wdt_reset();
  serveur.handleClient();
  appliquerCommandesMqtt();

  static String ligne;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') { traiterCommande(ligne); ligne = ""; }
    else if (ligne.length() < 120) ligne += c;
  }

  if (tracesSerie) {
    uint32_t fin = posEcriture;
    if (fin - posSerie > TAILLE_TAMPON) posSerie = fin - TAILLE_TAMPON;
    int n = 0;
    while (posSerie < fin && n < 64 && Serial.availableForWrite() > 24) {
      const Echantillon &e = tampon[posSerie % TAILLE_TAMPON];
      Serial.printf("%lu,%u,%c\n", (unsigned long)e.t, e.adc, e.evt ? e.evt : '0');
      posSerie++; n++;
    }
  }

  static uint32_t tLent = 0, tBatt = 0, tEtat = 0, tJson = 0;
  uint32_t t = maintenant();
  if (jsonSerie && t - tJson >= 500 && Serial.availableForWrite() > 1000) {
    tJson = t; Serial.print('J'); Serial.println(jsonEtat());
  }
  if (t - tLent >= 200) {
    tLent = t;
    if (P.potRythme) {
      uint16_t f = 40 + analogRead(PIN_POT_RYTHME) / 40;
      if (abs((int)f - (int)P.freqCoeur) > 1) { P.freqCoeur = f; appliquerRythmeCoeur(); }
    }
    uint32_t a = E.anomalies;
    bool clign = (t / 400) % 2;
    bool led = (a & (ANO_TACHY | ANO_PAUSE | ANO_SIGNAL | ANO_SATURATION)) ||
               ((a & (ANO_BATT_ERI | ANO_BATT_EOL)) && clign);
    digitalWrite(PIN_LED_ALARME, led);
  }
  if (t - tBatt >= 1000) { tBatt = t; surveillerBatterie(); }
  if (!tracesSerie && t - tEtat >= 2000) {
    tEtat = t;
    Serial.printf("# FC=%.0f bpm RR=%lu ms | detectes=%lu stimules=%lu | dernier=%c | batt=%u mV | ano=0x%02lX\n",
      E.bpm, (unsigned long)E.rr, (unsigned long)E.nbDetectes, (unsigned long)E.nbStimules,
      E.dernierEvtType ? E.dernierEvtType : '-', E.batt_mV, (unsigned long)E.anomalies);
  }
  delay(2);
}
