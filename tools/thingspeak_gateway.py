"""MQTT -> ThingSpeak gateway, run on the computer.

Listens to the state published by the board or by the Wokwi simulation
(um6ss/pacemaker/<id>/etat) and sends one row to ThingSpeak every 20 s, with the same
fields as the board. The write key is read from firmware/pacemaker/secrets.h, so it stays
on the computer and never appears in the Wokwi project, which is public.

    python tools/thingspeak_gateway.py --duration 360

Needs paho-mqtt.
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

SECRETS = Path(__file__).resolve().parents[1] / "firmware" / "pacemaker" / "secrets.h"
MODE_CODE = {"VVI": 0, "VOO": 1, "OOO": 2, "AAI": 3, "DDD": 4}
LAT, LON = 33.9802, -6.8571


def read_key():
    m = re.search(r'#define\s+TS_CLE_ECRITURE\s+"([^"]+)"', SECRETS.read_text(encoding="utf-8"))
    if not m:
        raise SystemExit("TS_CLE_ECRITURE is missing from firmware/pacemaker/secrets.h")
    return m.group(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--id", default="pm-um6ss")
    ap.add_argument("--duration", type=int, default=300, help="in seconds")
    ap.add_argument("--period", type=int, default=20, help="in seconds")
    a = ap.parse_args()
    key = read_key()

    last = {"state": None, "t": 0.0}
    lock = threading.Lock()

    def received(_c, _u, msg):
        try:
            state = json.loads(msg.payload)
        except ValueError:
            return
        with lock:
            last["state"], last["t"] = state, time.time()

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"gateway-ts-{int(time.time())}")
    client.on_message = received
    client.connect("broker.emqx.io", 1883, 30)
    client.subscribe(f"um6ss/pacemaker/{a.id}/etat")
    client.loop_start()

    end = time.time() + a.duration
    print(f"gateway: {a.id} -> ThingSpeak every {a.period} s for {a.duration} s")
    while time.time() < end:
        time.sleep(a.period)
        with lock:
            e, age = last["state"], time.time() - last["t"]
        if e is None or age > 5:
            print(time.strftime("%H:%M:%S"), "no recent state, nothing sent")
            continue
        fields = {
            "api_key": key,
            "field1": f"{e.get('bpm', 0):.1f}", "field2": e.get("rr", 0),
            "field3": f"{e.get('pct_stim', 0):.1f}", "field4": e.get("batt_mV", 0),
            "field5": e.get("anomalies", 0), "field6": MODE_CODE.get(e.get("mode"), 0),
            "field7": e.get("stimules", 0), "field8": e.get("detectes", 0),
            "lat": LAT, "long": LON,
        }
        req = urllib.request.Request("https://api.thingspeak.com/update",
                                     data=urllib.parse.urlencode(fields).encode(), method="POST")
        try:
            with urllib.request.urlopen(req, timeout=10) as r:
                row = r.read().decode().strip()
            print(time.strftime("%H:%M:%S"), f"mode {e.get('mode')}, {e.get('bpm')} bpm -> row {row}")
        except OSError as err:
            print(time.strftime("%H:%M:%S"), "ThingSpeak failed:", err)
    client.loop_stop()


if __name__ == "__main__":
    main()
