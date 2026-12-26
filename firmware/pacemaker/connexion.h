// Connexion internet : WiFi, MQTT (broker.emqx.io) et ThingSpeak

#include <PubSubClient.h>
#include <HTTPClient.h>
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef TS_CLE_ECRITURE
#define TS_CLE_ECRITURE ""
#endif
#ifndef WIFI_NOM
#define WIFI_NOM ""
#endif
#ifndef WIFI_MDP
#define WIFI_MDP ""
#endif
#ifndef ID_CARTE
#define ID_CARTE "pm-um6ss"
#endif
#ifndef LATITUDE
#define LATITUDE 33.9802f
#endif
#ifndef LONGITUDE
#define LONGITUDE -6.8571f
#endif

const char *BROKER_MQTT = "broker.emqx.io";
const uint16_t PORT_MQTT = 1883;
const uint32_t PERIODE_TS_MS = 20000;

String wifiNom, wifiMdp, tsCle, idCarte, baseMqtt;
float latitude, longitude;
WiFiClient clientMqttTcp;
PubSubClient mqtt(clientMqttTcp);
volatile bool reconnecterWifi = false;
volatile bool mqttConnecte = false;
int tsDernierCode = 0;
long tsDerniereLigne = -1;

QueueHandle_t fileCommandes;
struct Commande { char texte[160]; };
char reponseMqtt[200];
volatile bool reponseEnAttente = false;

const char *etatWifi() {
  if (wifiNom.length() == 0) return "non configure";
  return WiFi.status() == WL_CONNECTED ? "connecte" : "recherche";
}

String jsonReseau() {
  char b[320];
  bool ok = (WiFi.status() == WL_CONNECTED);
  snprintf(b, sizeof(b),
    ",\"id\":\"%s\",\"wifi\":\"%s\",\"wifi_nom\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,"
    "\"mqtt\":%d,\"ts\":%d,\"ts_code\":%d,\"ts_ligne\":%ld,\"lat\":%.4f,\"lon\":%.4f",
    idCarte.c_str(), etatWifi(), wifiNom.c_str(), ok ? WiFi.localIP().toString().c_str() : "",
    ok ? WiFi.RSSI() : 0, mqttConnecte ? 1 : 0, tsCle.length() ? 1 : 0, tsDernierCode, tsDerniereLigne, latitude, longitude);
  return String(b);
}

void afficherReseau() {
  bool ok = (WiFi.status() == WL_CONNECTED);
  Serial.printf("# id=%s | WiFi \"%s\" : %s %s | MQTT %s %s | ThingSpeak %s (code %d, ligne %ld)\n",
    idCarte.c_str(), wifiNom.c_str(), etatWifi(), ok ? WiFi.localIP().toString().c_str() : "",
    BROKER_MQTT, mqttConnecte ? "connecte" : "deconnecte",
    tsCle.length() ? "actif" : "sans cle", tsDernierCode, tsDerniereLigne);
  Serial.printf("# sujets MQTT : %s/etat, /ecg, /cmd\n", baseMqtt.c_str());
}

bool commandeReseau(const String &nom, const String &val) {
  if (nom == "wifi_nom")      { wifiNom = val; nvs.putString("wifi_nom", val); reconnecterWifi = true; }
  else if (nom == "wifi_mdp") { wifiMdp = val; nvs.putString("wifi_mdp", val); reconnecterWifi = true; }
  else if (nom == "ts_cle")   { tsCle = val; nvs.putString("ts_cle", val); tsDernierCode = 0; tsDerniereLigne = -1; }
  else if (nom == "id") {
    if (val.length() < 3 || val.length() > 24) { Serial.println(F("# ERREUR id : 3 a 24 caracteres")); return true; }
    idCarte = val; nvs.putString("id", val);
    baseMqtt = "um6ss/pacemaker/" + idCarte;
    reconnecterWifi = true;
  }
  else if (nom == "lat" || nom == "lon") {
    float v = val.toFloat(), lim = (nom == "lat") ? 90 : 180;
    if (val.length() == 0 || v < -lim || v > lim) { Serial.printf("# ERREUR %s : entre %d et %d\n", nom.c_str(), (int)-lim, (int)lim); return true; }
    if (nom == "lat") latitude = v; else longitude = v;
    nvs.putFloat(nom.c_str(), v);
  }
  else if (nom == "reseau")   { afficherReseau(); return true; }
  else return false;
  Serial.printf("# OK %s\n", nom.c_str());
  return true;
}

void recuMqtt(char *sujet, byte *donnees, unsigned int n) {
  Commande c;
  n = min(n, (unsigned int)sizeof(c.texte) - 1);
  memcpy(c.texte, donnees, n); c.texte[n] = 0;
  xQueueSend(fileCommandes, &c, 0);
}

void appliquerCommandesMqtt() {
  Commande c;
  while (xQueueReceive(fileCommandes, &c, 0) == pdTRUE) {
    String s = c.texte, erreurs;
    int debut = 0;
    while (debut < (int)s.length()) {
      int fin = s.indexOf('&', debut); if (fin < 0) fin = s.length();
      String paire = s.substring(debut, fin);
      int eg = paire.indexOf('=');
      String nom = paire.substring(0, eg);
      bool autorise = nom == "coeur" || nom == "mode_coeur" || nom == "pot" || nom == "batterie" || nom == "batt_adc";
      if (eg > 0 && !autorise) {
        erreurs += nom + ": pacing settings can't be changed over the internet. ";
      } else if (eg > 0) {
        const char *err = reglerParametre(nom, paire.substring(eg + 1));
        if (err) { erreurs += err; erreurs += ". "; }
      }
      debut = fin + 1;
    }
    if (erreurs.length() == 0) sauverParametres();
    Serial.printf("# MQTT cmd %s : %s\n", c.texte, erreurs.length() ? erreurs.c_str() : "OK");
    if (erreurs.length()) snprintf(reponseMqtt, sizeof(reponseMqtt), "{\"ok\":false,\"erreur\":\"%s\"}", erreurs.c_str());
    else strcpy(reponseMqtt, "{\"ok\":true}");
    reponseEnAttente = true;
  }
}

uint32_t posMqtt = 0;
void publierEcg() {
  uint32_t fin = posEcriture;
  if (fin - posMqtt > 500) posMqtt = fin - 500;
  String t = "{\"t\":[", adc = "],\"adc\":[", evt = "],\"evt\":[";
  bool premier = true;
  for (uint32_t i = posMqtt; i < fin; i++) {
    const Echantillon &e = tampon[i % TAILLE_TAMPON];
    if ((i % 4) != 0 && !e.evt) continue;
    if (!premier) { t += ','; adc += ','; }
    t += e.t; adc += e.adc;
    if (e.evt) { if (evt.length() > 9) evt += ','; evt += '['; evt += e.t; evt += ",\""; evt += e.evt; evt += "\"]"; }
    premier = false;
  }
  posMqtt = fin;
  String s = t + adc + evt + "]}";
  mqtt.publish((baseMqtt + "/ecg").c_str(), s.c_str());
}

void envoyerThingSpeak() {
  uint32_t total = E.nbDetectes + E.nbStimules;
  char url[360];
  snprintf(url, sizeof(url),
    "http://api.thingspeak.com/update?api_key=%s&field1=%.1f&field2=%lu&field3=%.1f&field4=%u"
    "&field5=%lu&field6=%u&field7=%lu&field8=%lu&lat=%.5f&long=%.5f",
    tsCle.c_str(), E.bpm, (unsigned long)E.rr, total ? 100.0f * E.nbStimules / total : 0.0f,
    E.batt_mV, (unsigned long)E.anomalies, P.modePM, (unsigned long)E.nbStimules, (unsigned long)E.nbDetectes, latitude, longitude);
  HTTPClient http;
  http.setConnectTimeout(4000);
  http.setTimeout(4000);
  http.begin(url);
  tsDernierCode = http.GET();
  tsDerniereLigne = (tsDernierCode == 200) ? http.getString().toInt() : -1;
  http.end();
}

void tacheReseau(void *) {
  uint32_t tEtat = 0, tEcg = 0, tTs = 0, tEssaiMqtt = 0;
  bool wifiAvant = false;
  for (;;) {
    if (reconnecterWifi) {
      reconnecterWifi = false;
      mqtt.disconnect();
      WiFi.disconnect(false, false);
      if (wifiNom.length()) WiFi.begin(wifiNom.c_str(), wifiMdp.c_str());
    }
    bool wifiOk = (WiFi.status() == WL_CONNECTED);
    if (wifiOk != wifiAvant) {
      wifiAvant = wifiOk;
      if (wifiOk) Serial.printf("# WiFi \"%s\" connecte, IP %s\n", wifiNom.c_str(), WiFi.localIP().toString().c_str());
      else if (wifiNom.length()) Serial.printf("# WiFi \"%s\" perdu\n", wifiNom.c_str());
    }
    uint32_t t = millis();

    if (wifiOk && !mqtt.connected() && t - tEssaiMqtt > 5000) {
      tEssaiMqtt = t;
      String client = "pm-" + idCarte + "-" + String((uint32_t)esp_random(), HEX);
      String lwt = baseMqtt + "/en_ligne";
      if (mqtt.connect(client.c_str(), NULL, NULL, lwt.c_str(), 0, true, "0")) {
        mqtt.publish(lwt.c_str(), "1", true);
        mqtt.subscribe((baseMqtt + "/cmd").c_str());
        posMqtt = posEcriture;
        Serial.printf("# MQTT connecte a %s, sujets %s/...\n", BROKER_MQTT, baseMqtt.c_str());
      }
    }
    mqttConnecte = mqtt.connected();

    if (mqttConnecte) {
      mqtt.loop();
      if (reponseEnAttente) { reponseEnAttente = false; mqtt.publish((baseMqtt + "/reponse").c_str(), reponseMqtt); }
      if (t - tEcg >= 500)  { tEcg = t; publierEcg(); }
      if (t - tEtat >= 1000) { tEtat = t; mqtt.publish((baseMqtt + "/etat").c_str(), jsonEtat().c_str(), true); }
    }
    if (wifiOk && tsCle.length() && t - tTs >= PERIODE_TS_MS) { tTs = t; envoyerThingSpeak(); }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void demarrerReseau() {
  bool wifiPrereg = strlen(WIFI_NOM) > 0;
  wifiNom = wifiPrereg ? String(WIFI_NOM) : nvs.getString("wifi_nom", "");
  wifiMdp = wifiPrereg ? String(WIFI_MDP) : nvs.getString("wifi_mdp", "");
  tsCle   = strlen(TS_CLE_ECRITURE) ? String(TS_CLE_ECRITURE) : nvs.getString("ts_cle", "");
  latitude  = nvs.getFloat("lat", LATITUDE);
  longitude = nvs.getFloat("lon", LONGITUDE);
  idCarte = strlen(ID_CARTE) ? String(ID_CARTE) : nvs.getString("id", "pm-um6ss");
  baseMqtt = "um6ss/pacemaker/" + idCarte;

  fileCommandes = xQueueCreate(4, sizeof(Commande));
  mqtt.setServer(BROKER_MQTT, PORT_MQTT);
  mqtt.setCallback(recuMqtt);
  mqtt.setBufferSize(2048);
  mqtt.setSocketTimeout(4);
  clientMqttTcp.setTimeout(4);
  if (wifiNom.length()) WiFi.begin(wifiNom.c_str(), wifiMdp.c_str());
  xTaskCreatePinnedToCore(tacheReseau, "reseau", 8192, NULL, 1, NULL, 0);
  afficherReseau();
}
