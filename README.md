<div align="center">

<img src="public/assets/logo.svg" width="88" alt="">

# Pacemaker

It paces only when the heart doesn't.<br>
A working model on an ESP32, with a live web monitor.

**[Open it in your browser](https://pacemaker.oumayma.workers.dev)**

<p>
<img src="https://img.shields.io/badge/C%2B%2B-d91f3f?logo=cplusplus&amp;logoColor=white" alt="C++">
<img src="https://img.shields.io/badge/JavaScript-d91f3f?logo=javascript&amp;logoColor=white" alt="JavaScript">
<img src="https://img.shields.io/badge/Python-d91f3f?logo=python&amp;logoColor=white" alt="Python">
<img src="https://img.shields.io/badge/ESP32-d91f3f?logo=espressif&amp;logoColor=white" alt="ESP32">
<img src="https://img.shields.io/badge/Arduino-d91f3f?logo=arduino&amp;logoColor=white" alt="Arduino">
<img src="https://img.shields.io/badge/FreeRTOS-d91f3f" alt="FreeRTOS">
<img src="https://img.shields.io/badge/MQTT-d91f3f?logo=mqtt&amp;logoColor=white" alt="MQTT">
<img src="https://img.shields.io/badge/ThingSpeak-d91f3f" alt="ThingSpeak">
<img src="https://img.shields.io/badge/Cloudflare-d91f3f?logo=cloudflare&amp;logoColor=white" alt="Cloudflare">
</p>

</div>

<!-- WHY: two or three sentences from Oumayma go here. Why this project? -->

<a href="https://pacemaker.oumayma.workers.dev"><img src="docs/images/demo.webp" width="100%" alt="The live monitor: a heart that misses beats, a silent one, a racing one that sets off the alarm, a healthy one, then the dual-chamber mode"></a>

A pacemaker reads the heart's signal all the time and only sends a small pulse when a beat is missing. This
project does that with a simulated heart, and the web page shows the signal and the pulses live.

> [!IMPORTANT]
> This is a teaching model. It must never be connected to a person.

## Detecting a missing beat

<img src="docs/images/timer.webp" width="100%" alt="An ECG drawn live next to a one-second timer. Each beat starts the timer again. When one second passes without a beat, the pacemaker sends a pulse">

The ESP32 reads the heart's signal 500 times a second, and every beat starts a timer again. After one second
without a beat, it sends a 1 ms pulse. Then it ignores the signal for 250 ms, so the
same beat is never counted twice.

If the code ever freezes, a watchdog restarts the board.

## Four simulated hearts

<img src="docs/images/hearts.webp" width="100%" alt="Six seconds of four hearts. The healthy one gets no pulse, the one that misses beats gets two, the slow and the silent ones get six each">

These are six seconds of four simulated hearts, traced by the pacing code itself. Each yellow line is a
pulse. The healthy heart gets none, and the silent one gets a pulse for every beat.

In the [monitor](https://pacemaker.oumayma.workers.dev/monitor/) you can also try a racing heart, which
sets off an alarm, and an empty battery, which switches the board to a fixed safe mode.

## Pacing one or two chambers

<img src="docs/images/board.webp" width="100%" alt="The dual-chamber board in its three modes. With the knobs turned down, the red lights show the pulses. With the knobs turned up, the green light shows the heart's own beats">

A second version paces the atrium, the ventricle, or both. Each knob plays one side of the heart. When it
is turned down, the pacemaker takes over. When it is turned up, the pacemaker stops pacing that side.
[Run it on Wokwi](https://wokwi.com/projects/483018657131666433), an online ESP32 simulator, with nothing
to install.

## How it works

```mermaid
flowchart LR
    A[Simulated heart] -->|ECG| B[ESP32<br>sense, decide, pace]
    B -->|pulse| A
    B -->|Wi-Fi, USB or MQTT| C[Live monitor]
    B -->|history| D[ThingSpeak]
```

The simulated heart and the pacemaker run on the same ESP32, linked by one wire.
[See the pins, pacing rules and messages](docs/how-it-works.md).

| Part | Made with |
|:--|:--|
| Languages | C++, JavaScript, Python, HTML, CSS |
| Board | ESP32 DevKit V1 |
| Firmware | Arduino core for ESP32, FreeRTOS, PubSubClient |
| Connections | Wi-Fi, USB, MQTT, ThingSpeak |
| Simulation | [Wokwi](https://wokwi.com/projects/483018657131666433), an online ESP32 simulator |
| Website | HTML, CSS and JavaScript without a framework, hosted on Cloudflare |
| Tests | Python and g++ for the firmware, Node.js for the simulation |

## Is it correct?

| Tested | On | Result |
|:--|:--|:--|
| Sensing, pacing and pulse width | Computer | 13 of 13 checks pass |
| AAI, VVI and DDD | Simulated ESP32 | Behave as expected |
| Restart after a freeze | Simulated ESP32 | 0.8 to 1.0 s |
| Settings sent over the internet | Simulated ESP32 | Applied in 0.5 to 1 s |

The pulse, the full signal chain and the power use have not been measured on a physical board yet.

## Run it yourself

Without a board, open the [live monitor](https://pacemaker.oumayma.workers.dev/monitor/) or the
[Wokwi project](https://wokwi.com/projects/483018657131666433).

With an ESP32, Arduino IDE 2, the ESP32 core 3.x and the PubSubClient library:

1. Connect GPIO 25 to GPIO 34 with a wire.
2. Copy `firmware/pacemaker/secrets.exemple.h` to `secrets.h` in the same folder, and fill in your
   Wi-Fi and passwords. Git ignores this file.
3. Upload `firmware/pacemaker/pacemaker.ino` to an "ESP32 Dev Module".

<details>
<summary>Run the tests and the website on your computer</summary>

```bash
python firmware/test_pc/lancer_tests.py     # the pacing code, needs g++
node firmware/test_pc/test_simulator.js     # the simulation used on the website
python firmware/demo/construire_demo.py     # rebuilds the monitor page
npx serve public                            # opens the website
```

</details>

## Project structure

| Folder | Content |
|:--|:--|
| `firmware/pacemaker/` | The full firmware and the monitor page |
| `firmware/etapes/` | The firmware built step by step |
| `firmware/wokwi_modes/` | The dual-chamber version |
| `firmware/demo/` | The browser simulation |
| `firmware/test_pc/` | Automated tests |
| `public/` | The website |
| `docs/` | Pins, pacing rules and messages |

## Credits

Made by **Oumayma Nasslahsen** and **Frédy-Guélor Mve Oyono**, biomedical engineering students at the
École Supérieure Mohammed VI d’Ingénieurs en Sciences de la Santé, Rabat. Supervised by **Pr. Atman Jbari**.

The board and knob drawings come from [Wokwi Elements](https://github.com/wokwi/wokwi-elements), under
the MIT License.
