# How it works

## Pins

| Part | Pin | Role |
|---|---|---|
| Simulated heart | GPIO 25 (DAC) | plays a 350-point ECG |
| Sensing | GPIO 34 (ADC) | reads the ECG back through a wire from GPIO 25 |
| Pulse | GPIO 23, red LED on 19 | 1 ms pulse, LED on for 40 ms |
| Sensed beat | GPIO 18, LED | on for 60 ms |
| Alarm | GPIO 21, LED | fast heart, pause, flat signal, battery |
| Battery | GPIO 39 (ADC) | warning under 3.5 V, safe mode under 3.3 V |

A hardware timer interrupts every 100 µs. It keeps the clock, plays the heart and ends the pulse. A FreeRTOS task wakes every 2 ms to sense and decide. A watchdog restarts the board if that task or the main loop stops for 1 second.

## Pacing rule (VVI)

```mermaid
stateDiagram-v2
    Listening --> Sensed: signal crosses the threshold
    Listening --> Paced: 60000 / rate ms without a beat
    Sensed --> Refractory: no pulse
    Paced --> Refractory: 1 ms pulse
    Refractory --> Listening: after 250 ms
```

During the refractory period the signal is ignored, so a pulse or a T wave is never counted as a beat. VOO paces at a fixed rate. OOO only watches.

## Dual chamber (Wokwi)

Each lead is read during its phase. Above the threshold, the chamber beat on its own. Below it, the pacemaker sends a 50 ms pulse, long enough to see on the LED.

| Mode | Paces | One cycle |
|---|---|---|
| AAI | atrium | one phase of 60000 / rate ms |
| VVI | ventricle | one phase of 60000 / rate ms |
| DDD | both | atrium, then ventricle after the AV delay (150 ms) |

| Wokwi part | Pin |
|---|---|
| Atrium knob, ventricle knob | D34, D35 |
| Atrium pulse, ventricle pulse | D21, D19 |
| Own beat | D18 |
| Mode button | D4 |

## Messages

| Source | How |
|---|---|
| Board's own Wi-Fi (WPA2) | `GET /api/etat` and `/api/ecg`, `POST /api/config` |
| USB | text commands at 115200 baud, `aide` lists them |
| Internet | MQTT topics `etat`, `ecg`, `en_ligne`, `cmd` and `reponse` under `um6ss/pacemaker/<id>` |

Settings are checked on the board, whatever the source. Over the internet, the full firmware accepts only changes to the simulated heart and battery. The Wokwi version accepts every setting, for the demo.

The names of the commands and messages are in French, and so are the comments in the firmware.

## Folders

```
public/                the website, with the monitor in public/monitor/
firmware/pacemaker/    the full firmware
firmware/etapes/       the firmware built step by step, used by the tests
firmware/wokwi_modes/  the dual-chamber version
firmware/demo/         builds the monitor page and the recorded traces
firmware/test_pc/      the tests
scripts/               takes the pictures
```
