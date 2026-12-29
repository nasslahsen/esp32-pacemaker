"""Seuil fixe et seuil adaptatif sur des coeurs simulés. Usage : python test_detection.py (g++ et numpy)."""
import re
import subprocess
import sys
from pathlib import Path

import numpy as np

import ecg_reels as R

ICI = Path(__file__).resolve().parent
r = subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "detecter.cpp", "-o", str(R.EXE)], cwd=ICI, capture_output=True, text=True)
if r.returncode:
    sys.exit(r.stderr)

source = (ICI.parent / "pacemaker" / "pacemaker.ino").read_text(encoding="utf-8")
onde = np.array([int(v) for v in re.search(r"EcgWaveForm\[\] = \{(.*?)\}", source, re.S)[1].split(",")], float)


def coeur(bpm=75, duree=30, amplitude=lambda i: 1.0, bruit=0, t_onde=1.0, sens=1):
    """ECG à 500 Hz et temps des QRS (ms), avec la forme d'onde de la carte étirée sur 700 ms."""
    rng, x, qrs = np.random.default_rng(1), np.zeros(duree * 500), []
    forme = np.interp(np.linspace(0, 349, 350), np.arange(350), onde) - 48
    forme[160:] *= t_onde                                 # onde T après l'échantillon 160
    for i, t in enumerate(np.arange(0.5, duree - 1, 60 / bpm)):
        k = int(t * 500)
        x[k:k + 350] += forme * amplitude(i)
        qrs.append((k + int(np.argmax(onde))) * 2)
    adc = 2048 + sens * x * 7 + rng.normal(0, bruit, len(x))
    return np.clip(adc, 0, 4095).astype("<u2").tobytes(), np.array(qrs, float)


def compter(methode, ecg, qrs):
    det = np.array(subprocess.run([str(R.EXE), *methode], input=ecg, capture_output=True, check=True).stdout.split(), float)
    qrs, det = qrs[qrs > 2000], det[det > 2000]          # 2 s pour apprendre l'amplitude
    v = R.apparier(qrs, det)
    return len(qrs) - v, len(det) - v                    # manqués, en trop


ok = True
def verifier(nom, cond, detail):
    global ok
    ok &= bool(cond)
    print(("OK    " if cond else "ECHEC ") + nom + " : " + detail)


CAS = {
    "coeur normal": dict(),
    "coeur rapide, 150 bpm": dict(bpm=150, duree=20),
    "coeur lent, 35 bpm": dict(bpm=35),
    "battements 5 fois plus petits": dict(amplitude=lambda i: 0.2),
    "amplitude qui baisse de moitie en 10 battements": dict(amplitude=lambda i: max(0.5, 1 - i / 20)),
    "QRS vers le bas": dict(sens=-1),
    "onde T 2 fois plus grande": dict(t_onde=2.0),
    "bruit": dict(bruit=25),
}
for nom, reglage in CAS.items():
    ecg, qrs = coeur(**reglage)
    fixe, auto = compter(["fixe", "2500"], ecg, qrs), compter(["auto"], ecg, qrs)
    verifier(nom, auto == (0, 0), f"adaptatif {auto[0]} manques, {auto[1]} en trop ; fixe {fixe[0]} manques, {fixe[1]} en trop")

# Sans battement, le bruit ne doit jamais passer pour un coeur : la stimulation serait bloquée.
ecg, _ = coeur(duree=30, amplitude=lambda i: 0, bruit=25)
verifier("coeur silencieux avec du bruit", compter(["auto"], ecg, np.array([]))[1] == 0, "aucune fausse detection")

# Le programme complet, sur un patient aux petits battements puis sur un coeur silencieux
import os, tempfile
EXE = ICI / "pacemaker.exe"
r = subprocess.run(["g++", "-std=c++17", "-O2", "-w", "-I.", "-Ifaux", "-x", "c++", '-DSKETCH="../pacemaker/pacemaker.ino"',
                    "harnais.cpp", "-o", str(EXE)], cwd=ICI, capture_output=True, text=True)
if r.returncode:
    sys.exit(r.stderr)


def stimulations(ecg, *commandes):
    with tempfile.TemporaryDirectory() as d:
        Path(d, "ecg").write_bytes(ecg)
        s = subprocess.run([str(EXE), "20000", "0:traces 1", *commandes], env={**os.environ, "ECG": str(Path(d, "ecg"))},
                           capture_output=True, text=True, check=True).stdout
    return sum(l.endswith(",P") and int(l.split(",")[0]) > 2000 for l in s.splitlines())


ecg, _ = coeur(amplitude=lambda i: 0.2, bruit=10)
a, f = stimulations(ecg), stimulations(ecg, "0:seuil_auto 0")
verifier("carte, petits battements a 75 bpm", a == 0 and f > 10, f"adaptatif {a} stimulations inutiles ; fixe {f}")
ecg, _ = coeur(amplitude=lambda i: 0, bruit=25)
a = stimulations(ecg)
verifier("carte, coeur silencieux avec du bruit", a == 18, f"{a} stimulations en 18 s a 60 bpm")

# Lecture des fichiers WFDB : un enregistrement écrit ici puis relu
with tempfile.TemporaryDirectory() as d:
    v = np.array([1, -1, 2047, -2048, 1024, 900])
    u = v & 4095
    trois = b"".join(bytes([a & 255, a >> 8, 0]) for a in u)
    Path(d, "1.dat").write_bytes(trois)
    Path(d, "1.hea").write_text("1 2 360 6\n1.dat 212 200 11 1024 0 0 0 MLII\n1.dat 212 200 11 1024 0 0 0 V5\n")
    x, gain = R.lire_signal(Path(d, "1"))
    verifier("format 212", list(x + 1024) == list(v) and gain == 200, f"{(x + 1024).astype(int).tolist()}")
    mots = [(1 << 10) | 100, 59 << 10, 1, 5, (5 << 10) | 20, (63 << 10) | 3, 0x4141, 0x41, (28 << 10) | 7, 0]
    np.array(mots, "<u2").tofile(Path(d, "1.atr"))
    a = R.lire_annotations(Path(d, "1"))
    verifier("annotations", a == [(100, 1), (100 + 65541 + 20, 5), (65668, 28)], f"{a}")

print("\nTOUS LES TESTS PASSENT" if ok else "\nAU MOINS UN TEST ECHOUE")
sys.exit(0 if ok else 1)
