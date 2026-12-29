// Le reste de la carte pour exécuter pacemaker.ino sur PC : FreeRTOS, watchdog, mémoire et réseau.
// La tâche d'acquisition est une coroutine réveillée par l'interruption ; le réseau ne répond jamais.
#pragma once
#include "../Arduino.h"
#include <ucontext.h>

// ---- FreeRTOS ----
typedef int BaseType_t; typedef void *TaskHandle_t; typedef void *QueueHandle_t;
#define pdFALSE 0
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define HEX 16
#define PROGMEM
#define portYIELD_FROM_ISR() ((void)0)
namespace sim {
  inline ucontext_t carte, acq;
  inline char pile[1 << 20];
  inline uint32_t reveils = 0;
  inline void reveillerAcq() { if (reveils) swapcontext(&carte, &acq); }
}
inline void xTaskCreatePinnedToCore(void (*f)(void *), const char *nom, int, void *, int, TaskHandle_t *h, int) {
  if (strcmp(nom, "acq")) return;                       // la tâche réseau ne tourne pas
  getcontext(&sim::acq);
  sim::acq.uc_stack.ss_sp = sim::pile; sim::acq.uc_stack.ss_size = sizeof sim::pile; sim::acq.uc_link = &sim::carte;
  makecontext(&sim::acq, (void (*)())f, 1, nullptr);
  *h = sim::pile;
  sim::apresIsr = sim::reveillerAcq;
}
inline void vTaskNotifyGiveFromISR(TaskHandle_t, BaseType_t *) { sim::reveils++; }
inline uint32_t ulTaskNotifyTake(int, int) {
  while (!sim::reveils) swapcontext(&sim::acq, &sim::carte);
  uint32_t n = sim::reveils; sim::reveils = 0; return n;
}
inline void vTaskSuspend(TaskHandle_t) {}
inline void vTaskDelay(int) {}
inline QueueHandle_t xQueueCreate(int, int) { return nullptr; }
inline void xQueueSend(QueueHandle_t, void *, int) {}
inline int xQueueReceive(QueueHandle_t, void *, int) { return 0; }

// ---- Watchdog et démarrage ----
struct esp_task_wdt_config_t { uint32_t timeout_ms, idle_core_mask; bool trigger_panic; };
inline void esp_task_wdt_add(void *) {}
inline void esp_task_wdt_reset() {}
inline void esp_task_wdt_reconfigure(esp_task_wdt_config_t *) {}
enum esp_reset_reason_t { ESP_RST_POWERON, ESP_RST_TASK_WDT, ESP_RST_INT_WDT, ESP_RST_WDT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_BROWNOUT };
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }
inline uint32_t esp_random() { return 4; }
inline int analogReadMilliVolts(int) { return 1950; }

// ---- Mémoire : vide à chaque démarrage ----
struct Preferences {
  void begin(const char *, bool) {}
  uint32_t getUInt(const char *, uint32_t d) { return d; }
  float getFloat(const char *, float d) { return d; }
  String getString(const char *, const char *d) { return d; }
  size_t getBytesLength(const char *) { return 0; }
  void getBytes(const char *, void *, size_t) {}
  void putUInt(const char *, uint32_t) {}
  void putFloat(const char *, float) {}
  void putString(const char *, const String &) {}
  void putBytes(const char *, const void *, size_t) {}
};

// ---- Réseau : jamais connecté ----
enum { WIFI_AP_STA, WL_CONNECTED, WL_DISCONNECTED };
struct IP { String toString() const { return "0.0.0.0"; } };
struct FauxWiFi {
  void mode(int) {}
  void softAP(const char *, const char *) {}
  IP softAPIP() { return {}; }
  IP localIP() { return {}; }
  int status() { return WL_DISCONNECTED; }
  int RSSI() { return 0; }
  void begin(const char *, const char *) {}
  void disconnect(bool, bool) {}
};
inline FauxWiFi WiFi;
struct WiFiClient { void setTimeout(int) {} };
enum { HTTP_GET, HTTP_POST };
struct WebServer {
  WebServer(int) {}
  void on(const char *, int, void (*)()) {}
  void onNotFound(void (*)()) {}
  void begin() {}
  void handleClient() {}
  void send(int, const char *, const String &) {}
  void send_P(int, const char *, const char *) {}
  int args() { return 0; }
  String argName(int) { return ""; }
  String arg(int) { return ""; }
};
struct HTTPClient {
  void setConnectTimeout(int) {}
  void setTimeout(int) {}
  void begin(const char *) {}
  int GET() { return -1; }
  String getString() { return ""; }
  void end() {}
};
struct PubSubClient {
  PubSubClient(WiFiClient &) {}
  void setServer(const char *, int) {}
  void setCallback(void (*)(char *, byte *, unsigned)) {}
  void setBufferSize(int) {}
  void setSocketTimeout(int) {}
  void disconnect() {}
  bool connected() { return false; }
  bool connect(const char *, const char *, const char *, const char *, int, bool, const char *) { return false; }
  void publish(const char *, const char *, bool = false) {}
  void subscribe(const char *) {}
  void loop() {}
};
