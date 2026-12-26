// Pacemaker ESP32 : modes AAI, VVI et DDD (simulation Wokwi)
// https://wokwi.com/projects/483018657131666433

#include <WiFi.h>
#include <HTTPClient.h>
#include <PubSubClient.h>

// ---- Réglages réseau ----
#define WIFI_NOM        "Wokwi-GUEST"
#define ID_CARTE        "pm-um6ss"
#define TS_CLE_ECRITURE ""
const float LATITUDE = 33.9802, LONGITUDE = -6.8571;

// ---- Broches ----
#define PIN_EAM      34
#define PIN_EVM      35
#define PIN_EAS      21
#define PIN_EVS      19
#define PIN_LED_NAT  18
#define PIN_BOUTON    4

enum Mode { AAI, VVI, DDD };
const char *NOM_MODE[] = { "AAI", "VVI", "DDD" };
const int CODE_TS[] = { 3, 0, 4 };

Mode mode    = VVI;
int  seuil   = 2000;
int  freq    = 60;
int  delaiAV = 150;
const int LARGEUR_MS = 50;

int phase;
unsigned long debutPhase;
int maxEAM = 0, maxEVM = 0;
unsigned long finEAS = 0, finEVS = 0, finLedN = 0;
unsigned long nbStimA = 0, nbStimV = 0, nbNatA = 0, nbNatV = 0;

unsigned long dernierBat = 0, rr = 0;
char dernierType = '-';

// ---- ECG reconstruit ----
const unsigned long RETARD_ECG = 300;
struct Onde { unsigned long t; char type; };
Onde ondes[16]; int nOndes = 0;
const int NECG = 200;
unsigned long ecgT[NECG]; int ecgV[NECG]; int nEcg = 0;
char evtType[8]; unsigned long evtT[8]; int nEvt = 0;
unsigned long tEchant = 0;

void ajouterOnde(unsigned long t, char type) {
  if (nOndes == 16) { memmove(ondes, ondes + 1, sizeof(Onde) * 15); nOndes = 15; }
  ondes[nOndes++] = { t, type };
}
void ajouterEvt(unsigned long t, char type) {
  if (nEvt < 8) { evtT[nEvt] = t; evtType[nEvt] = type; nEvt++; }
}
const uint8_t TP2[350] = {
  48,48,48,48,48,48,48,48,48,48,50,50,50,50,50,50,51,51,51,51,51,53,53,53,55,55,55,55,57,57,
  59,61,61,61,63,63,65,65,65,67,67,67,69,69,69,69,69,69,67,67,67,65,65,65,63,61,61,61,59,57,
  55,55,55,55,53,53,53,53,53,53,53,53,53,53,53,53,51,51,51,51,51,51,51,51,51,51,51,48,48,48,
  48,44,44,42,42,40,38,36,34,30,28,26,24,22,22,22,24,26,30,36,42,51,61,71,83,99,114,130,148,
  165,185,201,216,230,240,248,250,255,252,246,238,226,210,195,177,157,138,120,102,85,69,53,40,
  30,20,14,8,4,2,2,2,4,6,10,12,14,18,22,24,28,32,34,38,40,42,42,44,44,44,46,46,46,48,48,48,48,
  48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,50,50,50,50,50,50,51,51,51,
  51,52,52,54,54,55,56,57,58,59,61,63,63,64,66,66,68,69,69,71,71,73,73,75,75,77,77,78,78,79,
  79,80,80,80,80,80,80,79,79,78,78,77,76,75,75,74,73,72,71,70,67,67,66,65,63,62,60,59,57,56,
  55,54,52,52,52,51,51,51,50,50,50,49,49,49,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,
  48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,
  48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48,48
};
float tp2(float i) {
  if (i < 0 || i >= 349) return 48;
  int k = (int)i; float f = i - k;
  return TP2[k] * (1 - f) + TP2[k + 1] * f;
}
float idxQRS(float x, float msQ) { float fin = 88 * msQ; return x < fin ? 92 + x / msQ : 180 + (x - fin) / 2; }
int valeurEcg(unsigned long t) {
  float v = 1800 + 25 * sinf(6.2832f * t / 4000.0f) + random(-6, 7);
  for (int i = 0; i < nOndes; i++) {
    float x = (float)t - (float)ondes[i].t;
    if (x < -100 || x > 600) continue;
    switch (ondes[i].type) {
      case 'p': { float k = (x + 90) / 2; if (k >= 0 && k < 92) v += (tp2(k) - 48) * 8; } break;
      case 'q': if (x >= 0) v += (tp2(idxQRS(x, 1.3f)) - 48) * 8; break;
      case 'l': if (x >= 0) { float k = idxQRS(x, 2.2f); v += (k < 180 ? 1 : -1.1f) * (tp2(k) - 48) * 8; } break;
      case 'k': if (x >= 0 && x < 6) v += 900; else if (x >= 6 && x < 12) v -= 120; break;
    }
  }
  return constrain((int)v, 0, 4095);
}

// ---- Logique du stimulateur ----
unsigned long dureePhase() {
  unsigned long T = 60000UL / freq;
  if (mode == DDD) return phase == 0 ? T - delaiAV : delaiAV;
  return T;
}

void debutCycle() {
  phase = (mode == VVI) ? 1 : 0;
  maxEAM = maxEVM = 0;
  debutPhase = millis();
}

void impulsion(int pin, unsigned long &fin) {
  digitalWrite(pin, HIGH);
  fin = millis() + LARGEUR_MS;
}

void naturel() {
  digitalWrite(PIN_LED_NAT, HIGH);
  finLedN = millis() + LARGEUR_MS;
}

void battement(unsigned long t, char type) {
  if (dernierBat) rr = t - dernierBat;
  dernierBat = t; dernierType = type;
  ajouterEvt(t, type);
}

void finPhase() {
  unsigned long t = millis();
  if (phase == 0) {
    if (maxEAM > seuil) {
      nbNatA++; naturel(); ajouterOnde(t, 'p');
      if (mode == AAI) battement(t, 'S');
      Serial.printf("[%s] Oreillette : battement naturel (EAM = %d > seuil %d)\n", NOM_MODE[mode], maxEAM, seuil);
    } else {
      nbStimA++; impulsion(PIN_EAS, finEAS); ajouterOnde(t, 'k'); ajouterOnde(t + 5, 'p');
      if (mode == AAI) battement(t, 'P');
      Serial.printf("[%s] Oreillette : STIMULEE (EAM = %d < seuil %d)\n", NOM_MODE[mode], maxEAM, seuil);
    }
    if (mode == AAI) ajouterOnde(t + 160, 'q');
  } else {
    if (mode == VVI && analogRead(PIN_EAM) > seuil) ajouterOnde(t - 160, 'p');
    if (maxEVM > seuil) {
      nbNatV++; naturel(); ajouterOnde(t, 'q'); battement(t, 'S');
      Serial.printf("[%s] Ventricule : battement naturel (EVM = %d > seuil %d)\n", NOM_MODE[mode], maxEVM, seuil);
    } else {
      nbStimV++; impulsion(PIN_EVS, finEVS); ajouterOnde(t, 'k'); ajouterOnde(t + 5, 'l'); battement(t, 'P');
      Serial.printf("[%s] Ventricule : STIMULE (EVM = %d < seuil %d)\n", NOM_MODE[mode], maxEVM, seuil);
    }
  }
  if (mode == DDD && phase == 0) {
    phase = 1;
    maxEVM = 0;
    debutPhase = millis();
  } else {
    debutCycle();
  }
}

void changerMode(Mode m) {
  mode = m;
  Serial.printf("=> Mode %s\n", NOM_MODE[mode]);
  dernierBat = 0; rr = 0;
  debutCycle();
}

const char *regler(String nom, String val) {
  val.trim();
  int v = val.toInt();
  if (nom != "mode") {                       // chiffres seulement : toInt() lirait "30x" comme 30
    bool entier = val.length() > 0;
    for (unsigned i = 0; i < val.length(); i++) if (!isDigit(val[i])) entier = false;
    if (!entier) return "whole number expected";
  }
  if (nom == "mode") {
    val.toUpperCase();
    if (val == "AAI") changerMode(AAI);
    else if (val == "VVI") changerMode(VVI);
    else if (val == "DDD") changerMode(DDD);
    else return "mode: AAI, VVI or DDD";
  } else if (nom == "seuil") { if (v < 0 || v > 4095) return "threshold must be 0 to 4095"; seuil = v; }
  else if (nom == "freq") { if (v < 30 || v > 180) return "pacing rate must be 30 to 180 bpm"; freq = v; }
  else if (nom == "av")   { if (v < 50 || v > 300) return "AV delay must be 50 to 300 ms"; delaiAV = v; }
  else if (nom == "refr" || nom == "fmax") { }
  else return "unknown setting (Wokwi: mode, freq, seuil, av)";
  return NULL;
}

// ---- Réseau ----
WiFiClient tcp;
PubSubClient mqtt(tcp);
const String base = String("um6ss/pacemaker/") + ID_CARTE;
String cmdRecue; volatile bool cmdEnAttente = false;
int tsCode = 0; long tsLigne = 0;
unsigned long tEtat = 0, tEcg = 0, tEssaiMqtt = 0;

void recuMqtt(char *sujet, byte *donnees, unsigned int n) {
  cmdRecue = String((char *)donnees).substring(0, n);
  cmdEnAttente = true;
}

void appliquerCmdMqtt() {
  if (!cmdEnAttente) return;
  cmdEnAttente = false;
  String s = cmdRecue, erreurs;
  int debut = 0;
  while (debut < (int)s.length()) {
    int fin = s.indexOf('&', debut); if (fin < 0) fin = s.length();
    String paire = s.substring(debut, fin);
    int eg = paire.indexOf('=');
    if (eg > 0) { const char *e = regler(paire.substring(0, eg), paire.substring(eg + 1)); if (e) { erreurs += e; erreurs += ". "; } }
    debut = fin + 1;
  }
  Serial.printf("# Tableau de bord : %s -> %s\n", s.c_str(), erreurs.length() ? erreurs.c_str() : "OK");
  String rep = erreurs.length() ? "{\"ok\":false,\"erreur\":\"" + erreurs + "\"}" : "{\"ok\":true}";
  mqtt.publish((base + "/reponse").c_str(), rep.c_str());
}

String jsonEtat() {
  unsigned long t = millis();
  unsigned long det = (mode == AAI) ? nbNatA : nbNatV, sti = (mode == AAI) ? nbStimA : nbStimV;
  float bpm = rr ? 60000.0f / rr : 0;
  char b[900];
  snprintf(b, sizeof(b),
    "{\"t_ms\":%lu,\"mode\":\"%s\",\"freq\":%d,\"seuil\":%d,\"refr\":250,\"fmax\":120,"
    "\"coeur\":0,\"mode_coeur\":\"normal\",\"capture\":1,\"bpm\":%.1f,\"rr\":%lu,"
    "\"detectes\":%lu,\"stimules\":%lu,\"pct_stim\":%.1f,\"dernier\":\"%c\",\"depuis_evt\":%lu,"
    "\"batt_mV\":3900,\"niveau_batt\":0,\"anomalies\":0,\"retards\":0,\"demarrage\":\"wokwi\","
    "\"id\":\"%s\",\"wifi\":\"%s\",\"wifi_nom\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,"
    "\"mqtt\":%d,\"ts\":%d,\"ts_code\":%d,\"ts_ligne\":%ld,\"lat\":%.4f,\"lon\":%.4f,"
    "\"source\":\"wokwi\",\"av\":%d,\"eam\":%d,\"evm\":%d,\"stimA\":%lu,\"natA\":%lu,\"stimV\":%lu,\"natV\":%lu}",
    t, NOM_MODE[mode], freq, seuil, bpm, rr, det, sti, (det + sti) ? 100.0f * sti / (det + sti) : 0.0f,
    dernierType, dernierBat ? t - dernierBat : 0,
    ID_CARTE, WiFi.status() == WL_CONNECTED ? "connecte" : "recherche", WIFI_NOM,
    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI(), mqtt.connected() ? 1 : 0,
    strlen(TS_CLE_ECRITURE) ? 1 : 0, tsCode, tsLigne, LATITUDE, LONGITUDE,
    delaiAV, analogRead(PIN_EAM), analogRead(PIN_EVM), nbStimA, nbNatA, nbStimV, nbNatV);
  return String(b);
}

void publierEcg() {
  if (!nEcg) return;
  String s = "{\"t\":[", adc = "],\"adc\":[", evt = "],\"evt\":[";
  for (int i = 0; i < nEcg; i++) { if (i) { s += ','; adc += ','; } s += ecgT[i]; adc += ecgV[i]; }
  for (int i = 0; i < nEvt; i++) { if (i) evt += ','; evt += '['; evt += evtT[i]; evt += ",\""; evt += evtType[i]; evt += "\"]"; }
  s += adc + evt + "]}";
  mqtt.publish((base + "/ecg").c_str(), s.c_str());
  nEcg = 0; nEvt = 0;
}

void tacheThingSpeak(void *) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(20000));
    if (!strlen(TS_CLE_ECRITURE) || WiFi.status() != WL_CONNECTED) continue;
    unsigned long det = (mode == AAI) ? nbNatA : nbNatV, sti = (mode == AAI) ? nbStimA : nbStimV;
    char url[360];
    snprintf(url, sizeof(url),
      "http://api.thingspeak.com/update?api_key=%s&field1=%.1f&field2=%lu&field3=%.1f&field4=3900"
      "&field5=0&field6=%d&field7=%lu&field8=%lu&lat=%.5f&long=%.5f",
      TS_CLE_ECRITURE, rr ? 60000.0f / rr : 0.0f, rr, (det + sti) ? 100.0f * sti / (det + sti) : 0.0f,
      CODE_TS[mode], sti, det, LATITUDE, LONGITUDE);
    HTTPClient http;
    http.setTimeout(5000);
    http.begin(url);
    tsCode = http.GET();
    tsLigne = (tsCode == 200) ? http.getString().toInt() : -1;
    http.end();
    Serial.printf("# ThingSpeak : code %d, ligne %ld\n", tsCode, tsLigne);
  }
}

void reseau(unsigned long t) {
  if (WiFi.status() != WL_CONNECTED) return;
  if (!mqtt.connected() && t - tEssaiMqtt > 5000) {
    tEssaiMqtt = t;
    String client = String("wokwi-") + String((uint32_t)ESP.getEfuseMac(), HEX);
    String lwt = base + "/en_ligne";
    if (mqtt.connect(client.c_str(), NULL, NULL, lwt.c_str(), 0, true, "0")) {
      mqtt.publish(lwt.c_str(), "1", true);
      mqtt.subscribe((base + "/cmd").c_str());
      Serial.printf("# MQTT connecte, sujets %s/...\n", base.c_str());
    }
  }
  if (!mqtt.connected()) return;
  mqtt.loop();
  appliquerCmdMqtt();
  if (t - tEtat >= 1000) { tEtat = t; mqtt.publish((base + "/etat").c_str(), jsonEtat().c_str(), true); }
  if (t - tEcg >= 400) { tEcg = t; publierEcg(); }
}

// ---- Moniteur série ----
void afficherEtat() {
  Serial.printf("Mode %s | seuil %d | %d bpm | delai AV %d ms | EAM %d | EVM %d\n",
                NOM_MODE[mode], seuil, freq, delaiAV, analogRead(PIN_EAM), analogRead(PIN_EVM));
  Serial.printf("Oreillette : %lu stimulations, %lu naturels | Ventricule : %lu stimulations, %lu naturels\n",
                nbStimA, nbNatA, nbStimV, nbNatV);
  Serial.printf("WiFi %s | MQTT %s | ThingSpeak %s (code %d)\n",
                WiFi.status() == WL_CONNECTED ? "connecte" : "non connecte", mqtt.connected() ? "connecte" : "non connecte",
                strlen(TS_CLE_ECRITURE) ? "actif" : "sans cle", tsCode);
}

void lireCommande() {
  if (!Serial.available()) return;
  String ligne = Serial.readStringUntil('\n');
  ligne.trim();
  ligne.toLowerCase();
  int esp = ligne.indexOf(' ');
  String cmd = esp < 0 ? ligne : ligne.substring(0, esp);
  String arg = esp < 0 ? "" : ligne.substring(esp + 1);
  if (cmd == "etat") { afficherEtat(); return; }
  if (!cmd.length()) return;
  const char *e = regler(cmd, arg);
  if (e) Serial.printf("%s. Commandes : mode aai|vvi|ddd, seuil 0-4095, freq 30-180, av 50-300, etat\n", e);
  else afficherEtat();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_EAS, OUTPUT);     digitalWrite(PIN_EAS, LOW);
  pinMode(PIN_EVS, OUTPUT);     digitalWrite(PIN_EVS, LOW);
  pinMode(PIN_LED_NAT, OUTPUT);
  pinMode(PIN_BOUTON, INPUT_PULLUP);
  analogSetAttenuation(ADC_11db);
  Serial.println("Pacemaker Wokwi : POT1 = EAM, POT2 = EVM, bouton = mode");
  WiFi.begin(WIFI_NOM, "", 6);
  mqtt.setServer("broker.emqx.io", 1883);
  mqtt.setCallback(recuMqtt);
  mqtt.setBufferSize(4096);
  mqtt.setSocketTimeout(3);
  xTaskCreatePinnedToCore(tacheThingSpeak, "thingspeak", 6144, NULL, 1, NULL, 0);
  afficherEtat();
  debutCycle();
}

void loop() {
  unsigned long t = millis();

  int eam = analogRead(PIN_EAM);
  int evm = analogRead(PIN_EVM);
  if (eam > maxEAM) maxEAM = eam;
  if (evm > maxEVM) maxEVM = evm;

  if (t - debutPhase >= dureePhase()) finPhase();

  if (finEAS && t >= finEAS) { digitalWrite(PIN_EAS, LOW); finEAS = 0; }
  if (finEVS && t >= finEVS) { digitalWrite(PIN_EVS, LOW); finEVS = 0; }
  if (finLedN && t >= finLedN) { digitalWrite(PIN_LED_NAT, LOW); finLedN = 0; }

  static unsigned long dernierAppui = 0;
  if (digitalRead(PIN_BOUTON) == LOW && t - dernierAppui > 250) {
    dernierAppui = t;
    changerMode((Mode)((mode + 1) % 3));
  }

  if (t - tEchant >= 4 && nEcg < NECG && t > RETARD_ECG) {
    tEchant = t; ecgT[nEcg] = t - RETARD_ECG; ecgV[nEcg] = valeurEcg(t - RETARD_ECG); nEcg++;
  }
  reseau(t);
  lireCommande();
  delay(2);
}
