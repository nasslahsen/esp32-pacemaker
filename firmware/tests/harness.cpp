// Test harness: runs an ESP32 program on a computer, in simulated time.
// Usage: harness <duration_ms> [t_ms:command ...]   (serial output on stdout)
// ECG=<file> plays a recorded ECG (16-bit integers at 500 Hz) instead of the simulated heart.
// Pulses on GPIO 23 are printed as "#PACE t_ms", to check their length.
#include "Arduino.h"
#include <cstdlib>
namespace sim {
  uint64_t ticks = 0; int pins[40] = {0}; int dac[40] = {0};
  void (*isr)() = nullptr; uint32_t alarmPeriod = 0;
  std::deque<std::pair<uint32_t, std::string>> inputs;
  void (*onOutput)(int, int) = nullptr;
  void (*afterIsr)() = nullptr;
  std::vector<uint16_t> ecg;
}
FakeSerial Serial;

#include SKETCH

static uint64_t pulseStart = 0;
static void trace(int pin, int v) {
  if (pin == 23 && v == 1) pulseStart = sim::ticks;
  if (pin == 21) printf("#ALARM %s at %.1f ms\n", v ? "ON" : "OFF", sim::ticks / 10.0);
  if (pin == 23 && v == 0) printf("#PACE %.1f ms, length %.1f ms\n", pulseStart / 10.0, (sim::ticks - pulseStart) / 10.0);
}

int main(int argc, char **argv) {
  uint32_t duration = argc > 1 ? atoi(argv[1]) : 10000;
  for (int i = 2; i < argc; i++) {
    std::string a(argv[i]); size_t c = a.find(':');
    sim::inputs.push_back({(uint32_t)atoi(a.substr(0, c).c_str()), a.substr(c + 1)});
  }
  if (const char *path = getenv("ECG")) {
    FILE *f = fopen(path, "rb"); uint16_t x;
    if (!f) return 2;
    while (fread(&x, 2, 1, f) == 1) sim::ecg.push_back(x);
    fclose(f);
  }
  sim::onOutput = trace;
  setup();
  if (sim::alarmPeriod != 100) { printf("#ERROR timer alarm = %u us (100 expected)\n", sim::alarmPeriod); return 1; }
  for (uint64_t n = 0; n < (uint64_t)duration * 10; n++) {
    sim::ticks++;
    if (sim::isr) sim::isr();
    if (sim::afterIsr) sim::afterIsr();
    loop();
  }
  return 0;
}
