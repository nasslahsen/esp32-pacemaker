"""Bench tests with a real ESP32 board plugged in over USB.

    python tools/bench.py port            finds the port of the board
    python tools/bench.py upload          builds and uploads the program (arduino-cli)
    python tools/bench.py check           state of the board and of its network
    python tools/bench.py traces          records a normal, a slow and a blocked heart
    python tools/bench.py scope           sets the heart to 40 bpm for the oscilloscope
    python tools/bench.py alarms          goes through the alarms, one key press per step
    python tools/bench.py watchdog        freezes the board and times the restart
    python tools/bench.py cmd "coeur 75"  sends a command and prints the answer

The port is found on its own, or given with --port COM5. Close the serial monitor of
Arduino IDE first, since only one program can use the port. Every answer of the board is
also added to data/bench_log.txt. Needs pyserial, and matplotlib for the traces.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path

import serial
from serial.tools import list_ports

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
LOG = ROOT / "data" / "bench_log.txt"
IDE_CLI = r"C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
CLI = os.environ.get("ARDUINO_CLI") or shutil.which("arduino-cli") or IDE_CLI
USB_CHIPS = {0x10C4: "CP210x", 0x1A86: "CH340", 0x0403: "FTDI", 0x303A: "Espressif"}

SCENARIOS = [  # (title, name of the CSV, commands)
    ("Normal heart at 75 bpm", "normal", ["coeur 75"]),
    ("Slow heart at 40 bpm", "bradycardia", ["coeur 40"]),
    ("Heart block", "block", ["coeur 70", "mode_coeur bloc"]),
]


def log(text):
    LOG.parent.mkdir(exist_ok=True)
    with open(LOG, "a", encoding="utf-8") as f:
        f.write(text.rstrip() + "\n")


def find_port(forced=None):
    if forced:
        return forced
    ports = list(list_ports.comports())
    boards = [p for p in ports if p.vid in USB_CHIPS]
    if len(boards) == 1:
        return boards[0].device
    if not ports:
        sys.exit("No serial port. Check the cable (data, not only power) and the CP210x or CH340 driver.")
    print("Several ports are possible, run again with --port:")
    for p in ports:
        print(f"  {p.device}  {p.description}")
    sys.exit(1)


def open_port(port):
    """Opens the port without restarting the board (DTR and RTS at rest)."""
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, 115200, 0.2
    s.dtr = s.rts = False
    try:
        s.open()
    except serial.SerialException as e:
        sys.exit(f"Port {port} is busy or missing ({e}). Close the serial monitor of Arduino IDE.")
    time.sleep(0.3)
    s.reset_input_buffer()
    return s


def is_trace(line):
    return line.count(",") == 2 and line[:1].isdigit()     # trace line t,adc,evt


def send(s, command, wait=0.6):
    s.write((command + "\n").encode())
    end, lines = time.time() + wait, []
    while time.time() < end:
        line = s.readline().decode(errors="ignore").rstrip()
        if line and not is_trace(line):
            lines.append(line)
    print(f"> {command}")
    for line in lines:
        print("  " + line)
    log(f"> {command}\n" + "\n".join("  " + line for line in lines))
    return lines


def heading(title):
    print(f"\n=== {title} ===")
    log(f"\n=== {title} ({datetime.now():%Y-%m-%d %H:%M:%S}) ===")


# --- actions ---------------------------------------------------------------

def do_port(a):
    for p in list_ports.comports():
        chip = USB_CHIPS.get(p.vid, "")
        print(f"{p.device}  {p.description}  {'<- ESP32 board (' + chip + ')' if chip else ''}")
    print("Port used:", find_port(a.port))


def do_upload(a):
    port = find_port(a.port)
    print(f"Building and uploading to {port} (about 1 min)...")
    r = subprocess.run([CLI, "compile", "--upload", "-p", port, "--fqbn", "esp32:esp32:esp32",
                        str(ROOT / "firmware" / "pacemaker")])
    if r.returncode:
        sys.exit("Failed. If it stays on \"Connecting...\", try again while holding BOOT.")
    print("Uploaded. Next: python tools/bench.py check")


def do_check(a):
    s = open_port(find_port(a.port))
    heading("Check")
    send(s, "etat")
    send(s, "reseau", 1.0)
    print("\nExpected: WiFi connected, MQTT connected, ThingSpeak code 200.")
    print("The WiFi can take 10 to 20 s after start-up. Run this again if needed.")


def do_traces(a):
    port = find_port(a.port)
    for title, name, commands in SCENARIOS:
        heading(title)
        args = [sys.executable, str(HERE / "record_traces.py"), "--port", port,
                "--scenario", name, "--duration", "10"]
        for c in commands:
            args += ["--cmd", c]
        if subprocess.run(args).returncode:
            sys.exit(f"{title}: failed, see the message above.")
        s = open_port(port)
        send(s, "etat")
        s.close()
    s = open_port(port)
    send(s, "mode_coeur normal")
    send(s, "coeur 75")
    s.close()
    print("\nDone. See data/traces_*.png.")


def do_scope(a):
    s = open_port(find_port(a.port))
    heading("Oscilloscope")
    send(s, "mode_coeur normal")
    send(s, "coeur 40")
    print("\nChannel 1 = GPIO 25 (ECG), channel 2 = GPIO 23 (pulses), ground on GND.")
    print("Read the period (1000 ms expected) and the length of a pulse (1 ms expected).")
    for q in ["Measured period [ms]: ", "Measured pulse length [ms]: "]:
        log(q + input(q))
    send(s, "coeur 75")


def do_alarms(a):
    s = open_port(find_port(a.port))
    heading("Alarms")
    steps = [
        (["mode_coeur debranche"], "Yellow LED on, signal alarm on the dashboard?"),
        (["mode_coeur normal", "batterie 3400"], "Yellow LED blinking (battery low)?"),
        (["batterie 3200"], "Safe mode VVI 60 (battery at end of life)?"),
        (["freq 80"], "Command refused?"),
        (["batterie 3900"], "Back to normal?"),
    ]
    for commands, question in steps:
        for c in commands:
            send(s, c)
        r = input(f"  {question} (y/n, Enter = yes) ").strip().lower() or "y"
        log(f"  {question} -> {r}")


def do_watchdog(a):
    s = open_port(find_port(a.port))
    heading("Watchdog")
    s.write(b"bloquer\n")
    t0 = time.time()
    log("> bloquer")
    while time.time() < t0 + 15:
        line = s.readline().decode(errors="ignore").rstrip()
        if not line or is_trace(line):
            continue
        dt = time.time() - t0
        print(f"[{dt:5.2f} s] {line}")
        log(f"  [{dt:5.2f} s] {line}")
        if "cause" in line:
            end = time.time() + 2
            while time.time() < end:
                line = s.readline().decode(errors="ignore").rstrip()
                if line.startswith("#") and "restart" in line:
                    print(f"        {line}")
                    log(f"        {line}")
            print(f"\nRestarted after {dt:.1f} s (about 3 s expected).")
            log(f"  Time before restart: {dt:.1f} s")
            return
    print("No restart seen in 15 s. Check that the program is on the board.")


def do_cmd(a):
    s = open_port(find_port(a.port))
    heading("Command")
    for c in a.text:
        send(s, c, 1.0)


ACTIONS = {"port": do_port, "upload": do_upload, "check": do_check, "traces": do_traces,
           "scope": do_scope, "alarms": do_alarms, "watchdog": do_watchdog, "cmd": do_cmd}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=ACTIONS)
    ap.add_argument("text", nargs="*", help="commands for cmd")
    ap.add_argument("--port")
    a = ap.parse_args()
    ACTIONS[a.action](a)


if __name__ == "__main__":
    main()
