"""Passerelle MQTT -> ThingSpeak sur le PC.

Écoute l'état publié par la carte ou par la simulation Wokwi
(um6ss/pacemaker/<id>/etat) et en envoie une ligne sur ThingSpeak toutes
les 20 s, avec les mêmes champs que la carte. La clé d'écriture est lue
dans pacemaker/secrets.h : elle reste sur le PC et n'apparaît pas dans
le projet Wokwi, qui est public.

    python code/esp32/passerelle_thingspeak.py --duree 360
"""
import argparse
import json
import re
import threading
import time
import urllib.parse
import urllib.request
from pathlib import Path

import paho.mqtt.client as mqtt

CODE_MODE = {"VVI": 0, "VOO": 1, "OOO": 2, "AAI": 3, "DDD": 4}
LAT, LON = 33.9802, -6.8571


def lire_cle():
    texte = (Path(__file__).parent / "pacemaker" / "secrets.h").read_text(encoding="utf-8")
    m = re.search(r'#define\s+TS_CLE_ECRITURE\s+"([^"]+)"', texte)
    if not m:
        raise SystemExit("TS_CLE_ECRITURE absente de pacemaker/secrets.h")
    return m.group(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--id", default="pm-um6ss")
    ap.add_argument("--duree", type=int, default=300, help="durée en secondes")
    ap.add_argument("--periode", type=int, default=20)
    a = ap.parse_args()
    cle = lire_cle()

    dernier = {"etat": None, "t": 0.0}
    verrou = threading.Lock()

    def recu(_c, _u, msg):
        try:
            e = json.loads(msg.payload)
        except ValueError:
            return
        with verrou:
            dernier["etat"], dernier["t"] = e, time.time()

    cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"passerelle-ts-{int(time.time())}")
    cli.on_message = recu
    cli.connect("broker.emqx.io", 1883, 30)
    cli.subscribe(f"um6ss/pacemaker/{a.id}/etat")
    cli.loop_start()

    fin = time.time() + a.duree
    print(f"passerelle : {a.id} -> ThingSpeak toutes les {a.periode} s pendant {a.duree} s")
    while time.time() < fin:
        time.sleep(a.periode)
        with verrou:
            e, age = dernier["etat"], time.time() - dernier["t"]
        if e is None or age > 5:
            print(time.strftime("%H:%M:%S"), "pas d'état récent, rien envoyé")
            continue
        champs = {
            "api_key": cle,
            "field1": f"{e.get('bpm', 0):.1f}", "field2": e.get("rr", 0),
            "field3": f"{e.get('pct_stim', 0):.1f}", "field4": e.get("batt_mV", 0),
            "field5": e.get("anomalies", 0), "field6": CODE_MODE.get(e.get("mode"), 0),
            "field7": e.get("stimules", 0), "field8": e.get("detectes", 0),
            "lat": LAT, "long": LON,
        }
        req = urllib.request.Request("https://api.thingspeak.com/update",
                                     data=urllib.parse.urlencode(champs).encode(), method="POST")
        try:
            with urllib.request.urlopen(req, timeout=10) as r:
                ligne = r.read().decode().strip()
            print(time.strftime("%H:%M:%S"), f"mode {e.get('mode')} FC {e.get('bpm')} -> ligne {ligne}")
        except OSError as err:
            print(time.strftime("%H:%M:%S"), "échec ThingSpeak :", err)
    cli.loop_stop()


if __name__ == "__main__":
    main()
