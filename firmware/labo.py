"""Essais du labo en quelques commandes (carte ESP32 branchée en USB).

Depuis n'importe quel dossier :
    python code/esp32/labo.py port         trouve le port de la carte
    python code/esp32/labo.py televerser   compile et téléverse le programme
    python code/esp32/labo.py verifier     état de la carte et du réseau (WiFi, MQTT, ThingSpeak)
    python code/esp32/labo.py traces       E2, E3, E4 à la suite, puis les figures et les valeurs
    python code/esp32/labo.py oscillo      E5 : met le cœur à 40 bpm pour l'oscilloscope
    python code/esp32/labo.py alarmes      E7 guidé (Entrée entre chaque étape)
    python code/esp32/labo.py watchdog     E8 : bloque la carte et mesure le temps avant redémarrage
    python code/esp32/labo.py cmd "coeur 75"   envoie une commande et affiche la réponse
    python code/esp32/labo.py figures      retrace les figures et recompile le rapport

Le port est trouvé tout seul ; sinon --port COM5. Le moniteur série d'Arduino IDE
doit être fermé (un seul programme à la fois sur le port).
Tout ce que la carte répond est aussi ajouté à data/mesures_labo.txt.
"""
import argparse
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path

import serial
from serial.tools import list_ports

ICI = Path(__file__).resolve().parent
RACINE = ICI.parents[1]                      # projet-pacemaker/
JOURNAL = RACINE / "data" / "mesures_labo.txt"
CLI = r"C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
PUCES_USB = {0x10C4: "CP210x", 0x1A86: "CH340", 0x0403: "FTDI", 0x303A: "Espressif"}

SCENARIOS = [  # (essai, nom du CSV, commandes)
    ("E2 cœur normal à 75 bpm", "normal", ["coeur 75"]),
    ("E3 cœur lent à 40 bpm", "bradycardie", ["coeur 40"]),
    ("E4 bloc", "bloc", ["coeur 70", "mode_coeur bloc"]),
]


def noter(texte):
    JOURNAL.parent.mkdir(exist_ok=True)
    with open(JOURNAL, "a", encoding="utf-8") as f:
        f.write(texte.rstrip() + "\n")


def trouver_port(force=None):
    if force:
        return force
    ports = list(list_ports.comports())
    cartes = [p for p in ports if p.vid in PUCES_USB]
    if len(cartes) == 1:
        return cartes[0].device
    if not ports:
        sys.exit("Aucun port série. Vérifier le câble (données, pas seulement charge) "
                 "et le pilote CP210x ou CH340.")
    print("Plusieurs ports possibles, relancer avec --port :")
    for p in ports:
        print(f"  {p.device}  {p.description}")
    sys.exit(1)


def ouvrir(port):
    """Ouvre le port sans redémarrer la carte (DTR et RTS au repos)."""
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, 115200, 0.2
    s.dtr = s.rts = False
    try:
        s.open()
    except serial.SerialException as e:
        sys.exit(f"Port {port} occupé ou absent ({e}). Fermer le moniteur série d'Arduino IDE.")
    time.sleep(0.3)
    s.reset_input_buffer()
    return s


def brute(l):
    return l.count(",") == 2 and l[:1].isdigit()     # ligne de trace t,adc,evt


def envoyer(s, commande, attente=0.6):
    s.write((commande + "\n").encode())
    fin, lignes = time.time() + attente, []
    while time.time() < fin:
        l = s.readline().decode(errors="ignore").rstrip()
        if l and not brute(l):
            lignes.append(l)
    print(f"> {commande}")
    for l in lignes:
        print("  " + l)
    noter(f"> {commande}\n" + "\n".join("  " + l for l in lignes))
    return lignes


def entete(titre):
    print(f"\n=== {titre} ===")
    noter(f"\n=== {titre} ({datetime.now():%d-%m-%Y %H:%M:%S}) ===")


# --- actions ---------------------------------------------------------------

def c_port(a):
    for p in list_ports.comports():
        puce = PUCES_USB.get(p.vid, "")
        print(f"{p.device}  {p.description}  {'<- carte ESP32 (' + puce + ')' if puce else ''}")
    print("Port retenu :", trouver_port(a.port))


def c_televerser(a):
    port = trouver_port(a.port)
    print(f"Compilation et téléversement sur {port} (environ 1 min)...")
    r = subprocess.run([CLI, "compile", "--upload", "-p", port, "--fqbn", "esp32:esp32:esp32",
                        str(ICI / "pacemaker")])
    if r.returncode:
        sys.exit("Échec. Si c'est bloqué sur « Connecting... » : relancer en maintenant BOOT.")
    print("Téléversé. Suite : python code/esp32/labo.py verifier")


def c_verifier(a):
    s = ouvrir(trouver_port(a.port))
    entete("Vérification")
    envoyer(s, "etat")
    envoyer(s, "reseau", 1.0)
    print("\nÀ voir : WiFi connecté (ETUDIANTS), MQTT connecté, ThingSpeak code 200.")
    print("Le WiFi peut mettre 10 à 20 s après le démarrage : relancer si besoin.")


def c_traces(a):
    port = trouver_port(a.port)
    for titre, nom, cmds in SCENARIOS:
        entete(titre)
        args = [sys.executable, str(ICI / "enregistrer_traces.py"), "--port", port,
                "--scenario", nom, "--duree", "10"]
        for c in cmds:
            args += ["--cmd", c]
        if subprocess.run(args).returncode:
            sys.exit(f"{titre} : échec, voir le message ci-dessus.")
        s = ouvrir(port)
        envoyer(s, "etat")
        s.close()
    s = ouvrir(port)
    envoyer(s, "mode_coeur normal")
    envoyer(s, "coeur 75")
    s.close()
    c_figures(a, compiler=False)
    print("\nE2 à E4 faits. Aperçus : data/traces_*.png ; figures : figures/08 à 10.")


def c_oscillo(a):
    s = ouvrir(trouver_port(a.port))
    entete("E5 oscilloscope")
    envoyer(s, "mode_coeur normal")
    envoyer(s, "coeur 40")
    print("\nVoie 1 = GPIO 25 (ECG), voie 2 = GPIO 23 (impulsions), masse sur GND.")
    print("Lire la période (attendu 1000 ms) et la largeur d'une impulsion (attendu 1 ms).")
    for q in ["Période mesurée [ms] : ", "Largeur d'impulsion mesurée [ms] : "]:
        noter(q + input(q))
    envoyer(s, "coeur 75")


def c_alarmes(a):
    s = ouvrir(trouver_port(a.port))
    entete("E7 alarmes")
    etapes = [
        (["mode_coeur debranche"], "LED jaune allumée, alarme « signal » sur le site ?"),
        (["mode_coeur normal", "batterie 3400"], "LED jaune qui clignote (ERI) ?"),
        (["batterie 3200"], "Mode sécurité VVI 60 (EOL) ?"),
        (["freq 80"], "Commande refusée ?"),
        (["batterie 3900"], "Retour à la normale ?"),
    ]
    for cmds, question in etapes:
        for c in cmds:
            envoyer(s, c)
        r = input(f"  {question} (o/n, Entrée = oui) ").strip().lower() or "o"
        noter(f"  {question} -> {r}")


def c_watchdog(a):
    s = ouvrir(trouver_port(a.port))
    entete("E8 watchdog")
    print("Capture d'écran de cette fenêtre à la fin -> figures/13_watchdog.png")
    s.write(b"bloquer\n")
    t0 = time.time()
    noter("> bloquer")
    while time.time() < t0 + 15:
        l = s.readline().decode(errors="ignore").rstrip()
        if not l or brute(l):
            continue
        dt = time.time() - t0
        print(f"[{dt:5.2f} s] {l}")
        noter(f"  [{dt:5.2f} s] {l}")
        if "cause" in l:
            fin = time.time() + 2
            while time.time() < fin:
                l = s.readline().decode(errors="ignore").rstrip()
                if l.startswith("#") and "redemarrage" in l:
                    print(f"        {l}")
                    noter(f"        {l}")
            print(f"\nRedémarrage après {dt:.1f} s (attendu environ 3 s).")
            noter(f"  Durée avant redémarrage : {dt:.1f} s")
            return
    print("Pas de redémarrage vu en 15 s : vérifier que le programme est bien téléversé.")


def c_cmd(a):
    s = ouvrir(trouver_port(a.port))
    entete("Commande")
    for c in a.texte:
        envoyer(s, c, 1.0)


def c_figures(a, compiler=True):
    entete("Figures des traces")
    r = subprocess.run([sys.executable, str(RACINE / "figures/scripts/08_traces-mesurees.py")],
                       cwd=RACINE, capture_output=True, text=True, encoding="utf-8",
                       errors="replace", env={**__import__("os").environ, "PYTHONUTF8": "1"})
    print(r.stdout + r.stderr)
    noter(r.stdout)
    if compiler:
        subprocess.run([sys.executable, "tools/um6ss.py", "build"], cwd=RACINE)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=["port", "televerser", "verifier", "traces", "oscillo",
                                       "alarmes", "watchdog", "cmd", "figures"])
    ap.add_argument("texte", nargs="*", help="commandes pour « cmd »")
    ap.add_argument("--port")
    a = ap.parse_args()
    globals()["c_" + a.action](a)


if __name__ == "__main__":
    main()
