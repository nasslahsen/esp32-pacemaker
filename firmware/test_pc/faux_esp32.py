"""Fausse carte ESP32 : sert le vrai tableau de bord (page_web.h) avec la même API.

But : vérifier la page web sans carte. La page HTML est lue telle quelle dans
pacemaker/page_web.h ; les réponses JSON ont exactement le format de
jsonEtat() et jsonEcg() dans pacemaker.ino ; /api/config applique les mêmes
contrôles que reglerParametre(). Le cœur et la règle VVI sont simulés à 500 Hz
(version simplifiée : l'algorithme lui-même est testé par verifier_vvi.py).

Lancer :  python faux_esp32.py   puis ouvrir http://localhost:8080/
Avec MQTT (comme connexion.h, broker.emqx.io) :  python faux_esp32.py --mqtt pm-test
  puis, sur le site, « Internet » avec l'identifiant pm-test (nécessite paho-mqtt).
"""
import argparse
import json
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qsl

ICI = Path(__file__).resolve().parent
PAGE = re.search(r'R"HTML\((.*)\)HTML"', (ICI.parent / "pacemaker" / "page_web.h").read_text(encoding="utf-8"), re.S).group(1)
ECG = [int(v) for v in re.search(r"EcgWaveForm\[\] = \{(.*?)\};",
       (ICI.parent / "etapes" / "etape3_vvi" / "ecg_tp2.h").read_text(encoding="utf-8"), re.S).group(1).split(",")]
QRS_DEBUT, LIGNE_BASE = 92, 48
MODES_PM = ["VVI", "VOO", "OOO"]
MODES_COEUR = ["normal", "bloc", "asystolie", "debranche"]

P = dict(mode="VVI", freq=60, seuil=2500, refr=250, fmax=120, coeur=75, mode_coeur="normal", capture=1, batterie=3700)
verrou = threading.Lock()
S = dict(t=0, dernierEvt=0, dernierQRS=0, rr=0, bpm=0.0, det=0, sti=0, dernier="-", ano=0, hist=[], echant=[])


def regler(nom, val):
    """Mêmes contrôles que reglerParametre() dans pacemaker.ino."""
    if P["batterie"] < 3300 and nom != "batterie":
        return "batterie en fin de vie : parametres verrouilles"
    if nom in ("mode", "mode_coeur"):
        liste = MODES_PM if nom == "mode" else MODES_COEUR
        if val not in liste:
            return "mode : VVI, VOO ou OOO" if nom == "mode" else "mode_coeur : normal, bloc, asystolie, debranche"
        P[nom] = val
        return None
    try:
        v = int(val)
    except ValueError:
        return nom + " : valeur entiere attendue"
    if nom == "freq":
        if not 30 <= v <= 120: return "freq : 30 a 120 bpm"
        if 60000 // v <= P["refr"]: return "freq trop haute pour la periode refractaire"
    elif nom == "seuil":
        if not 1500 <= v <= 4000: return "seuil : 1500 a 4000"
    elif nom == "refr":
        if not 250 <= v <= 500: return "refr : 250 a 500 ms"
        if v >= 60000 // P["freq"]: return "refr doit etre plus courte que l'intervalle d'echappement"
    elif nom == "fmax":
        if not 100 <= v <= 200: return "fmax : 100 a 200 bpm"
    elif nom == "coeur":
        if not 20 <= v <= 200: return "coeur : 20 a 200 bpm"
    elif nom == "capture":
        v = 1 if v else 0
    elif nom == "batterie":
        if not 2500 <= v <= 4500: return "batterie : 2500 a 4500 mV"
    else:
        return "parametre inconnu"
    P[nom] = v
    return None


def simuler():
    """Cœur simulé + règle VVI, un pas de 2 ms (500 Hz)."""
    phase, cycles, joue, prec, debut_plat = 0.0, 0, True, 0, 0
    suivant = time.perf_counter()
    while True:
        with verrou:
            t = S["t"] = S["t"] + 2
            if P["batterie"] < 3300:                       # fin de vie : mode de sécurité
                P.update(mode="VVI", freq=60)
            periode = 60000 / P["coeur"]                   # durée d'un cycle ECG [ms]
            phase += 2 / periode * len(ECG)
            if phase >= len(ECG):
                phase -= len(ECG); cycles += 1
                mc = P["mode_coeur"]
                joue = mc == "normal" or (mc == "bloc" and cycles % 3 != 0)
            i = int(phase)
            v = 0 if P["mode_coeur"] == "debranche" else (ECG[i] if joue else LIGNE_BASE)
            x = min(4095, int(v * 3.3 / 255 / 3.1 * 4095))
            evt = ""
            depuis = t - S["dernierEvt"]
            if P["mode"] == "VVI" and depuis >= P["refr"] and prec < P["seuil"] <= x:
                evt = "S"; S["dernierQRS"] = t; S["det"] += 1
            elif P["mode"] != "OOO" and depuis >= 60000 // P["freq"]:
                evt = "P"; S["sti"] += 1
                if P["capture"]:
                    phase, joue = QRS_DEBUT, True          # le cœur répond à l'impulsion
            if evt:
                if S["dernierEvt"]:
                    S["rr"] = t - S["dernierEvt"]
                    S["hist"] = (S["hist"] + [S["rr"]])[-4:]
                    S["bpm"] = 60000 * len(S["hist"]) / sum(S["hist"])
                S["dernierEvt"] = t; S["dernier"] = evt
            prec = x
            debut_plat = (debut_plat or t) if x < 50 else 0
            ano = 0
            if S["bpm"] > P["fmax"] and t - S["dernierQRS"] < 3000: ano |= 1
            if P["mode"] != "VOO" and t > 5000 and t - S["dernierQRS"] > 3000: ano |= 2
            if debut_plat and t - debut_plat > 1000: ano |= 4
            if P["batterie"] < 3500: ano |= 16
            if P["batterie"] < 3300: ano |= 32
            S["ano"] = ano
            S["echant"] = (S["echant"] + [(t, x, evt)])[-1500:]
        suivant += 0.002
        time.sleep(max(0.0, suivant - time.perf_counter()))


def json_etat():
    tot = S["det"] + S["sti"]
    b = P["batterie"]
    return {"t_ms": S["t"], "mode": P["mode"], "freq": P["freq"], "seuil": P["seuil"], "refr": P["refr"],
            "fmax": P["fmax"], "coeur": P["coeur"], "mode_coeur": P["mode_coeur"], "capture": P["capture"],
            "bpm": round(S["bpm"], 1), "rr": S["rr"], "detectes": S["det"], "stimules": S["sti"],
            "pct_stim": round(100 * S["sti"] / tot, 1) if tot else 0.0, "dernier": S["dernier"],
            "depuis_evt": S["t"] - S["dernierEvt"], "batt_mV": b, "niveau_batt": 2 if b < 3300 else 1 if b < 3500 else 0,
            "anomalies": S["ano"], "retards": 0, "demarrage": "mise sous tension (fausse carte PC)", **RESEAU}


RESEAU = {}   # champs de jsonReseau() quand --mqtt est actif


def lancer_mqtt(id_carte):
    """Même protocole que connexion.h : etat (1 s, retenu), ecg (0,5 s), en_ligne, cmd -> reponse."""
    import paho.mqtt.client as mqtt
    base = f"um6ss/pacemaker/{id_carte}"
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"faux-{id_carte}-{int(time.time())}")
    c.will_set(base + "/en_ligne", "0", retain=True)

    def connecte(cli, *_):
        cli.publish(base + "/en_ligne", "1", retain=True)
        cli.subscribe(base + "/cmd")
        RESEAU["mqtt"] = 1
        print(f"MQTT connecté à broker.emqx.io, sujets {base}/...")

    def recu(cli, _u, msg):
        erreurs = ""
        with verrou:
            for nom, val in parse_qsl(msg.payload.decode("utf-8")):
                err = regler(nom, val)
                if err: erreurs += f"{err}. "
        print("MQTT cmd", msg.payload.decode(), ":", erreurs or "OK")
        cli.publish(base + "/reponse", json.dumps({"ok": False, "erreur": erreurs} if erreurs else {"ok": True}))

    c.on_connect, c.on_message = connecte, recu
    RESEAU.update(id=id_carte, wifi="connecte", wifi_nom="(PC)", ip="", rssi=0, mqtt=0, ts=0, ts_code=0, ts_ligne=-1)
    c.connect("broker.emqx.io", 1883, 30)
    c.loop_start()
    dernier_t, k = 0, 0
    while True:
        time.sleep(0.5)
        with verrou:
            gard = [e for i, e in enumerate(S["echant"]) if e[0] > dernier_t and (i % 4 == 0 or e[2])]
            etat = json_etat() if k % 2 == 0 else None
        if gard:
            dernier_t = gard[-1][0]
            c.publish(base + "/ecg", json.dumps({"t": [e[0] for e in gard], "adc": [e[1] for e in gard],
                                                 "evt": [[e[0], e[2]] for e in gard if e[2]]}, separators=(",", ":")))
        if etat: c.publish(base + "/etat", json.dumps(etat, separators=(",", ":")), retain=True)
        k += 1


def json_ecg():
    gard = [e for k, e in enumerate(S["echant"]) if k % 4 == 0 or e[2]]
    return {"t": [e[0] for e in gard], "adc": [e[1] for e in gard], "evt": [[e[0], e[2]] for e in gard if e[2]]}


class Gestion(BaseHTTPRequestHandler):
    def envoyer(self, code, corps, type_="application/json"):
        data = corps.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", type_ + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        with verrou:
            if self.path == "/": return self.envoyer(200, PAGE, "text/html")
            if self.path == "/api/etat": return self.envoyer(200, json.dumps(json_etat()))
            if self.path == "/api/ecg": return self.envoyer(200, json.dumps(json_ecg()))
        self.envoyer(404, "introuvable", "text/plain")

    def do_POST(self):
        if self.path != "/api/config":
            return self.envoyer(404, "introuvable", "text/plain")
        corps = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8")
        erreurs = ""
        with verrou:
            for nom, val in parse_qsl(corps):
                err = regler(nom, val)
                if err: erreurs += f"{err}. "
        if erreurs: self.envoyer(400, json.dumps({"ok": False, "erreur": erreurs}))
        else: self.envoyer(200, json.dumps({"ok": True}))

    def log_message(self, *a):
        pass


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--mqtt", metavar="ID", help="publie aussi par MQTT sous um6ss/pacemaker/ID")
    a = ap.parse_args()
    threading.Thread(target=simuler, daemon=True).start()
    if a.mqtt: threading.Thread(target=lancer_mqtt, args=(a.mqtt,), daemon=True).start()
    print("Fausse carte ESP32 : http://localhost:8080/  (Ctrl+C pour arrêter)")
    ThreadingHTTPServer(("127.0.0.1", 8080), Gestion).serve_forever()
