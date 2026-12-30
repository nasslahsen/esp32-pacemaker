// ESP32 pacemaker: AAI, VVI and DDD modes (Wokwi simulation)
// https://wokwi.com/projects/483018657131666433

#include <WiFi.h>
#include <HTTPClient.h>
#include <PubSubClient.h>

// ---- Network settings ----
#define WIFI_NOM        "Wokwi-GUEST"
#define ID_CARTE        "pm-um6ss"
#define TS_CLE_ECRITURE ""
const float LATITUDE = 33.9802, LONGITUDE = -6.8571;

// ---- Pins ----
#define PIN_EAM      34
#define PIN_EVM      35
#define PIN_EAS      21
#define PIN_EVS      19
#define PIN_LED_OWN  18
#define PIN_BUTTON    4

enum Mode { AAI, VVI, DDD };
const char *MODE_NAMES[] = { "AAI", "VVI", "DDD" };
const int CODE_TS[] = { 3, 0, 4 };

Mode mode    = VVI;
int  threshold   = 2000;
int  rate    = 60;
int  avDelay = 150;
const int WIDTH_MS = 50;

int phase;
unsigned long phaseStart;
int maxEAM = 0, maxEVM = 0;
unsigned long easEnd = 0, evsEnd = 0, ownLedEnd = 0;
unsigned long pacedA = 0, pacedV = 0, ownA = 0, ownV = 0;

unsigned long lastBeat = 0, rr = 0;
char lastType = '-';

// ---- Rebuilt ECG ----
const unsigned long ECG_DELAY = 300;
struct Wave { unsigned long t; char type; };
Wave waves[16]; int waveCount = 0;
const int NECG = 200;
unsigned long ecgT[NECG]; int ecgV[NECG]; int nEcg = 0;
char evtType[8]; unsigned long evtT[8]; int nEvt = 0;
unsigned long tSample = 0;

void addWave(unsigned long t, char type) {
  if (waveCount == 16) { memmove(waves, waves + 1, sizeof(Wave) * 15); waveCount = 15; }
  waves[waveCount++] = { t, type };
}
void addEvent(unsigned long t, char type) {
  if (nEvt < 8) { evtT[nEvt] = t; evtType[nEvt] = type; nEvt++; }
}
const uint8_t ECG_WAVE[350] = {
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
float waveAt(float i) {
  if (i < 0 || i >= 349) return 48;
  int k = (int)i; float f = i - k;
  return ECG_WAVE[k] * (1 - f) + ECG_WAVE[k + 1] * f;
}
float qrsIndex(float x, float msQ) { float stop = 88 * msQ; return x < stop ? 92 + x / msQ : 180 + (x - stop) / 2; }
int ecgValue(unsigned long t) {
  float v = 1800 + 25 * sinf(6.2832f * t / 4000.0f) + random(-6, 7);
  for (int i = 0; i < waveCount; i++) {
    float x = (float)t - (float)waves[i].t;
    if (x < -100 || x > 600) continue;
    switch (waves[i].type) {
      case 'p': { float k = (x + 90) / 2; if (k >= 0 && k < 92) v += (waveAt(k) - 48) * 8; } break;
      case 'q': if (x >= 0) v += (waveAt(qrsIndex(x, 1.3f)) - 48) * 8; break;
      case 'l': if (x >= 0) { float k = qrsIndex(x, 2.2f); v += (k < 180 ? 1 : -1.1f) * (waveAt(k) - 48) * 8; } break;
      case 'k': if (x >= 0 && x < 6) v += 900; else if (x >= 6 && x < 12) v -= 120; break;
    }
  }
  return constrain((int)v, 0, 4095);
}

// ---- Pacing logic ----
unsigned long phaseLength() {
  unsigned long T = 60000UL / rate;
  if (mode == DDD) return phase == 0 ? T - avDelay : avDelay;
  return T;
}

void startCycle() {
  phase = (mode == VVI) ? 1 : 0;
  maxEAM = maxEVM = 0;
  phaseStart = millis();
}

void pulse(int pin, unsigned long &stop) {
  digitalWrite(pin, HIGH);
  stop = millis() + WIDTH_MS;
}

void ownBeat() {
  digitalWrite(PIN_LED_OWN, HIGH);
  ownLedEnd = millis() + WIDTH_MS;
}

void beat(unsigned long t, char type) {
  if (lastBeat) rr = t - lastBeat;
  lastBeat = t; lastType = type;
  addEvent(t, type);
}

void endPhase() {
  unsigned long t = millis();
  if (phase == 0) {
    if (maxEAM > threshold) {
      ownA++; ownBeat(); addWave(t, 'p');
      if (mode == AAI) beat(t, 'S');
      Serial.printf("[%s] Atrium: own beat (EAM = %d > threshold %d)\n", MODE_NAMES[mode], maxEAM, threshold);
    } else {
      pacedA++; pulse(PIN_EAS, easEnd); addWave(t, 'k'); addWave(t + 5, 'p');
      if (mode == AAI) beat(t, 'P');
      Serial.printf("[%s] Atrium: PACED (EAM = %d < threshold %d)\n", MODE_NAMES[mode], maxEAM, threshold);
    }
    if (mode == AAI) addWave(t + 160, 'q');
  } else {
    if (mode == VVI && analogRead(PIN_EAM) > threshold) addWave(t - 160, 'p');
    if (maxEVM > threshold) {
      ownV++; ownBeat(); addWave(t, 'q'); beat(t, 'S');
      Serial.printf("[%s] Ventricle: own beat (EVM = %d > threshold %d)\n", MODE_NAMES[mode], maxEVM, threshold);
    } else {
      pacedV++; pulse(PIN_EVS, evsEnd); addWave(t, 'k'); addWave(t + 5, 'l'); beat(t, 'P');
      Serial.printf("[%s] Ventricle: PACED (EVM = %d < threshold %d)\n", MODE_NAMES[mode], maxEVM, threshold);
    }
  }
  if (mode == DDD && phase == 0) {
    phase = 1;
    maxEVM = 0;
    phaseStart = millis();
  } else {
    startCycle();
  }
}

void changeMode(Mode m) {
  mode = m;
  Serial.printf("=> Mode %s\n", MODE_NAMES[mode]);
  lastBeat = 0; rr = 0;
  startCycle();
}

const char *setSetting(String name, String val) {
  val.trim();
  int v = val.toInt();
  if (name != "mode") {                       // digits only: toInt() would read "30x" as 30
    bool isNumber = val.length() > 0;
    for (unsigned i = 0; i < val.length(); i++) if (!isDigit(val[i])) isNumber = false;
    if (!isNumber) return "whole number expected";
  }
  if (name == "mode") {
    val.toUpperCase();
    if (val == "AAI") changeMode(AAI);
    else if (val == "VVI") changeMode(VVI);
    else if (val == "DDD") changeMode(DDD);
    else return "mode: AAI, VVI or DDD";
  } else if (name == "seuil") { if (v < 0 || v > 4095) return "threshold must be 0 to 4095"; threshold = v; }
  else if (name == "freq") { if (v < 30 || v > 180) return "pacing rate must be 30 to 180 bpm"; rate = v; }
  else if (name == "av")   { if (v < 50 || v > 300) return "AV delay must be 50 to 300 ms"; avDelay = v; }
  else if (name == "refr" || name == "fmax") { }
  else return "unknown setting (Wokwi: mode, freq, seuil, av)";
  return NULL;
}

// ---- Network ----
WiFiClient tcp;
PubSubClient mqtt(tcp);
const String base = String("um6ss/pacemaker/") + ID_CARTE;
String cmdReceived; volatile bool cmdPending = false;
int tsCode = 0; long tsRow = 0;
unsigned long tState = 0, tEcg = 0, tMqttTry = 0;

void onMqtt(char *topic, byte *data, unsigned int n) {
  cmdReceived = String((char *)data).substring(0, n);
  cmdPending = true;
}

void applyMqttCommand() {
  if (!cmdPending) return;
  cmdPending = false;
  String s = cmdReceived, errors;
  int start = 0;
  while (start < (int)s.length()) {
    int stop = s.indexOf('&', start); if (stop < 0) stop = s.length();
    String item = s.substring(start, stop);
    int eq = item.indexOf('=');
    if (eq > 0) { const char *e = setSetting(item.substring(0, eq), item.substring(eq + 1)); if (e) { errors += e; errors += ". "; } }
    start = stop + 1;
  }
  Serial.printf("# Dashboard: %s -> %s\n", s.c_str(), errors.length() ? errors.c_str() : "OK");
  String rep = errors.length() ? "{\"ok\":false,\"erreur\":\"" + errors + "\"}" : "{\"ok\":true}";
  mqtt.publish((base + "/reponse").c_str(), rep.c_str());
}

String stateJson() {
  unsigned long t = millis();
  unsigned long sensed = (mode == AAI) ? ownA : ownV, paced = (mode == AAI) ? pacedA : pacedV;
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
    t, MODE_NAMES[mode], rate, threshold, bpm, rr, sensed, paced, (sensed + paced) ? 100.0f * paced / (sensed + paced) : 0.0f,
    lastType, lastBeat ? t - lastBeat : 0,
    ID_CARTE, WiFi.status() == WL_CONNECTED ? "connecte" : "recherche", WIFI_NOM,
    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI(), mqtt.connected() ? 1 : 0,
    strlen(TS_CLE_ECRITURE) ? 1 : 0, tsCode, tsRow, LATITUDE, LONGITUDE,
    avDelay, analogRead(PIN_EAM), analogRead(PIN_EVM), pacedA, ownA, pacedV, ownV);
  return String(b);
}

void publishEcg() {
  if (!nEcg) return;
  String s = "{\"t\":[", adc = "],\"adc\":[", evt = "],\"evt\":[";
  for (int i = 0; i < nEcg; i++) { if (i) { s += ','; adc += ','; } s += ecgT[i]; adc += ecgV[i]; }
  for (int i = 0; i < nEvt; i++) { if (i) evt += ','; evt += '['; evt += evtT[i]; evt += ",\""; evt += evtType[i]; evt += "\"]"; }
  s += adc + evt + "]}";
  mqtt.publish((base + "/ecg").c_str(), s.c_str());
  nEcg = 0; nEvt = 0;
}

void thingSpeakTask(void *) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(20000));
    if (!strlen(TS_CLE_ECRITURE) || WiFi.status() != WL_CONNECTED) continue;
    unsigned long sensed = (mode == AAI) ? ownA : ownV, paced = (mode == AAI) ? pacedA : pacedV;
    char url[360];
    snprintf(url, sizeof(url),
      "http://api.thingspeak.com/update?api_key=%s&field1=%.1f&field2=%lu&field3=%.1f&field4=3900"
      "&field5=0&field6=%d&field7=%lu&field8=%lu&lat=%.5f&long=%.5f",
      TS_CLE_ECRITURE, rr ? 60000.0f / rr : 0.0f, rr, (sensed + paced) ? 100.0f * paced / (sensed + paced) : 0.0f,
      CODE_TS[mode], paced, sensed, LATITUDE, LONGITUDE);
    HTTPClient http;
    http.setTimeout(5000);
    http.begin(url);
    tsCode = http.GET();
    tsRow = (tsCode == 200) ? http.getString().toInt() : -1;
    http.end();
    Serial.printf("# ThingSpeak: code %d, row %ld\n", tsCode, tsRow);
  }
}

void runNetwork(unsigned long t) {
  if (WiFi.status() != WL_CONNECTED) return;
  if (!mqtt.connected() && t - tMqttTry > 5000) {
    tMqttTry = t;
    String client = String("wokwi-") + String((uint32_t)ESP.getEfuseMac(), HEX);
    String lwt = base + "/en_ligne";
    if (mqtt.connect(client.c_str(), NULL, NULL, lwt.c_str(), 0, true, "0")) {
      mqtt.publish(lwt.c_str(), "1", true);
      mqtt.subscribe((base + "/cmd").c_str());
      Serial.printf("# MQTT connected, topics %s/...\n", base.c_str());
    }
  }
  if (!mqtt.connected()) return;
  mqtt.loop();
  applyMqttCommand();
  if (t - tState >= 1000) { tState = t; mqtt.publish((base + "/etat").c_str(), stateJson().c_str(), true); }
  if (t - tEcg >= 400) { tEcg = t; publishEcg(); }
}

// ---- Serial monitor ----
void printStatus() {
  Serial.printf("Mode %s | threshold %d | %d bpm | AV delay %d ms | EAM %d | EVM %d\n",
                MODE_NAMES[mode], threshold, rate, avDelay, analogRead(PIN_EAM), analogRead(PIN_EVM));
  Serial.printf("Atrium: %lu paced, %lu own beats | Ventricle: %lu paced, %lu own beats\n",
                pacedA, ownA, pacedV, ownV);
  Serial.printf("WiFi %s | MQTT %s | ThingSpeak %s (code %d)\n",
                WiFi.status() == WL_CONNECTED ? "connected" : "not connected", mqtt.connected() ? "connected" : "not connected",
                strlen(TS_CLE_ECRITURE) ? "on" : "no key", tsCode);
}

void readCommand() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  line.toLowerCase();
  int esp = line.indexOf(' ');
  String cmd = esp < 0 ? line : line.substring(0, esp);
  String arg = esp < 0 ? "" : line.substring(esp + 1);
  if (cmd == "etat") { printStatus(); return; }
  if (!cmd.length()) return;
  const char *e = setSetting(cmd, arg);
  if (e) Serial.printf("%s. Commands: mode aai|vvi|ddd, seuil (threshold) 0-4095, freq (rate) 30-180, av 50-300, etat (status)\n", e);
  else printStatus();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_EAS, OUTPUT);     digitalWrite(PIN_EAS, LOW);
  pinMode(PIN_EVS, OUTPUT);     digitalWrite(PIN_EVS, LOW);
  pinMode(PIN_LED_OWN, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  analogSetAttenuation(ADC_11db);
  Serial.println("Wokwi pacemaker: POT1 = EAM, POT2 = EVM, button = mode");
  WiFi.begin(WIFI_NOM, "", 6);
  mqtt.setServer("broker.emqx.io", 1883);
  mqtt.setCallback(onMqtt);
  mqtt.setBufferSize(4096);
  mqtt.setSocketTimeout(3);
  xTaskCreatePinnedToCore(thingSpeakTask, "thingspeak", 6144, NULL, 1, NULL, 0);
  printStatus();
  startCycle();
}

void loop() {
  unsigned long t = millis();

  int eam = analogRead(PIN_EAM);
  int evm = analogRead(PIN_EVM);
  if (eam > maxEAM) maxEAM = eam;
  if (evm > maxEVM) maxEVM = evm;

  if (t - phaseStart >= phaseLength()) endPhase();

  if (easEnd && t >= easEnd) { digitalWrite(PIN_EAS, LOW); easEnd = 0; }
  if (evsEnd && t >= evsEnd) { digitalWrite(PIN_EVS, LOW); evsEnd = 0; }
  if (ownLedEnd && t >= ownLedEnd) { digitalWrite(PIN_LED_OWN, LOW); ownLedEnd = 0; }

  static unsigned long lastPress = 0;
  if (digitalRead(PIN_BUTTON) == LOW && t - lastPress > 250) {
    lastPress = t;
    changeMode((Mode)((mode + 1) % 3));
  }

  if (t - tSample >= 4 && nEcg < NECG && t > ECG_DELAY) {
    tSample = t; ecgT[nEcg] = t - ECG_DELAY; ecgV[nEcg] = ecgValue(t - ECG_DELAY); nEcg++;
  }
  runNetwork(t);
  readCommand();
  delay(2);
}
