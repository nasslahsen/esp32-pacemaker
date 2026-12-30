// Fake Arduino, to run the ESP32 programs on a computer (tests without a board).
// Time is simulated: one tick = 100 us, and the harness calls the timer interrupt.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <string>
#include <deque>
#include <utility>
#include <vector>
#include <cstdlib>
#include <algorithm>
using std::min;

typedef uint8_t byte;
#define IRAM_ATTR
#define F(x) x
#define OUTPUT 1
#define INPUT 0
#define HIGH 1
#define LOW 0
#define ADC_11db 3

struct portMUX_TYPE { int x; };
#define portMUX_INITIALIZER_UNLOCKED {0}
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
#define portENTER_CRITICAL_ISR(m) ((void)(m))
#define portEXIT_CRITICAL_ISR(m) ((void)(m))

// --- Simulated state, read by the harness ---
namespace sim {
  extern uint64_t ticks;                 // 100 us ticks
  extern int pins[40];                   // output levels
  extern int dac[40];                    // last DAC value
  extern void (*isr)();
  extern uint32_t alarmPeriod;         // in 1 us ticks
  extern std::deque<std::pair<uint32_t, std::string>> inputs;   // commands (t_ms, text)
  extern void (*onOutput)(int pin, int v);
  extern void (*afterIsr)();             // lets the task woken by the interrupt run
  extern std::vector<uint16_t> ecg;      // recorded ECG at 500 Hz, read instead of the simulated heart
}

inline uint32_t millis() { return (uint32_t)(sim::ticks / 10); }
inline void delay(uint32_t) {}
inline void pinMode(int, int) {}
inline void digitalWrite(int p, int v) { if (sim::pins[p] != v && sim::onOutput) sim::onOutput(p, v); sim::pins[p] = v; }
inline int digitalRead(int p) { return sim::pins[p]; }
inline void dacWrite(int p, int v) { sim::dac[p] = v; }
inline void analogReadResolution(int) {}
inline void analogSetPinAttenuation(int, int) {}
// Wire GPIO 25 -> GPIO 34: 8-bit DAC over 0-3.3 V, 12-bit ADC over 0-3.1 V (11 dB attenuation)
inline int analogRead(int p) {
  if (p == 34 && !sim::ecg.empty()) return sim::ecg[std::min<size_t>(sim::ticks / 20, sim::ecg.size() - 1)];
  if (p == 34) { int v = (int)(sim::dac[25] * 3.3 / 255.0 / 3.1 * 4095.0); return v > 4095 ? 4095 : v; }
  return 2048;
}

struct hw_timer_t { int x; };
inline hw_timer_t *timerBegin(uint32_t) { static hw_timer_t t; return &t; }
inline void timerAttachInterrupt(hw_timer_t *, void (*f)()) { sim::isr = f; }
inline void timerAlarm(hw_timer_t *, uint32_t us, bool, uint64_t) { sim::alarmPeriod = us; }

inline bool isDigit(int c) { return c >= '0' && c <= '9'; }

class String {
 public:
  std::string s;
  String() {}
  String(const char *c) : s(c) {}
  String(const std::string &x) : s(x) {}
  void trim() { size_t a = s.find_first_not_of(" \r\n\t"); size_t b = s.find_last_not_of(" \r\n\t");
                s = (a == std::string::npos) ? "" : s.substr(a, b - a + 1); }
  int indexOf(char c) const { size_t i = s.find(c); return i == std::string::npos ? -1 : (int)i; }
  String substring(int a) const { return String(s.substr(a)); }
  String substring(int a, int b) const { return String(s.substr(a, b - a)); }
  int indexOf(char c, int from) const { size_t i = s.find(c, from); return i == std::string::npos ? -1 : (int)i; }
  explicit String(uint32_t v, int base) { char b[16]; snprintf(b, sizeof b, base == 16 ? "%x" : "%u", v); s = b; }
  void toUpperCase() { for (char &c : s) c = toupper(c); }
  void toLowerCase() { for (char &c : s) c = tolower(c); }
  void reserve(unsigned n) { s.reserve(n); }
  float toFloat() const { return atof(s.c_str()); }
  String &operator+=(const String &o) { s += o.s; return *this; }
  String &operator+=(const char *c) { s += c; return *this; }
  String &operator+=(char c) { s += c; return *this; }
  String &operator+=(uint32_t v) { s += std::to_string(v); return *this; }
  String &operator+=(uint16_t v) { s += std::to_string(v); return *this; }
  String &operator+=(int v) { s += std::to_string(v); return *this; }
  friend String operator+(String a, const String &b) { a.s += b.s; return a; }
  bool operator!=(const char *c) const { return s != c; }
  long toInt() const { return atol(s.c_str()); }
  unsigned length() const { return s.size(); }
  char operator[](unsigned i) const { return i < s.size() ? s[i] : 0; }
  const char *c_str() const { return s.c_str(); }
  bool operator==(const char *c) const { return s == c; }
  bool operator==(const String &o) const { return s == o.s; }
};

struct FakeSerial {
  void begin(int) {}
  void setTxBufferSize(int) {}
  void setTimeout(int) {}
  int read() {
    if (!available()) return -1;
    std::string &l = sim::inputs.front().second;
    if (l.empty()) { sim::inputs.pop_front(); return '\n'; }
    char c = l[0]; l.erase(0, 1); return c;
  }
  int availableForWrite() { return 4096; }
  void println(const String &t) { puts(t.c_str()); }
  void print(const String &t) { fputs(t.c_str(), stdout); }
  void print(char c) { putchar(c); }
  int available() { return !sim::inputs.empty() && sim::inputs.front().first <= millis(); }
  String readStringUntil(char) { String r(sim::inputs.front().second); sim::inputs.pop_front(); return r; }
  int printf(const char *f, ...) { va_list a; va_start(a, f); int n = vprintf(f, a); va_end(a); return n; }
  void println(const char *t = "") { puts(t); }
  void print(const char *t) { fputs(t, stdout); }
};
extern FakeSerial Serial;
