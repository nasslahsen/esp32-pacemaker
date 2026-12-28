// Fait passer un ECG dans la détection de la carte. Entrée : entiers 16 bits à 500 Hz (0 à 4095).
// Usage : detecter fixe <seuil> | auto [plancher haut% bas% descente_ms]   -> un temps en ms par battement
#include "../pacemaker/detection.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
int main(int argc, char **argv) {
  Detecteur d;
  if (argc < 2) return 2;
  d.automatique = !strcmp(argv[1], "auto");
  if (!d.automatique && argc > 2) d.seuilFixe = atoi(argv[2]);
  if (d.automatique && argc > 5) { d.plancher = atoi(argv[2]); d.hautPct = atoi(argv[3]); d.basPct = atoi(argv[4]); d.descenteMs = atoi(argv[5]); }
  uint16_t x; uint32_t t = 0, evt = 0;
  while (fread(&x, 2, 1, stdin) == 1) {
    if (d.echantillon(x, t - evt, 250)) { printf("%u\n", t); evt = t; }
    t += 2;
  }
}
