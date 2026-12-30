"""Builds steps 1 to 3 and the full firmware for the computer (fake Arduino) and runs every test.

Usage: python firmware/tests/run_tests.py     (needs g++ in the PATH)
"""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BUILD = HERE / "build"
STEPS = ["step1_timer_pulse", "step2_sensing", "step3_vvi"]
PROGRAMS = {s: f"steps/{s}/{s}.ino" for s in STEPS} | {"pacemaker": "pacemaker/pacemaker.ino"}


def exe(name):
    return BUILD / (name + ".exe")


BUILD.mkdir(exist_ok=True)
for name, sketch in PROGRAMS.items():
    r = subprocess.run(["g++", "-std=c++17", "-O2", "-w", "-I.", "-Ifake", "-x", "c++",
                        f'-DSKETCH="../{sketch}"', "harness.cpp", "-o", str(exe(name))],
                       cwd=HERE, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"FAIL  build of {name}:\n{r.stderr[:2000]}")
print("OK    build of the 3 steps and the full firmware")

ok = True


def check(name, passed, detail):
    global ok
    ok &= passed
    print(("OK    " if passed else "FAIL  ") + name + ": " + detail)


# Step 1: one 1 ms pulse per second
out = subprocess.run([str(exe(STEPS[0])), "5000"], capture_output=True, text=True).stdout
pulses = [l for l in out.splitlines() if l.startswith("#PACE")]
check("step 1: a 1 ms pulse every 1000 ms", len(pulses) == 4 and all("length 1.0 ms" in l for l in pulses),
      f"{len(pulses)} pulses in 5 s, {pulses[0] if pulses else '-'}")

# Step 2: estimated rate for several hearts
for bpm in (40, 60, 75, 100):
    out = subprocess.run([str(exe(STEPS[1])), "9000", f"0:coeur {bpm}"], capture_output=True, text=True).stdout
    beats = [int(l.split(",")[0]) for l in out.splitlines() if l.strip().endswith(",S")]
    rr = [b - a for a, b in zip(beats[1:], beats[2:])]
    rate = 60000 * len(rr) / sum(rr) if rr else 0
    check(f"step 2: {bpm} bpm heart sensed", abs(rate - bpm) / bpm < 0.02, f"estimated {rate:.1f} bpm, RR {sorted(set(rr))} ms")

# Step 3 and the full firmware: VVI scenarios
for title, command in {"Step 3": [exe(STEPS[2])],
                       "Full firmware, adaptive threshold": [exe("pacemaker"), "seuil_auto 1"],
                       "Full firmware, fixed threshold": [exe("pacemaker"), "seuil_auto 0"]}.items():
    r = subprocess.run([sys.executable, str(HERE / "check_vvi.py"), *map(str, command)], capture_output=True, text=True)
    print(f"\n{title}\n{r.stdout}{r.stderr}", end="")
    ok &= r.returncode == 0
print("\nALL TESTS PASS" if ok else "\nAT LEAST ONE TEST FAILS")
sys.exit(0 if ok else 1)
