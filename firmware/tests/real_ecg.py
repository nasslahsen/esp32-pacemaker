"""Compares the fixed and the adaptive threshold on real ECGs (MIT-BIH Arrhythmia Database).

Usage: python firmware/tests/real_ecg.py <database folder>      (needs g++ and NumPy)

Rules written before seeing any result:
- the first lead of each recording, with +/-5 mV over the 4096 levels of the ADC;
- a beat is found if the detection is within 150 ms of the cardiologists' mark;
- the first 5 minutes and ventricular flutter (207) do not count (ANSI/AAMI EC57 standard);
- the floor stays at 60 or more: below it, the noise of a silent heart would block pacing;
- the settings of BOTH methods are chosen on group 1, and the result is given on group 2
  (split of de Chazal et al., 2004); the 4 patients who already had a pacemaker are given apart.
"""
import itertools
import json
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
BUILD = HERE / "build"
EXE = BUILD / "detect.exe"
GROUP1 = [101, 106, 108, 109, 112, 114, 115, 116, 118, 119, 122, 124, 201, 203, 205, 207, 208, 209, 215, 220, 223, 230]
GROUP2 = [100, 103, 105, 111, 113, 117, 121, 123, 200, 202, 210, 212, 213, 214, 219, 221, 222, 228, 231, 232, 233, 234]
PACED = [102, 104, 107, 217]
BEATS = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 25, 30, 34, 35, 38, 41}   # WFDB codes
FS, START_S, TOLERANCE_MS = 360, 300, 150


def read_signal(base):
    """First lead of a file in format 212 (two 12-bit samples in three bytes)."""
    header = Path(f"{base}.hea").read_text().split("\n")
    fields = header[1].split()
    assert fields[1].split("x")[0] == "212" and header[0].split()[1] == "2", f"{base}: unexpected format"
    gain, zero = float(fields[2].split("(")[0].split("/")[0]), int(fields[4])
    b = np.fromfile(f"{base}.dat", np.uint8)
    b = b[: len(b) // 3 * 3].reshape(-1, 3).astype(np.int32)
    x = b[:, 0] | ((b[:, 1] & 15) << 8)
    return np.where(x > 2047, x - 4096, x).astype(float) - zero, gain


def read_annotations(base):
    """Times (in samples) and codes of an .atr file in MIT format."""
    words = np.fromfile(f"{base}.atr", "<u2").tolist()
    t, i, marks = 0, 0, []
    while i < len(words):
        code, step = words[i] >> 10, words[i] & 1023
        i += 1
        if code == 0 and step == 0:
            break
        if code == 59:                                   # SKIP: 32-bit step
            v = (words[i] << 16) | words[i + 1]
            t += v - (1 << 32) if v >> 31 else v
            i += 2
        elif code == 63:                                 # AUX: text
            i += (step + 1) // 2
        elif code < 60:                                  # 60 to 62: NUM, SUB, CHN
            t += step
            marks.append((t, code))
    return marks


def load(folder, number):
    base = Path(folder) / str(number)
    x, gain = read_signal(base)
    t500 = np.arange(0, len(x) / FS, 1 / 500)
    adc = np.clip(2048 + np.interp(t500, np.arange(len(x)) / FS, x / gain) * 4095 / 10, 0, 4095)
    marks = read_annotations(base)
    flutter, start = [], None
    for t, c in marks:                                   # 32 and 33: start and end of flutter
        if c == 32:
            start = t
        elif c == 33 and start is not None:
            flutter.append((start * 1000 / FS, t * 1000 / FS))
            start = None
    ref = np.array([t * 1000 / FS for t, c in marks if c in BEATS])
    return dict(number=number, adc=adc.astype("<u2").tobytes(), ref=ref, flutter=flutter)


def match(ref, det):
    """Number of (reference, detection) pairs within 150 ms, each used only once."""
    i = j = found = 0
    while i < len(ref) and j < len(det):
        gap = det[j] - ref[i]
        if abs(gap) <= TOLERANCE_MS:
            found += 1
            i += 1
            j += 1
        elif gap < 0:
            j += 1
        else:
            i += 1
    return found


def score(rec, method):
    r = subprocess.run([str(EXE), *map(str, method)], input=rec["adc"], capture_output=True, check=True)
    det = np.array(r.stdout.split(), float)
    keep = [lambda v: v >= START_S * 1000] + [lambda v, a=a, b=b: (v < a) | (v > b) for a, b in rec["flutter"]]
    ref = rec["ref"]
    for k in keep:
        ref, det = ref[k(ref)], det[k(det)]
    found = match(ref, det)
    return np.array([found, len(ref) - found, len(det) - found])     # found, missed, false


def summary(counts):
    found, missed, false = (int(k) for k in counts)
    return dict(beats=found + missed, found=found, missed=missed, false=false,
                sensitivity=round(100 * found / (found + missed), 2),
                positive_predictive_value=round(100 * found / (found + false), 2) if found + false else 0.0)


def build(*flags):
    BUILD.mkdir(exist_ok=True)
    r = subprocess.run(["g++", "-std=c++17", "-O2", *flags, "detect.cpp", "-o", str(EXE)], cwd=HERE, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr)


def main(folder):
    build()
    recs = {n: load(folder, n) for n in GROUP1 + GROUP2 + PACED}
    fixed = [("fixed", t) for t in range(2100, 2901, 50)]
    adaptive = [("adaptive", f, h, l, d) for f, h, l, d in itertools.product((60, 80, 100), (50, 60, 70), (20, 30, 40), (500, 800))]
    with ThreadPoolExecutor(4) as pool:
        def total(method, numbers):
            return sum(pool.map(lambda n: score(recs[n], method), numbers))

        # fewest errors (missed + false) on group 1
        best = {name: min(options, key=lambda m: total(m, GROUP1)[1:].sum()) for name, options in (("fixed", fixed), ("adaptive", adaptive))}
        methods = {"fixed, as before": ("fixed", 2500), "fixed, best setting": best["fixed"], "adaptive": best["adaptive"]}
        results = {}
        for name, m in methods.items():
            results[name] = dict(settings=list(m), group1=summary(total(m, GROUP1)), group2=summary(total(m, GROUP2)),
                                 paced_patients=summary(total(m, PACED)),
                                 per_patient={n: summary(score(recs[n], m)) for n in GROUP2})
    for name, s in results.items():
        for g in ("group1", "group2", "paced_patients"):
            print(f"{name:20s} {g:15s} {s[g]}")
    (HERE / "real_ecg.json").write_text(json.dumps(results, indent=1) + "\n")


if __name__ == "__main__":
    main(sys.argv[1])
