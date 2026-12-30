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
    Listening --> Sensed: a beat is sensed
    Listening --> Paced: 60000 / rate ms without a beat
    Sensed --> Refractory: no pulse
    Paced --> Refractory: 1 ms pulse
    Refractory --> Listening: after 250 ms
```

During the refractory period the signal is ignored, so a pulse or a T wave is never counted as a beat. VOO paces at a fixed rate. OOO only watches.

## Sensing

The same code, `firmware/pacemaker/detection.h`, runs on the board and in the tests. Every 2 ms:

1. Take the change of the signal over 20 ms, without its sign, so that beats pointing down count too.
2. Average it over 32 ms. A beat is steep, while a T wave and a drifting baseline are not.
3. Compare it with the threshold. After the refractory period this is 60% of the usual beat. It falls to 20% in 500 ms, and never below 100 ADC units per 20 ms.

The usual beat is updated by a quarter at each sensed beat, and one very large beat counts for at most twice the usual one. `seuil_auto 0` goes back to the fixed threshold.

### Results on real ECGs

The [MIT-BIH Arrhythmia Database](https://physionet.org/content/mitdb/1.0.0/) (Moody and Mark, 2001) has 48 half-hour recordings with every beat marked. The rules were written before the first run:

- The first lead of each recording, with ±5 mV over the 4096 levels of the ADC.
- A beat is found if the detection is within 150 ms of the mark. The first 5 minutes and ventricular flutter are left out, as in the ANSI/AAMI EC57 standard.
- Both thresholds were tuned on the same 22 recordings, and scored on 22 others ([de Chazal et al., 2004](https://pubmed.ncbi.nlm.nih.gov/15248536/)). The 4 patients who already had a pacemaker are scored apart.

| Recordings | Threshold | Beats | Missed | False | Sensitivity | Positive predictive value |
|---|---|---|---|---|---|---|
| 22 scored | Fixed at 2500, as before | 41,515 | 16,677 | 202 | 59.83% | 99.19% |
| 22 scored | Fixed at 2200, the best one | 41,515 | 4,398 | 3,282 | 89.41% | 91.88% |
| 22 scored | Adaptive | 41,515 | 61 | 187 | 99.85% | 99.55% |
| 4 with a pacemaker | Fixed at 2500, as before | 7,307 | 3,602 | 720 | 50.70% | 83.73% |
| 4 with a pacemaker | Fixed at 2200, the best one | 7,307 | 67 | 2,319 | 99.08% | 75.74% |
| 4 with a pacemaker | Adaptive | 7,307 | 6 | 36 | 99.92% | 99.51% |

Recording 105, which is noisy, gives 120 of the 187 false detections. The results for each patient are in `firmware/tests/real_ecg.json`.

### Limits

- These ECGs were recorded on the skin. A real pacemaker senses inside the heart, where the signal is different.
- The recordings were played to the code on a computer, not to the pins of a board.
- The fixed threshold depends on how the signal is amplified. Another gain would change its score.
- A beat less steep than a fifth of the usual one is missed. A false detection can delay a pulse by one interval.
- The simulation on the website still uses the fixed threshold.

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

The commands, topics and JSON fields keep the French names of the first version, so boards already programmed still work with the website: `etat` is the state, `reponse` the answer, `en_ligne` online, `coeur` the heart rate, `seuil` the threshold, `sauver` save.

## Folders

```
public/                       the website, with the monitor in public/monitor/
firmware/pacemaker/           the full firmware
firmware/steps/               the firmware built step by step, used by the tests
firmware/wokwi_dual_chamber/  the dual-chamber version
firmware/demo/                builds the monitor page
firmware/tests/               the tests
tools/                        bench tests, recordings and the ThingSpeak gateway
scripts/                      takes the pictures
```
