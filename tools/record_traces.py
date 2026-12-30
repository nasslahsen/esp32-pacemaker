"""Records the serial traces of the ESP32 pacemaker in data/.

Examples:
    python tools/record_traces.py --port COM5 --scenario normal --cmd "coeur 75"
    python tools/record_traces.py --port COM5 --scenario bradycardia --cmd "coeur 40"
    python tools/record_traces.py --port COM5 --scenario block --cmd "coeur 70" --cmd "mode_coeur bloc"

The script sends the commands, waits for the signal to settle, turns the traces on,
records for --duration seconds, then writes:
    data/traces_<scenario>.csv   columns t_ms, adc, evt (0, S sensed, P paced)
    data/traces_<scenario>.png   quick look (ECG, events, RR intervals)

Needs pyserial and matplotlib.
"""
import argparse
import csv
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True, help="serial port, for example COM5")
    ap.add_argument("--scenario", required=True, help="short name: normal, bradycardia, block...")
    ap.add_argument("--cmd", action="append", default=[], help="command sent before recording")
    ap.add_argument("--duration", type=float, default=10.0, help="length of the recording [s]")
    ap.add_argument("--wait", type=float, default=3.0, help="settling time after the commands [s]")
    a = ap.parse_args()

    rows = []
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = a.port, 115200, 0.2
    s.dtr = s.rts = False          # open the port without restarting the board
    s.open()
    with s:
        time.sleep(0.5)
        s.reset_input_buffer()
        for c in ["traces 0", "mode_coeur normal", "capture 1"] + a.cmd:
            s.write((c + "\n").encode())
            time.sleep(0.2)
            print(">", c, "|", s.read(s.in_waiting or 1).decode(errors="ignore").strip())
        time.sleep(a.wait)
        s.reset_input_buffer()
        s.write(b"traces 1\n")
        end = time.time() + a.duration
        while time.time() < end:
            line = s.readline().decode(errors="ignore").strip()
            if line.count(",") == 2 and line[0].isdigit():
                rows.append(line.split(","))
        s.write(b"traces 0\n")

    if not rows:
        raise SystemExit("no data received: check the port and the program on the board")
    data = ROOT / "data"
    data.mkdir(exist_ok=True)
    f = data / f"traces_{a.scenario}.csv"
    with open(f, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["t_ms", "adc", "evt"])
        w.writerows(rows)
    print(f"{len(rows)} samples -> {f}")
    preview(f)


def preview(f):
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
    a1.set_ylabel("ADC")
    a1.set_title(f"{f.stem}: green = sensed QRS, red = pacing pulse")
    rr = [(ev[k][0], (ev[k][0] - ev[k - 1][0]) * 1000, ev[k][1]) for k in range(1, len(ev))]
    a2.scatter([r[0] for r in rr], [r[1] for r in rr],
               c=["#ee7e71" if r[2] == "P" else "#64a583" for r in rr], s=18)
    a2.set_ylabel("RR [ms]")
    a2.set_xlabel("Time [s]")
    fig.tight_layout()
    fig.savefig(f.with_suffix(".png"), dpi=130)
    print("preview ->", f.with_suffix(".png"))


if __name__ == "__main__":
    main()
