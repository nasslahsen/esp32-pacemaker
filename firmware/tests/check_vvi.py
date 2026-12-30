"""Test scenarios for VVI pacing, run on the computer with the harness. Called by run_tests.py.

Usage: python check_vvi.py <program> [command to send at the start ...]
"""
import subprocess
import sys

EXE = sys.argv[1] if len(sys.argv) > 1 else "build/step3_vvi.exe"
SETTINGS = [f"0:{c}" for c in sys.argv[2:]]


def run(duration, *commands):
    out = subprocess.run([EXE, str(duration), "0:traces 1", *SETTINGS, *commands], capture_output=True, text=True).stdout
    events = [(int(l.split(",")[0]), l.strip()[-1]) for l in out.splitlines() if l.strip()[-2:] in (",S", ",P")]
    return out, events


def summary(events, start=0):
    events = [e for e in events if e[0] >= start]
    sensed = sum(1 for e in events if e[1] == "S")
    paced = sum(1 for e in events if e[1] == "P")
    rr = sorted({b[0] - a[0] for a, b in zip(events, events[1:])})
    return sensed, paced, rr


ok = True


def check(name, passed, detail):
    global ok
    ok &= passed
    print(("OK    " if passed else "FAIL  ") + name + ": " + detail)


out, ev = run(12000)                                   # 75 bpm heart, pacing at 60 bpm
s, p, rr = summary(ev, 2000)
check("normal rhythm at 75 bpm, pacing inhibited", p == 0 and s >= 12, f"{s} S, {p} P, RR {rr} ms")

out, ev = run(12000, "0:mode_coeur asystolie")
s, p, rr = summary(ev, 2000)
check("asystole, pacing at 60 bpm", s == 0 and p >= 9 and set(rr) <= {1000}, f"{s} S, {p} P, RR {rr} ms")
check("asystole, pause alarm", "#ALARM ON" in out, "yellow LED on" if "#ALARM ON" in out else "no alarm")
lengths = {l.split("length ")[1] for l in out.splitlines() if l.startswith("#PACE")}
check("pulse length", lengths == {"1.0 ms"}, f"{lengths}")

out, ev = run(15000, "0:coeur 40")                     # bradycardia
s, p, rr = summary(ev, 3000)
check("bradycardia at 40 bpm, paced, RR <= 1000 ms", p >= 9 and max(rr) <= 1002, f"{s} S, {p} P, RR {rr} ms")

out, ev = run(15000, "0:mode_coeur bloc")              # 1 beat in 3 is missing
s, p, rr = summary(ev, 3000)
check("block, own and paced beats, RR <= 1000 ms", s > 0 and p > 0 and max(rr) <= 1002, f"{s} S, {p} P, RR {rr} ms")

out, ev = run(12000, "0:freq 80", "0:mode_coeur asystolie")
s, p, rr = summary(ev, 2000)
check("pacing rate 80, 750 ms interval", set(rr) <= {750}, f"RR {rr} ms")

out, _ = run(500, "0:freq 300", "0:seuil 10", "0:refr 900", "0:mode_coeur xyz", "0:freq 30x", "0:seuil abc", "0:freq 70")
errors, accepted = out.count("# ERROR"), out.count("# OK freq 70")
check("serial commands checked", errors == 6 and accepted == 1, f"{errors} refused, freq 70 accepted: {bool(accepted)}")
sys.exit(0 if ok else 1)
