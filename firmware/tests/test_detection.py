"""Fixed and adaptive threshold on simulated hearts. Usage: python firmware/tests/test_detection.py (g++ and NumPy)."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

import real_ecg as R

HERE = Path(__file__).resolve().parent
R.build("-Wall", "-Wextra", "-Werror")

source = (HERE.parent / "pacemaker" / "pacemaker.ino").read_text(encoding="utf-8")
wave = np.array([int(v) for v in re.search(r"EcgWaveForm\[\] = \{(.*?)\}", source, re.S)[1].split(",")], float)


def heart(bpm=75, duration=30, amplitude=lambda i: 1.0, noise=0, t_wave=1.0, sign=1):
    """ECG at 500 Hz and QRS times (ms), with the board's waveform stretched over 700 ms."""
    rng, x, qrs = np.random.default_rng(1), np.zeros(duration * 500), []
    shape = np.interp(np.linspace(0, 349, 350), np.arange(350), wave) - 48
    shape[160:] *= t_wave                                 # T wave after sample 160
    for i, t in enumerate(np.arange(0.5, duration - 1, 60 / bpm)):
        k = int(t * 500)
        x[k:k + 350] += shape * amplitude(i)
        qrs.append((k + int(np.argmax(wave))) * 2)
    adc = 2048 + sign * x * 7 + rng.normal(0, noise, len(x))
    return np.clip(adc, 0, 4095).astype("<u2").tobytes(), np.array(qrs, float)


def count(method, ecg, qrs):
    det = np.array(subprocess.run([str(R.EXE), *method], input=ecg, capture_output=True, check=True).stdout.split(), float)
    qrs, det = qrs[qrs > 2000], det[det > 2000]          # 2 s to learn the height of the beats
    found = R.match(qrs, det)
    return len(qrs) - found, len(det) - found            # missed, false


ok = True


def check(name, passed, detail):
    global ok
    ok &= bool(passed)
    print(("OK    " if passed else "FAIL  ") + name + ": " + detail)


CASES = {
    "normal heart": dict(),
    "fast heart, 150 bpm": dict(bpm=150, duration=20),
    "slow heart, 35 bpm": dict(bpm=35),
    "beats 5 times smaller": dict(amplitude=lambda i: 0.2),
    "beats that shrink by half in 10 beats": dict(amplitude=lambda i: max(0.5, 1 - i / 20)),
    "QRS pointing down": dict(sign=-1),
    "T wave twice as large": dict(t_wave=2.0),
    "noise": dict(noise=25),
}
for name, settings in CASES.items():
    ecg, qrs = heart(**settings)
    fixed, adaptive = count(["fixed", "2500"], ecg, qrs), count(["adaptive"], ecg, qrs)
    check(name, adaptive == (0, 0), f"adaptive {adaptive[0]} missed, {adaptive[1]} false; fixed {fixed[0]} missed, {fixed[1]} false")

# Without beats, noise must never pass for a heart: pacing would be blocked.
ecg, _ = heart(duration=30, amplitude=lambda i: 0, noise=25)
check("silent heart with noise", count(["adaptive"], ecg, np.array([]))[1] == 0, "no false detection")

# The full firmware, on a patient with small beats and then on a silent heart
EXE = R.BUILD / "pacemaker.exe"
r = subprocess.run(["g++", "-std=c++17", "-O2", "-w", "-I.", "-Ifake", "-x", "c++", '-DSKETCH="../pacemaker/pacemaker.ino"',
                    "harness.cpp", "-o", str(EXE)], cwd=HERE, capture_output=True, text=True)
if r.returncode:
    sys.exit(r.stderr)


def pulses(ecg, *commands):
    with tempfile.TemporaryDirectory() as d:
        Path(d, "ecg").write_bytes(ecg)
        out = subprocess.run([str(EXE), "20000", "0:traces 1", *commands], env={**os.environ, "ECG": str(Path(d, "ecg"))},
                             capture_output=True, text=True, check=True).stdout
    return sum(l.endswith(",P") and int(l.split(",")[0]) > 2000 for l in out.splitlines())


ecg, _ = heart(amplitude=lambda i: 0.2, noise=10)
a, f = pulses(ecg), pulses(ecg, "0:seuil_auto 0")
check("board, small beats at 75 bpm", a == 0 and f > 10, f"adaptive {a} pulses that were not needed; fixed {f}")
ecg, _ = heart(amplitude=lambda i: 0, noise=25)
a = pulses(ecg)
check("board, silent heart with noise", a == 18, f"{a} pulses in 18 s at 60 bpm")

# Reading WFDB files: a recording written here, then read back
with tempfile.TemporaryDirectory() as d:
    v = np.array([1, -1, 2047, -2048, 1024, 900])
    u = v & 4095
    triples = b"".join(bytes([a & 255, a >> 8, 0]) for a in u)
    Path(d, "1.dat").write_bytes(triples)
    Path(d, "1.hea").write_text("1 2 360 6\n1.dat 212 200 11 1024 0 0 0 MLII\n1.dat 212 200 11 1024 0 0 0 V5\n")
    x, gain = R.read_signal(Path(d, "1"))
    check("format 212", list(x + 1024) == list(v) and gain == 200, f"{(x + 1024).astype(int).tolist()}")
    words = [(1 << 10) | 100, 59 << 10, 1, 5, (5 << 10) | 20, (63 << 10) | 3, 0x4141, 0x41, (28 << 10) | 7, 0]
    np.array(words, "<u2").tofile(Path(d, "1.atr"))
    a = R.read_annotations(Path(d, "1"))
    check("annotations", a == [(100, 1), (100 + 65541 + 20, 5), (65668, 28)], f"{a}")

print("\nALL TESTS PASS" if ok else "\nAT LEAST ONE TEST FAILS")
sys.exit(0 if ok else 1)
