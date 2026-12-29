"""Compile les étapes 1 à 3 et le programme complet pour le PC (faux Arduino) et lance tous les tests.

Usage : python lancer_tests.py     (il faut g++ dans le PATH)
"""
import subprocess
import sys
from pathlib import Path

ICI = Path(__file__).resolve().parent
ETAPES = ["etape1_impulsion_timer", "etape2_detection_ecg", "etape3_vvi"]
PROGRAMMES = {e: f"etapes/{e}/{e}.ino" for e in ETAPES} | {"pacemaker": "pacemaker/pacemaker.ino"}
exe = lambda e: ICI / (e + ".exe")

for e, sketch in PROGRAMMES.items():
    r = subprocess.run(["g++", "-std=c++17", "-O2", "-w", "-I.", "-Ifaux", "-x", "c++",
                        f'-DSKETCH="../{sketch}"', "harnais.cpp", "-o", str(exe(e))],
                       cwd=ICI, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"ECHEC compilation {e} :\n{r.stderr[:2000]}")
print("compilation des 3 etapes et du programme complet : OK")

ok = True
def verifier(nom, cond, detail):
    global ok
    ok &= cond
    print(("OK    " if cond else "ECHEC ") + nom + " : " + detail)

# Étape 1 : une impulsion de 1 ms par seconde
out = subprocess.run([str(exe(ETAPES[0])), "5000"], capture_output=True, text=True).stdout
stim = [l for l in out.splitlines() if l.startswith("#STIM")]
verifier("etape 1 : impulsion 1 ms toutes les 1000 ms", len(stim) == 4 and all("duree 1.0 ms" in l for l in stim),
         f"{len(stim)} impulsions en 5 s, {stim[0] if stim else '-'}")

# Étape 2 : fréquence estimée pour plusieurs rythmes
for bpm in (40, 60, 75, 100):
    out = subprocess.run([str(exe(ETAPES[1])), "9000", f"0:coeur {bpm}"], capture_output=True, text=True).stdout
    ev = [int(l.split(",")[0]) for l in out.splitlines() if l.strip().endswith(",S")]
    rr = [b - a for a, b in zip(ev[1:], ev[2:])]
    fc = 60000 * len(rr) / sum(rr) if rr else 0
    verifier(f"etape 2 : coeur {bpm} bpm detecte", abs(fc - bpm) / bpm < 0.02, f"FC estimee {fc:.1f} bpm, RR {sorted(set(rr))} ms")

# Étape 3 et programme complet : scénarios VVI
for titre, commande in {"etape 3": [exe(ETAPES[2])],
                        "programme complet, seuil adaptatif": [exe("pacemaker"), "seuil_auto 1"],
                        "programme complet, seuil fixe": [exe("pacemaker"), "seuil_auto 0"]}.items():
    r = subprocess.run([sys.executable, str(ICI / "verifier_vvi.py"), *map(str, commande)], capture_output=True, text=True)
    print(f"\n{titre}\n{r.stdout}{r.stderr}", end="")
    ok &= r.returncode == 0
print("\nTOUS LES TESTS PASSENT" if ok else "\nAU MOINS UN TEST ECHOUE")
sys.exit(0 if ok else 1)
