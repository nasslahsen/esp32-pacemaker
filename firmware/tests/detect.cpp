// Runs an ECG through the board's beat detection. Input: 16-bit integers at 500 Hz (0 to 4095).
// Usage: detect fixed <threshold> | adaptive [floor high% low% fall_ms]   -> one time in ms per beat
#include "../pacemaker/detection.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
int main(int argc, char **argv) {
  Detector d;
  if (argc < 2) return 2;
  d.adaptive = !strcmp(argv[1], "adaptive");
  if (!d.adaptive && argc > 2) d.fixedThreshold = atoi(argv[2]);
  if (d.adaptive && argc > 5) { d.floor = atoi(argv[2]); d.highPct = atoi(argv[3]); d.lowPct = atoi(argv[4]); d.fallMs = atoi(argv[5]); }
  uint16_t x; uint32_t t = 0, event = 0;
  while (fread(&x, 2, 1, stdin) == 1) {
    if (d.sample(x, t - event, 250)) { printf("%u\n", t); event = t; }
    t += 2;
  }
}
