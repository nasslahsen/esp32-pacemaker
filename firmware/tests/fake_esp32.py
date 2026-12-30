"""Fake ESP32 board: serves the real dashboard (web_page.h) with the same API.

Use it to check the web page without a board. The HTML page is read as it is from
pacemaker/web_page.h, the JSON answers have the format of stateJson() and ecgJson()
in pacemaker.ino, and /api/config makes the same checks as setSetting(). The heart and
the VVI rule are simulated at 500 Hz, in a simpler version (check_vvi.py tests the
algorithm itself).

Run:  python fake_esp32.py   then open http://localhost:8080/
With MQTT (like connection.h, broker.emqx.io):  python fake_esp32.py --mqtt pm-test
  then, on the website, "Internet" with the id pm-test (needs paho-mqtt).
"""
import argparse
import json
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qsl

HERE = Path(__file__).resolve().parent
PAGE = re.search(r'R"HTML\((.*)\)HTML"', (HERE.parent / "pacemaker" / "web_page.h").read_text(encoding="utf-8"), re.S).group(1)
ECG = [int(v) for v in re.search(r"EcgWaveForm\[\] = \{(.*?)\};",
       (HERE.parent / "steps" / "step3_vvi" / "ecg_wave.h").read_text(encoding="utf-8"), re.S).group(1).split(",")]
QRS_START, BASELINE = 92, 48
PACING_MODES = ["VVI", "VOO", "OOO"]
HEART_MODES = ["normal", "bloc", "asystolie", "debranche"]

P = dict(mode="VVI", freq=60, seuil=2500, refr=250, fmax=120, coeur=75, mode_coeur="normal", capture=1, batterie=3700)
lock = threading.Lock()
S = dict(t=0, lastEvent=0, lastQrs=0, rr=0, bpm=0.0, det=0, sti=0, last="-", alarms=0, hist=[], samples=[])


def set_setting(name, value):
    """Same checks as setSetting() in pacemaker.ino."""
    if P["batterie"] < 3300 and name != "batterie":
        return "battery at end of life: settings locked"
    if name in ("mode", "mode_coeur"):
        allowed = PACING_MODES if name == "mode" else HEART_MODES
        if value not in allowed:
            return "mode: VVI, VOO or OOO" if name == "mode" else "unknown heart: use normal, bloc, asystolie or debranche"
        P[name] = value
        return None
    try:
        v = int(value)
    except ValueError:
        return "whole number expected"
    if name == "freq":
        if not 30 <= v <= 120: return "pacing rate must be 30 to 120 bpm"
        if 60000 // v <= P["refr"]: return "pacing rate too high for the refractory period"
    elif name == "seuil":
        if not 1500 <= v <= 4000: return "sensing threshold must be 1500 to 4000"
    elif name == "refr":
        if not 250 <= v <= 500: return "refractory period must be 250 to 500 ms"
        if v >= 60000 // P["freq"]: return "refractory period must be shorter than the escape interval"
    elif name == "fmax":
        if not 100 <= v <= 200: return "tachycardia alarm must be 100 to 200 bpm"
    elif name == "coeur":
        if not 20 <= v <= 200: return "heart rate must be 20 to 200 bpm"
    elif name == "capture":
        v = 1 if v else 0
    elif name == "batterie":
        if not 2500 <= v <= 4500: return "battery must be 2500 to 4500 mV"
    else:
        return "unknown setting"
    P[name] = v
    return None


def simulate():
    """Simulated heart and VVI rule, in 2 ms steps (500 Hz)."""
    phase, cycles, playing, previous, flat_start = 0.0, 0, True, 0, 0
    next_step = time.perf_counter()
    while True:
        with lock:
            t = S["t"] = S["t"] + 2
            if P["batterie"] < 3300:                       # end of life: safe mode
                P.update(mode="VVI", freq=60)
            period = 60000 / P["coeur"]                   # length of one ECG cycle [ms]
            phase += 2 / period * len(ECG)
            if phase >= len(ECG):
                phase -= len(ECG); cycles += 1
                heart = P["mode_coeur"]
                playing = heart == "normal" or (heart == "bloc" and cycles % 3 != 0)
            i = int(phase)
            v = 0 if P["mode_coeur"] == "debranche" else (ECG[i] if playing else BASELINE)
            x = min(4095, int(v * 3.3 / 255 / 3.1 * 4095))
            evt = ""
            since = t - S["lastEvent"]
            if P["mode"] == "VVI" and since >= P["refr"] and previous < P["seuil"] <= x:
                evt = "S"; S["lastQrs"] = t; S["det"] += 1
            elif P["mode"] != "OOO" and since >= 60000 // P["freq"]:
                evt = "P"; S["sti"] += 1
                if P["capture"]:
                    phase, playing = QRS_START, True          # the heart answers the pulse
            if evt:
                if S["lastEvent"]:
                    S["rr"] = t - S["lastEvent"]
                    S["hist"] = (S["hist"] + [S["rr"]])[-4:]
                    S["bpm"] = 60000 * len(S["hist"]) / sum(S["hist"])
                S["lastEvent"] = t; S["dernier"] = evt
            previous = x
            flat_start = (flat_start or t) if x < 50 else 0
            alarms = 0
            if S["bpm"] > P["fmax"] and t - S["lastQrs"] < 3000: alarms |= 1
            if P["mode"] != "VOO" and t > 5000 and t - S["lastQrs"] > 3000: alarms |= 2
            if flat_start and t - flat_start > 1000: alarms |= 4
            if P["batterie"] < 3500: alarms |= 16
            if P["batterie"] < 3300: alarms |= 32
            S["ano"] = alarms
            S["samples"] = (S["samples"] + [(t, x, evt)])[-1500:]
        next_step += 0.002
        time.sleep(max(0.0, next_step - time.perf_counter()))


def state_json():
    total = S["det"] + S["sti"]
    b = P["batterie"]
    return {"t_ms": S["t"], "mode": P["mode"], "freq": P["freq"], "seuil": P["seuil"], "refr": P["refr"],
            "fmax": P["fmax"], "coeur": P["coeur"], "mode_coeur": P["mode_coeur"], "capture": P["capture"],
            "bpm": round(S["bpm"], 1), "rr": S["rr"], "detectes": S["det"], "stimules": S["sti"],
            "pct_stim": round(100 * S["sti"] / total, 1) if total else 0.0, "dernier": S["dernier"],
            "depuis_evt": S["t"] - S["lastEvent"], "batt_mV": b, "niveau_batt": 2 if b < 3300 else 1 if b < 3500 else 0,
            "anomalies": S["ano"], "retards": 0, "demarrage": "power on (fake board)", **NETWORK}


NETWORK = {}   # fields of networkJson() when --mqtt is on


def run_mqtt(board_id):
    """Same protocol as connection.h: etat (1 s, retained), ecg (0.5 s), en_ligne, cmd -> reponse."""
    import paho.mqtt.client as mqtt
    base = f"um6ss/pacemaker/{board_id}"
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"fake-{board_id}-{int(time.time())}")
    c.will_set(base + "/en_ligne", "0", retain=True)

    def on_connect(cli, *_):
        cli.publish(base + "/en_ligne", "1", retain=True)
        cli.subscribe(base + "/cmd")
        NETWORK["mqtt"] = 1
        print(f"MQTT connected to broker.emqx.io, topics {base}/...")

    def on_message(cli, _u, msg):
        errors = ""
        with lock:
            for name, value in parse_qsl(msg.payload.decode("utf-8")):
                err = set_setting(name, value)
                if err: errors += f"{err}. "
        print("MQTT cmd", msg.payload.decode(), ":", errors or "OK")
        cli.publish(base + "/reponse", json.dumps({"ok": False, "erreur": errors} if errors else {"ok": True}))

    c.on_connect, c.on_message = on_connect, on_message
    NETWORK.update(id=board_id, wifi="connecte", wifi_nom="(PC)", ip="", rssi=0, mqtt=0, ts=0, ts_code=0, ts_ligne=-1)
    c.connect("broker.emqx.io", 1883, 30)
    c.loop_start()
    last_t, k = 0, 0
    while True:
        time.sleep(0.5)
        with lock:
            kept = [e for i, e in enumerate(S["samples"]) if e[0] > last_t and (i % 4 == 0 or e[2])]
            state = state_json() if k % 2 == 0 else None
        if kept:
            last_t = kept[-1][0]
            c.publish(base + "/ecg", json.dumps({"t": [e[0] for e in kept], "adc": [e[1] for e in kept],
                                                 "evt": [[e[0], e[2]] for e in kept if e[2]]}, separators=(",", ":")))
        if state: c.publish(base + "/etat", json.dumps(state, separators=(",", ":")), retain=True)
        k += 1


def ecg_json():
    kept = [e for k, e in enumerate(S["samples"]) if k % 4 == 0 or e[2]]
    return {"t": [e[0] for e in kept], "adc": [e[1] for e in kept], "evt": [[e[0], e[2]] for e in kept if e[2]]}


class Handler(BaseHTTPRequestHandler):
    def send(self, code, body, type_="application/json"):
        data = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", type_ + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        with lock:
            if self.path == "/": return self.send(200, PAGE, "text/html")
            if self.path == "/api/etat": return self.send(200, json.dumps(state_json()))
            if self.path == "/api/ecg": return self.send(200, json.dumps(ecg_json()))
        self.send(404, "not found", "text/plain")

    def do_POST(self):
        if self.path != "/api/config":
            return self.send(404, "not found", "text/plain")
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8")
        errors = ""
        with lock:
            for name, value in parse_qsl(body):
                err = set_setting(name, value)
                if err: errors += f"{err}. "
        if errors: self.send(400, json.dumps({"ok": False, "erreur": errors}))
        else: self.send(200, json.dumps({"ok": True}))

    def log_message(self, *a):
        pass


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--mqtt", metavar="ID", help="also publish over MQTT under um6ss/pacemaker/ID")
    a = ap.parse_args()
    threading.Thread(target=simulate, daemon=True).start()
    if a.mqtt: threading.Thread(target=run_mqtt, args=(a.mqtt,), daemon=True).start()
    print("Fake ESP32 board: http://localhost:8080/  (Ctrl+C to stop)")
    ThreadingHTTPServer(("127.0.0.1", 8080), Handler).serve_forever()
