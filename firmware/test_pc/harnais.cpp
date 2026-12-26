// Harnais de test sur PC : exécute un programme ESP32 en temps simulé.
// Usage : harnais <duree_ms> [t_ms:commande ...]   (sortie série sur stdout)
// Les impulsions sur GPIO 23 sont écrites "#STIM t_ms" pour vérifier leur durée.
#include "Arduino.h"
#include <cstdlib>
namespace sim {
  uint64_t ticks = 0; int pins[40] = {0}; int dac[40] = {0};
  void (*isr)() = nullptr; uint32_t periodeAlarme = 0;
  std::deque<std::pair<uint32_t, std::string>> entrees;
  void (*surSortie)(int, int) = nullptr;
}
FauxSerial Serial;

#include SKETCH

static uint64_t debutImpulsion = 0;
static void trace(int pin, int v) {
  if (pin == 23 && v == 1) debutImpulsion = sim::ticks;
  if (pin == 21) printf("#ALARME %s a %.1f ms\n", v ? "ON" : "OFF", sim::ticks / 10.0);
  if (pin == 23 && v == 0) printf("#STIM %.1f ms, duree %.1f ms\n", debutImpulsion / 10.0, (sim::ticks - debutImpulsion) / 10.0);
}

int main(int argc, char **argv) {
  uint32_t duree = argc > 1 ? atoi(argv[1]) : 10000;
  for (int i = 2; i < argc; i++) {
    std::string a(argv[i]); size_t c = a.find(':');
    sim::entrees.push_back({(uint32_t)atoi(a.substr(0, c).c_str()), a.substr(c + 1)});
  }
  sim::surSortie = trace;
  setup();
  if (sim::periodeAlarme != 100) { printf("#ERREUR alarme timer = %u us (100 attendu)\n", sim::periodeAlarme); return 1; }
  for (uint64_t n = 0; n < (uint64_t)duree * 10; n++) {
    sim::ticks++;
    if (sim::isr) sim::isr();
    loop();
  }
  return 0;
}
