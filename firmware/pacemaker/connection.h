// Internet connection: Wi-Fi, MQTT (broker.emqx.io) and ThingSpeak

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

const char *MQTT_BROKER = "broker.emqx.io";
const uint16_t MQTT_PORT = 1883;
const uint32_t TS_PERIOD_MS = 20000;

String wifiName, wifiPassword, tsKey, boardId, mqttBase;
float latitude, longitude;
WiFiClient mqttTcpClient;
PubSubClient mqtt(mqttTcpClient);
volatile bool reconnectWifi = false;
volatile bool mqttConnected = false;
int tsLastCode = 0;
long tsLastRow = -1;

QueueHandle_t commandQueue;
struct Command { char text[160]; };
char mqttReply[200];
volatile bool replyPending = false;

const char *wifiStatus() {
  if (wifiName.length() == 0) return "non configure";
  return WiFi.status() == WL_CONNECTED ? "connecte" : "recherche";
}

String networkJson() {
  char b[320];
  bool ok = (WiFi.status() == WL_CONNECTED);
  snprintf(b, sizeof(b),
    ",\"id\":\"%s\",\"wifi\":\"%s\",\"wifi_nom\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,"
    "\"mqtt\":%d,\"ts\":%d,\"ts_code\":%d,\"ts_ligne\":%ld,\"lat\":%.4f,\"lon\":%.4f",
    boardId.c_str(), wifiStatus(), wifiName.c_str(), ok ? WiFi.localIP().toString().c_str() : "",
    ok ? WiFi.RSSI() : 0, mqttConnected ? 1 : 0, tsKey.length() ? 1 : 0, tsLastCode, tsLastRow, latitude, longitude);
  return String(b);
}

void printNetwork() {
  bool ok = (WiFi.status() == WL_CONNECTED);
  Serial.printf("# id=%s | WiFi \"%s\": %s %s | MQTT %s %s | ThingSpeak %s (code %d, row %ld)\n",
    boardId.c_str(), wifiName.c_str(), wifiStatus(), ok ? WiFi.localIP().toString().c_str() : "",
    MQTT_BROKER, mqttConnected ? "connected" : "disconnected",
    tsKey.length() ? "on" : "no key", tsLastCode, tsLastRow);
  Serial.printf("# MQTT topics: %s/etat, /ecg, /cmd\n", mqttBase.c_str());
}

bool networkCommand(const String &name, const String &val) {
  if (name == "wifi_nom")      { wifiName = val; nvs.putString("wifi_nom", val); reconnectWifi = true; }
  else if (name == "wifi_mdp") { wifiPassword = val; nvs.putString("wifi_mdp", val); reconnectWifi = true; }
  else if (name == "ts_cle")   { tsKey = val; nvs.putString("ts_cle", val); tsLastCode = 0; tsLastRow = -1; }
  else if (name == "id") {
    if (val.length() < 3 || val.length() > 24) { Serial.println(F("# ERROR id: 3 to 24 characters")); return true; }
    boardId = val; nvs.putString("id", val);
    mqttBase = "um6ss/pacemaker/" + boardId;
    reconnectWifi = true;
  }
  else if (name == "lat" || name == "lon") {
    float v = val.toFloat(), lim = (name == "lat") ? 90 : 180;
    if (val.length() == 0 || v < -lim || v > lim) { Serial.printf("# ERROR %s: between %d and %d\n", name.c_str(), (int)-lim, (int)lim); return true; }
    if (name == "lat") latitude = v; else longitude = v;
    nvs.putFloat(name.c_str(), v);
  }
  else if (name == "reseau")   { printNetwork(); return true; }
  else return false;
  Serial.printf("# OK %s\n", name.c_str());
  return true;
}

void onMqtt(char *topic, byte *data, unsigned int n) {
  Command c;
  n = min(n, (unsigned int)sizeof(c.text) - 1);
  memcpy(c.text, data, n); c.text[n] = 0;
  xQueueSend(commandQueue, &c, 0);
}

void applyMqttCommands() {
  Command c;
  while (xQueueReceive(commandQueue, &c, 0) == pdTRUE) {
    String s = c.text, errors;
    int start = 0;
    while (start < (int)s.length()) {
      int stop = s.indexOf('&', start); if (stop < 0) stop = s.length();
      String item = s.substring(start, stop);
      int eq = item.indexOf('=');
      String name = item.substring(0, eq);
      bool allowed = name == "coeur" || name == "mode_coeur" || name == "pot" || name == "batterie" || name == "batt_adc";
      if (eq > 0 && !allowed) {
        errors += name + ": pacing settings can't be changed over the internet. ";
      } else if (eq > 0) {
        const char *err = setSetting(name, item.substring(eq + 1));
        if (err) { errors += err; errors += ". "; }
      }
      start = stop + 1;
    }
    if (errors.length() == 0) saveSettings();
    Serial.printf("# MQTT cmd %s: %s\n", c.text, errors.length() ? errors.c_str() : "OK");
    if (errors.length()) snprintf(mqttReply, sizeof(mqttReply), "{\"ok\":false,\"erreur\":\"%s\"}", errors.c_str());
    else strcpy(mqttReply, "{\"ok\":true}");
    replyPending = true;
  }
}

uint32_t mqttPos = 0;
void publishEcg() {
  uint32_t stop = writePos;
  if (stop - mqttPos > 500) mqttPos = stop - 500;
  String t = "{\"t\":[", adc = "],\"adc\":[", evt = "],\"evt\":[";
  bool isFirst = true;
  for (uint32_t i = mqttPos; i < stop; i++) {
    const Sample &e = buffer[i % BUFFER_SIZE];
    if ((i % 4) != 0 && !e.evt) continue;
    if (!isFirst) { t += ','; adc += ','; }
    t += e.t; adc += e.adc;
    if (e.evt) { if (evt.length() > 9) evt += ','; evt += '['; evt += e.t; evt += ",\""; evt += e.evt; evt += "\"]"; }
    isFirst = false;
  }
  mqttPos = stop;
  String s = t + adc + evt + "]}";
  mqtt.publish((mqttBase + "/ecg").c_str(), s.c_str());
}

void sendThingSpeak() {
  uint32_t total = E.sensedCount + E.pacedCount;
  char url[360];
  snprintf(url, sizeof(url),
    "http://api.thingspeak.com/update?api_key=%s&field1=%.1f&field2=%lu&field3=%.1f&field4=%u"
    "&field5=%lu&field6=%u&field7=%lu&field8=%lu&lat=%.5f&long=%.5f",
    tsKey.c_str(), E.bpm, (unsigned long)E.rr, total ? 100.0f * E.pacedCount / total : 0.0f,
    E.batt_mV, (unsigned long)E.alarmFlags, P.pacingMode, (unsigned long)E.pacedCount, (unsigned long)E.sensedCount, latitude, longitude);
  HTTPClient http;
  http.setConnectTimeout(4000);
  http.setTimeout(4000);
  http.begin(url);
  tsLastCode = http.GET();
  tsLastRow = (tsLastCode == 200) ? http.getString().toInt() : -1;
  http.end();
}

void networkTask(void *) {
  uint32_t tState = 0, tEcg = 0, tTs = 0, tMqttTry = 0;
  bool wifiBefore = false;
  for (;;) {
    if (reconnectWifi) {
      reconnectWifi = false;
      mqtt.disconnect();
      WiFi.disconnect(false, false);
      if (wifiName.length()) WiFi.begin(wifiName.c_str(), wifiPassword.c_str());
    }
    bool wifiOk = (WiFi.status() == WL_CONNECTED);
    if (wifiOk != wifiBefore) {
      wifiBefore = wifiOk;
      if (wifiOk) Serial.printf("# WiFi \"%s\" connected, IP %s\n", wifiName.c_str(), WiFi.localIP().toString().c_str());
      else if (wifiName.length()) Serial.printf("# WiFi \"%s\" lost\n", wifiName.c_str());
    }
    uint32_t t = millis();

    if (wifiOk && !mqtt.connected() && t - tMqttTry > 5000) {
      tMqttTry = t;
      String client = "pm-" + boardId + "-" + String((uint32_t)esp_random(), HEX);
      String lwt = mqttBase + "/en_ligne";
      if (mqtt.connect(client.c_str(), NULL, NULL, lwt.c_str(), 0, true, "0")) {
        mqtt.publish(lwt.c_str(), "1", true);
        mqtt.subscribe((mqttBase + "/cmd").c_str());
        mqttPos = writePos;
        Serial.printf("# MQTT connected to %s, topics %s/...\n", MQTT_BROKER, mqttBase.c_str());
      }
    }
    mqttConnected = mqtt.connected();

    if (mqttConnected) {
      mqtt.loop();
      if (replyPending) { replyPending = false; mqtt.publish((mqttBase + "/reponse").c_str(), mqttReply); }
      if (t - tEcg >= 500)  { tEcg = t; publishEcg(); }
      if (t - tState >= 1000) { tState = t; mqtt.publish((mqttBase + "/etat").c_str(), stateJson().c_str(), true); }
    }
    if (wifiOk && tsKey.length() && t - tTs >= TS_PERIOD_MS) { tTs = t; sendThingSpeak(); }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void startNetwork() {
  bool wifiPreset = strlen(WIFI_NOM) > 0;
  wifiName = wifiPreset ? String(WIFI_NOM) : nvs.getString("wifi_nom", "");
  wifiPassword = wifiPreset ? String(WIFI_MDP) : nvs.getString("wifi_mdp", "");
  tsKey   = strlen(TS_CLE_ECRITURE) ? String(TS_CLE_ECRITURE) : nvs.getString("ts_cle", "");
  latitude  = nvs.getFloat("lat", LATITUDE);
  longitude = nvs.getFloat("lon", LONGITUDE);
  boardId = strlen(ID_CARTE) ? String(ID_CARTE) : nvs.getString("id", "pm-um6ss");
  mqttBase = "um6ss/pacemaker/" + boardId;

  commandQueue = xQueueCreate(4, sizeof(Command));
  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setCallback(onMqtt);
  mqtt.setBufferSize(2048);
  mqtt.setSocketTimeout(4);
  mqttTcpClient.setTimeout(4);
  if (wifiName.length()) WiFi.begin(wifiName.c_str(), wifiPassword.c_str());
  xTaskCreatePinnedToCore(networkTask, "reseau", 8192, NULL, 1, NULL, 0);
  printNetwork();
}
