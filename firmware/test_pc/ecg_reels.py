"""Compare le seuil fixe et le seuil adaptatif sur de vrais ECG (MIT-BIH Arrhythmia Database).

Usage : python ecg_reels.py <dossier de la base>      (il faut g++ et numpy)

Règles fixées avant de voir les résultats :
- la première voie de chaque enregistrement, avec +/-5 mV sur les 4096 niveaux de l'ADC ;
- un battement est trouvé si la détection tombe à moins de 150 ms de l'annotation des cardiologues ;
- les 5 premières minutes et la fibrillation ventriculaire (207) ne comptent pas (norme ANSI/AAMI EC57) ;
- le plancher reste à 60 ou plus : au-dessous, le bruit d'un coeur silencieux bloquerait la stimulation ;
- les réglages des DEUX méthodes sont choisis sur le groupe 1, le résultat est donné sur le groupe 2
  (partage de Chazal et al., 2004) ; les 4 patients déjà stimulés sont donnés à part.
"""
import itertools
import json
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

ICI = Path(__file__).resolve().parent
EXE = ICI / "detecter.exe"
GROUPE1 = [101, 106, 108, 109, 112, 114, 115, 116, 118, 119, 122, 124, 201, 203, 205, 207, 208, 209, 215, 220, 223, 230]
GROUPE2 = [100, 103, 105, 111, 113, 117, 121, 123, 200, 202, 210, 212, 213, 214, 219, 221, 222, 228, 231, 232, 233, 234]
STIMULES = [102, 104, 107, 217]
BATTEMENTS = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 25, 30, 34, 35, 38, 41}   # codes WFDB
FS, DEBUT_S, TOLERANCE_MS = 360, 300, 150


def lire_signal(base):
    """Première voie d'un fichier au format 212 (deux échantillons de 12 bits dans trois octets)."""
    entete = Path(f"{base}.hea").read_text().split("\n")
    champs = entete[1].split()
    assert champs[1].split("x")[0] == "212" and entete[0].split()[1] == "2", f"{base} : format inattendu"
    gain, zero = float(champs[2].split("(")[0].split("/")[0]), int(champs[4])
    o = np.fromfile(f"{base}.dat", np.uint8)
    o = o[: len(o) // 3 * 3].reshape(-1, 3).astype(np.int32)
    x = o[:, 0] | ((o[:, 1] & 15) << 8)
    return np.where(x > 2047, x - 4096, x).astype(float) - zero, gain


def lire_annotations(base):
    """Temps (échantillons) et codes d'un fichier .atr au format MIT."""
    m = np.fromfile(f"{base}.atr", "<u2").tolist()
    t, i, sortie = 0, 0, []
    while i < len(m):
        code, ecart = m[i] >> 10, m[i] & 1023
        i += 1
        if code == 0 and ecart == 0:
            break
        if code == 59:                                   # SKIP : écart sur 32 bits
            v = (m[i] << 16) | m[i + 1]
            t += v - (1 << 32) if v >> 31 else v
            i += 2
        elif code == 63:                                 # AUX : texte
            i += (ecart + 1) // 2
        elif code < 60:                                  # 60 à 62 : NUM, SUB, CHN
            t += ecart
            sortie.append((t, code))
    return sortie


def charger(dossier, num):
    base = Path(dossier) / str(num)
    x, gain = lire_signal(base)
    t500 = np.arange(0, len(x) / FS, 1 / 500)
    adc = np.clip(2048 + np.interp(t500, np.arange(len(x)) / FS, x / gain) * 4095 / 10, 0, 4095)
    ann = lire_annotations(base)
    vf, debut = [], None
    for t, c in ann:                                     # 32 et 33 : début et fin de fibrillation
        if c == 32:
            debut = t
        elif c == 33 and debut is not None:
            vf.append((debut * 1000 / FS, t * 1000 / FS))
            debut = None
    ref = np.array([t * 1000 / FS for t, c in ann if c in BATTEMENTS])
    return dict(num=num, adc=adc.astype("<u2").tobytes(), ref=ref, vf=vf)


def apparier(ref, det):
    """Paires (référence, détection) à moins de 150 ms, une seule fois chacune."""
    i = j = vrais = 0
    while i < len(ref) and j < len(det):
        e = det[j] - ref[i]
        if abs(e) <= TOLERANCE_MS:
            vrais += 1
            i += 1
            j += 1
        elif e < 0:
            j += 1
        else:
            i += 1
    return vrais


def noter(rec, methode):
    r = subprocess.run([str(EXE), *map(str, methode)], input=rec["adc"], capture_output=True, check=True)
    det = np.array(r.stdout.split(), float)
    garder = [lambda v: v >= DEBUT_S * 1000] + [lambda v, a=a, b=b: (v < a) | (v > b) for a, b in rec["vf"]]
    ref = rec["ref"]
    for g in garder:
        ref, det = ref[g(ref)], det[g(det)]
    v = apparier(ref, det)
    return np.array([v, len(ref) - v, len(det) - v])     # trouvés, manqués, en trop


def bilan(c):
    v, m, e = (int(k) for k in c)
    return dict(battements=v + m, trouves=v, manques=m, en_trop=e,
                sensibilite=round(100 * v / (v + m), 2), valeur_predictive=round(100 * v / (v + e), 2) if v + e else 0.0)


def main(dossier):
    r = subprocess.run(["g++", "-std=c++17", "-O2", "detecter.cpp", "-o", str(EXE)], cwd=ICI, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr)
    recs = {n: charger(dossier, n) for n in GROUPE1 + GROUPE2 + STIMULES}
    fixes = [("fixe", s) for s in range(2100, 2901, 50)]
    autos = [("auto", p, h, b, d) for p, h, b, d in itertools.product((60, 80, 100), (50, 60, 70), (20, 30, 40), (500, 800))]
    with ThreadPoolExecutor(4) as pool:
        def total(methode, nums):
            return sum(pool.map(lambda n: noter(recs[n], methode), nums))

        # le moins d'erreurs (manqués + en trop) sur le groupe 1
        meilleur = {nom: min(liste, key=lambda m: total(m, GROUPE1)[1:].sum()) for nom, liste in (("fixe", fixes), ("auto", autos))}
        methodes = {"fixe, reglage actuel": ("fixe", 2500), "fixe, meilleur reglage": meilleur["fixe"], "adaptatif": meilleur["auto"]}
        sortie = {}
        for nom, m in methodes.items():
            sortie[nom] = dict(reglage=list(m), groupe1=bilan(total(m, GROUPE1)), groupe2=bilan(total(m, GROUPE2)),
                               stimules=bilan(total(m, STIMULES)),
                               par_patient={n: bilan(noter(recs[n], m)) for n in GROUPE2})
    for nom, s in sortie.items():
        for g in ("groupe1", "groupe2", "stimules"):
            print(f"{nom:24s} {g:9s} {s[g]}")
    (ICI / "ecg_reels.json").write_text(json.dumps(sortie, indent=1) + "\n")


if __name__ == "__main__":
    main(sys.argv[1])
