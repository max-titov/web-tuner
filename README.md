# Web Tuner

The XIAO ESP32-C3 plays one of five 240 × 240 Web Tuner Staging scenes on the round display. The LCD uses GC9A01 rotation 3 and 60% backlight PWM. The antenna uses D0, so keep the round display’s A0 battery-monitor switch off.

| Channel | Peak signal in ticks | Scene |
| --- | ---: | --- |
| 1 | 1500–1699 | Seismograph |
| 2 | 1700–2599 | Pier 39 sea lions |
| 3 | 2600–5099 | Picture of the Day |
| 4 | 5100–7599 | Album Anniversaries |
| 5 | 7600+ | Wikipedia Edits |

The tuner opens after a 500 ms hold above its wake threshold. It uses 1400 ticks as the starting threshold for the 1350-tick resting reading and raises the wake and release thresholds if the antenna’s resting reading drifts upward. The selected channel keeps playing during the hold. The tuner previews the channel reached by the gesture’s peak and commits it after three readings within the release threshold. A peak below 1500 returns to the current channel. The dial starts on channel 1. The Mac relay keeps all five scenes ready while the dial fetches its selected channel.

## Wi-Fi setup

If the dial has saved Wi-Fi credentials, it uses them at boot. Otherwise, join **Web Tuner** using the password on the display and open **192.168.4.1**. Enter the network name and password for your 2.4 GHz Wi-Fi. Over USB serial, `status` shows the current channel and `wifi-reset` returns to Wi-Fi setup.

## Mac relay

Start the [Web Tuner Staging server](staging/README.md) on port 8805. Start the relay from this directory after installing its dependencies. Substitute the Mac’s LAN IP if it changes.

```sh
cd relay
npm install
npm start -- 192.168.4.95
```

The relay needs Google Chrome and serves RGB565 frames on port 8806. Its `scenes.json` retains the dial’s seismograph layout and sea lion crop. The other scenes use their Web Tuner Staging defaults. If the Mac’s LAN address changes, update the scene URLs in `firmware/WebTuner/WebTuner.ino`.

## Firmware

Open `firmware/WebTuner/WebTuner.ino` with Espressif’s Arduino ESP32 core **3.0.5**, GFX Library for Arduino **1.4.9**, and the **XIAO_ESP32C3** board with USB CDC enabled. Leave flash erase disabled to preserve saved Wi-Fi credentials.
