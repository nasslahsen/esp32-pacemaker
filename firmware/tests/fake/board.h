// The rest of the board, to run pacemaker.ino on a computer: FreeRTOS, watchdog, memory and network.
// The acquisition task is a coroutine woken by the interrupt; the network never answers.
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
  inline ucontext_t board, acq;
  inline char stack[1 << 20];
  inline uint32_t wakeups = 0;
  inline void wakeAcq() { if (wakeups) swapcontext(&board, &acq); }
}
inline void xTaskCreatePinnedToCore(void (*f)(void *), const char *name, int, void *, int, TaskHandle_t *h, int) {
  if (strcmp(name, "acq")) return;                       // the network task does not run
  getcontext(&sim::acq);
  sim::acq.uc_stack.ss_sp = sim::stack; sim::acq.uc_stack.ss_size = sizeof sim::stack; sim::acq.uc_link = &sim::board;
  makecontext(&sim::acq, (void (*)())f, 1, nullptr);
  *h = sim::stack;
  sim::afterIsr = sim::wakeAcq;
}
inline void vTaskNotifyGiveFromISR(TaskHandle_t, BaseType_t *) { sim::wakeups++; }
inline uint32_t ulTaskNotifyTake(int, int) {
  while (!sim::wakeups) swapcontext(&sim::acq, &sim::board);
  uint32_t n = sim::wakeups; sim::wakeups = 0; return n;
}
inline void vTaskSuspend(TaskHandle_t) {}
inline void vTaskDelay(int) {}
inline QueueHandle_t xQueueCreate(int, int) { return nullptr; }
inline void xQueueSend(QueueHandle_t, void *, int) {}
inline int xQueueReceive(QueueHandle_t, void *, int) { return 0; }

// ---- Watchdog and start-up ----
struct esp_task_wdt_config_t { uint32_t timeout_ms, idle_core_mask; bool trigger_panic; };
inline void esp_task_wdt_add(void *) {}
inline void esp_task_wdt_reset() {}
inline void esp_task_wdt_reconfigure(esp_task_wdt_config_t *) {}
enum esp_reset_reason_t { ESP_RST_POWERON, ESP_RST_TASK_WDT, ESP_RST_INT_WDT, ESP_RST_WDT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_BROWNOUT };
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }
inline uint32_t esp_random() { return 4; }
inline int analogReadMilliVolts(int) { return 1950; }

// ---- Memory: empty at every start ----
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

// ---- Network: never connected ----
enum { WIFI_AP_STA, WL_CONNECTED, WL_DISCONNECTED };
struct IP { String toString() const { return "0.0.0.0"; } };
struct FakeWiFi {
  void mode(int) {}
  void softAP(const char *, const char *) {}
  IP softAPIP() { return {}; }
  IP localIP() { return {}; }
  int status() { return WL_DISCONNECTED; }
  int RSSI() { return 0; }
  void begin(const char *, const char *) {}
  void disconnect(bool, bool) {}
};
inline FakeWiFi WiFi;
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
