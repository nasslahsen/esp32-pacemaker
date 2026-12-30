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

<a href="https://pacemaker.oumayma.workers.dev"><img src="docs/images/demo.webp" width="100%" alt="The live monitor: a heart that misses beats, a silent one, a racing one that sets off the alarm, a healthy one, then the dual-chamber mode"></a>

A pacemaker reads the heart's signal all the time and only sends a small pulse when a beat is missing. This
project does that with a simulated heart, and the web page shows the signal and the pulses live.

> [!IMPORTANT]
> This is a teaching model. It must never be connected to a person.

## Detecting a missing beat

<img src="docs/images/timer.webp" width="100%" alt="An ECG drawn live next to a one-second timer. Each beat starts the timer again. When one second passes without a beat, the pacemaker sends a pulse">

The ESP32 reads the heart's signal 500 times a second, and every beat starts a timer again. After one second
without a beat, it sends a 1 ms pulse. Then it ignores the signal for 250 ms, so the same beat is never
counted twice.

If the code ever freezes, a watchdog restarts the board.

## Sensing real patients

<img src="docs/images/sensing.webp" width="100%" alt="Eight seconds of a real ECG, twice. The fixed threshold sits just above the beats and finds 0 of 10. The adaptive one finds 10 of 10">

These are eight seconds from a real patient. A fixed threshold works on the simulated heart, whose beats are all
the same height, but it misses smaller ones, and then the pacemaker paces a heart that doesn't need it. So the
threshold now follows each patient: it measures how steep the usual beat is, starts at 60% of that after each
beat, and falls to 20% while it waits for the next one.

Both were scored on the [MIT-BIH Arrhythmia Database](https://physionet.org/content/mitdb/1.0.0/), where
cardiologists marked every beat. The settings were chosen on 22 recordings, and these results are from 22 others.

| Threshold | Real beats found | Detections that are real beats |
|:--|:--|:--|
| Fixed, as before | 59.8% | 99.2% |
| Fixed, best setting | 89.4% | 91.9% |
| **Adaptive** | **99.9%** | **99.5%** |

That is 61 beats missed and 187 false detections in 41,515 beats, most of the false ones in a single noisy
recording. [See how it was measured, and its limits](docs/how-it-works.md#sensing).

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
| Tests | Python and g++ for the firmware, Node.js for the simulation, GitHub Actions |

## Is it correct?

| Tested | On | Result |
|:--|:--|:--|
| Sensing, pacing and pulse width | The full firmware, on a computer | 29 of 29 checks pass |
| Finding beats | 22 real ECG recordings, on a computer | 99.9% found |
| AAI, VVI and DDD | Simulated ESP32 | Behave as expected |
| Restart after a freeze | Simulated ESP32 | 0.8 to 1.0 s |
| Settings sent over the internet | Simulated ESP32 | Applied in 0.5 to 1 s |

The pulse, the full signal chain and the power use have not been measured on a physical board yet.

## Run it yourself

Without a board, open the [live monitor](https://pacemaker.oumayma.workers.dev/monitor/) or the
[Wokwi project](https://wokwi.com/projects/483018657131666433).

With an ESP32, Arduino IDE 2, the ESP32 core 3.x and the PubSubClient library:

1. Connect GPIO 25 to GPIO 34 with a wire.
2. Copy `firmware/pacemaker/secrets.example.h` to `secrets.h` in the same folder, and fill in your
   Wi-Fi and passwords. Git ignores this file.
3. Upload `firmware/pacemaker/pacemaker.ino` to an "ESP32 Dev Module".

<details>
<summary>Run the tests and the website on your computer</summary>

```bash
python firmware/tests/run_tests.py          # the pacing code, needs g++
python firmware/tests/test_detection.py     # the adaptive threshold, needs g++ and NumPy
python firmware/tests/real_ecg.py mitdb     # the results on real ECGs, with the database in mitdb/
node firmware/tests/test_simulator.js       # the simulation used on the website
python firmware/demo/build_monitor.py       # rebuilds the monitor page
npx serve public                            # opens the website
```

</details>

## Project structure

| Folder | Content |
|:--|:--|
| `firmware/pacemaker/` | The full firmware and the monitor page |
| `firmware/steps/` | The firmware built step by step |
| `firmware/wokwi_dual_chamber/` | The dual-chamber version |
| `firmware/demo/` | The browser simulation |
| `firmware/tests/` | Automated tests |
| `tools/` | Bench tests, recordings and the ThingSpeak gateway |
| `public/` | The website |
| `docs/` | Pins, pacing rules and messages |

## Credits

Made by **Oumayma Nasslahsen** and **Frédy-Guélor Mve Oyono**, biomedical engineering students at the
École Supérieure Mohammed VI d’Ingénieurs en Sciences de la Santé, Rabat. Supervised by **Pr. Atman Jbari**.

The board and knob drawings come from [Wokwi Elements](https://github.com/wokwi/wokwi-elements), under
the MIT License.
