"""Enregistre les traces du pacemaker ESP32 (port série) dans data/.

Exemples (depuis le dossier projet-pacemaker) :
    python code/esp32/enregistrer_traces.py --port COM5 --scenario normal --cmd "coeur 75"
    python code/esp32/enregistrer_traces.py --port COM5 --scenario bradycardie --cmd "coeur 40"
    python code/esp32/enregistrer_traces.py --port COM5 --scenario bloc --cmd "coeur 70" --cmd "mode_coeur bloc"

Le script envoie les commandes, attend la stabilisation, active « traces 1 »,
enregistre pendant --duree secondes, puis écrit :
    data/traces_<scenario>.csv   colonnes t_ms, adc, evt (0, S détecté, P stimulé)
    data/traces_<scenario>.png   aperçu rapide (ECG, événements, intervalles RR)
"""
import argparse
import csv
import time
from pathlib import Path

import serial

RACINE = Path(__file__).resolve().parents[2]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True, help="port série, par ex. COM5")
    ap.add_argument("--scenario", required=True, help="nom court : normal, bradycardie, bloc...")
    ap.add_argument("--cmd", action="append", default=[], help="commande envoyée avant l'enregistrement")
    ap.add_argument("--duree", type=float, default=10.0, help="durée d'enregistrement [s]")
    ap.add_argument("--attente", type=float, default=3.0, help="stabilisation après les commandes [s]")
    a = ap.parse_args()

    lignes = []
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = a.port, 115200, 0.2
    s.dtr = s.rts = False          # ouvrir le port sans redémarrer la carte
    s.open()
    with s:
        time.sleep(0.5)
        s.reset_input_buffer()
        for c in ["traces 0", "mode_coeur normal", "capture 1"] + a.cmd:
            s.write((c + "\n").encode())
            time.sleep(0.2)
            print(">", c, "|", s.read(s.in_waiting or 1).decode(errors="ignore").strip())
        time.sleep(a.attente)
        s.reset_input_buffer()
        s.write(b"traces 1\n")
        fin = time.time() + a.duree
        while time.time() < fin:
            l = s.readline().decode(errors="ignore").strip()
            if l.count(",") == 2 and l[0].isdigit():
                lignes.append(l.split(","))
        s.write(b"traces 0\n")

    if not lignes:
        raise SystemExit("aucune donnée reçue : vérifier le port et le programme")
    data = RACINE / "data"
    data.mkdir(exist_ok=True)
    f = data / f"traces_{a.scenario}.csv"
    with open(f, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["t_ms", "adc", "evt"])
        w.writerows(lignes)
    print(f"{len(lignes)} échantillons -> {f}")
    apercu(f)


def apercu(f):
    import matplotlib.pyplot as plt

    t, x, e = [], [], []
    with open(f, encoding="utf-8") as fh:
        for r in csv.DictReader(fh):
            t.append(int(r["t_ms"]) / 1000)
            x.append(int(r["adc"]))
            e.append(r["evt"])
    t0 = t[0]
    t = [v - t0 for v in t]
    ev = [(ti, ei) for ti, ei in zip(t, e) if ei in "SP"]
    fig, (a1, a2) = plt.subplots(2, 1, figsize=(10, 5), sharex=True, height_ratios=[3, 1.4])
    a1.plot(t, x, lw=1, color="#3f72aa")
    for ti, ei in ev:
        a1.axvline(ti, color="#ee7e71" if ei == "P" else "#64a583", lw=1.2)
    a1.set_ylabel("ADC [points]")
    a1.set_title(f"{f.stem} : vert = QRS détecté, rouge = stimulation")
    rr = [(ev[k][0], (ev[k][0] - ev[k - 1][0]) * 1000, ev[k][1]) for k in range(1, len(ev))]
    a2.scatter([r[0] for r in rr], [r[1] for r in rr],
               c=["#ee7e71" if r[2] == "P" else "#64a583" for r in rr], s=18)
    a2.set_ylabel("RR [ms]")
    a2.set_xlabel("Temps [s]")
    fig.tight_layout()
    fig.savefig(f.with_suffix(".png"), dpi=130)
    print("aperçu ->", f.with_suffix(".png"))


if __name__ == "__main__":
    main()
