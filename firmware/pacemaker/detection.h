// Beat detection: a fixed threshold, or one that adapts to how steep each patient's beats are.
// No Arduino calls, so that the same code runs on the board and in the tests on a computer.
#pragma once
#include <stdint.h>

const int SLOPE_SPAN   = 10;   // slope measured over 20 ms (10 samples at 500 Hz)
const int SMOOTHING = 16;   // then smoothed over 32 ms

struct Detector {
  // settings (those of the adaptive threshold were chosen by tests/real_ecg.py on real ECGs)
  bool     adaptive = false;
  int      fixedThreshold   = 2500;  // ADC units, for the fixed threshold
  int      floor    = 100;   // smallest slope accepted (ADC units per 20 ms): below it, it is noise
  int      highPct     = 60;    // threshold right after the refractory period, in % of the usual peak
  int      lowPct      = 20;    // threshold reached after fallMs without a beat
  uint32_t fallMs  = 500;

  // state
  int      x1 = 0;
  int      past[SLOPE_SPAN] = {0}, slopes[SMOOTHING] = {0};
  int      pastIndex = 0, slopeIndex = 0, n = 0;
  int32_t  sum = 0;
  int      slope = 0;           // signal compared with the adaptive threshold
  int      usualPeak = 0, peak = 0;
  int      threshold = 0;           // last threshold used
  bool     measuringPeak = false;

  // One sample every 2 ms. sinceEvent: time since the last sensed or paced beat.
  // Returns true when a beat starts.
  bool sample(int x, uint32_t sinceEvent, uint32_t refractory) {
    bool listening = sinceEvent >= refractory;
    bool beat = adaptive ? senseAdaptive(x, sinceEvent, refractory, listening)
                         : (threshold = fixedThreshold, listening && x1 < fixedThreshold && x >= fixedThreshold);
    x1 = x;
    return beat;
  }

  // Forgets the past signal, before listening again.
  void restart(int x) {
    for (int k = 0; k < SMOOTHING; k++) slopes[k] = 0;
    n = 0; sum = 0; slope = 0; usualPeak = 0; measuringPeak = false; x1 = x;
  }

 private:
  bool senseAdaptive(int x, uint32_t sinceEvent, uint32_t refractory, bool listening) {
    if (n == 0) for (int k = 0; k < SLOPE_SPAN; k++) past[k] = x;   // no false slope at the start
    int d = x - past[pastIndex];
    past[pastIndex] = x; pastIndex = (pastIndex + 1) % SLOPE_SPAN;
    if (d < 0) d = -d;                                              // QRS pointing up or down
    sum += d - slopes[slopeIndex]; slopes[slopeIndex] = d; slopeIndex = (slopeIndex + 1) % SMOOTHING;
    slope = sum / SMOOTHING;
    if (n < SLOPE_SPAN + SMOOTHING) { n++; return false; }

    // The peak of the last sensed beat is measured during the refractory period
    if (measuringPeak) {
      if (slope > peak) peak = slope;
      if (listening) {
        // one very large beat (an ectopic beat) must not hide the next ones
        int p = usualPeak && peak > 2 * usualPeak ? 2 * usualPeak : peak;
        usualPeak = usualPeak ? usualPeak + (p - usualPeak) / 4 : p;
        measuringPeak = false;
      }
    }
    if (!listening) return false;

    uint32_t dt = sinceEvent - refractory;
    int pct = dt >= fallMs ? lowPct : highPct - (int)((highPct - lowPct) * dt / fallMs);
    threshold = usualPeak * pct / 100;
    if (threshold < floor) threshold = floor;
    if (slope < threshold) return false;
    measuringPeak = true; peak = slope;
    return true;
  }
};
