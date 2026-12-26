"""Builds public/assets/traces.js: what the firmware does with four hearts.

Runs firmware/etapes/etape3_vvi on the PC (see firmware/test_pc, needs g++) and keeps
six seconds of its output: the signal it reads and the beats it senses (S) or paces (P).

Usage: python firmware/demo/build_traces.py
"""
import json
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TESTS = ROOT / "firmware" / "test_pc"
HEARTS = {"healthy": ["0:coeur 75"], "missed": ["0:mode_coeur bloc"], "slow": ["0:coeur 40"], "silent": ["0:mode_coeur asystolie"]}
START, LENGTH = 4000, 6000

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "vvi"
    subprocess.run(["g++", "-std=c++17", "-O2", "-w", "-I.", "-x", "c++", '-DSKETCH="../etapes/etape3_vvi/etape3_vvi.ino"',
                    "harnais.cpp", "-o", str(exe)], cwd=TESTS, check=True)
    out = {}
    for name, commands in HEARTS.items():
        text = subprocess.run([str(exe), str(START + LENGTH + 200), "0:traces 1", *commands], capture_output=True, text=True).stdout
        rows = [r.split(",") for r in text.splitlines() if r.count(",") == 2 and r[0].isdigit()]
        rows = [(int(t) - START, int(v), e.strip()) for t, v, e in rows if START <= int(t) <= START + LENGTH]
        out[name] = {"signal": [[t, v] for t, v, _ in rows if t % 8 < 2], "beats": [[t, e] for t, _, e in rows if e in ("S", "P")]}
        print(name, len(out[name]["signal"]), "points,", out[name]["beats"])

(ROOT / "public" / "assets" / "traces.js").write_text("const TRACES=" + json.dumps(out, separators=(",", ":")) + ";\n")
