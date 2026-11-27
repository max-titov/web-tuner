# Web Tuner

A five-channel internet dial for the Seeed XIAO ESP32-C3 and 240 × 240 Round Display. Touching the wire on D0 changes channels. The Mac fetches live sources and renders them in Chrome. The dial requests the selected channel over local Wi-Fi. Both devices need power, and the Mac must stay awake.

## Run the five channels on a Mac

Install Google Chrome, Node.js 20 or later (with npm), and Python 3. From the root of this checkout run the following commands.

```sh
npm ci --prefix relay
python3 start-mac.py
```

Leave the terminal running. Open the [staging website](http://127.0.0.1:8805/) on the Mac to try the five scenes and adjust their layouts. The launcher prints the **Mac relay IP**. If the address belongs to a VPN or another interface, use `python3 start-mac.py --ip <Mac-Wi-Fi-IPv4>`. If macOS asks about incoming connections, allow Node on the local network. Plug the Mac into power for continuous use. To keep it awake while running the relay, launch it with `caffeinate -i python3 start-mac.py`.

Open `http://<Mac-relay-IP>:8806/preview.png` on another device on the same Wi-Fi. A strip of five scenes verifies that the Mac is reachable. Each live scene has its own endpoint. A picture in the strip alone does not prove every feed is live.

## Set up the gifted dial

The original firmware points at the maker's Mac. **Install the firmware in this repository once over USB** to choose a different relay in setup. Its first boot asks for the network and relay together. For the gifted board choose **XIAO_ESP32C3**, Espressif Arduino ESP32 core **3.0.5**, **GFX Library for Arduino 1.4.9**, USB CDC enabled, and leave flash erase disabled. Open `firmware/WebTuner/WebTuner.ino` in Arduino IDE, select its USB port, and upload. The hardware assumptions are the Seeed Round Display, D6 backlight and a D0 wire with the display's A0 battery-monitor switch off.

1. Join the dial's **Web Tuner** Wi-Fi with the password on its screen. Open **http://192.168.4.1** in a browser on that device.
2. Enter the recipient's **2.4 GHz Wi-Fi** name and password and the **Mac relay IP** printed by the launcher. The Mac and dial must be able to reach one another on the LAN.
3. A failed join returns to setup after about 20 seconds. Settings are saved only after the dial joins Wi-Fi. A wrong relay IP can still be saved. Five quick taps on the round touchscreen within three seconds reopen setup, including while waiting for frames. A router DHCP reservation for the Mac keeps the relay IP stable.

## Diagnose a blank or stalled channel

- **Connecting to Wi-Fi** means the network join is in progress. On timeout, reconnect to the setup network and open the setup page again.
- **Waiting for stream** means Wi-Fi joined. Verify the address, Mac power, firewall, and the preview from a second device. Guest Wi-Fi can isolate clients. HTTP 503 for one scene means its upstream feed is still warming up or unavailable. The other channels can keep working.
- Over USB, open Serial Monitor at **115200**, with a newline ending. Send `status` for the relay IP, frame count, display state, antenna ticks, idle estimate and thresholds. Send `wifi-reset` to forget saved settings and reopen setup. The setup password appears in serial output during provisioning, so redact it before sharing logs.
- To check an individual channel, substitute the Mac's address for `MAC_IP` below. A fresh full frame returns **HTTP 200 and 115200 bytes** (240 × 240 × two bytes). The five filenames are `seismograph`, `sea-lions`, `picture-of-the-day`, `album-anniversaries`, and `wikipedia-edits`.

```sh
curl -sS -o /dev/null -w '%{http_code} %{size_download}\n' http://MAC_IP:8806/sea-lions.rgb565
```

## Measure the antenna

The number below the tuning waveform is the current charge time in **CPU ticks**. The channel label follows the **peak** for the current gesture. During release the number can fall while the label holds its selection. To measure idle without opening the tuner, leave the wire untouched and send `status` repeatedly over serial while online. Record the ordinary idle range, then the peaks for several gestures. Also try the final enclosure and power supply. USB grounding can affect the reading.

For the original unit the idle reading was around 1350. The tuner opens after 500 ms above its wake threshold (initially 1400). It commits after three samples at or below release. From low to high, the peak thresholds are 1500 for the seismograph, 1700 for sea lions, 2600 for the daily photo, 5100 for album anniversaries, and 7600 for English Wikipedia edits. Below the first threshold the dial keeps its current channel. Small idle changes adjust wake and release automatically. If idle reaches the first channel or some channels are unreachable, use measured resting and gesture ranges to adjust `firmware/WebTuner/TunerSelection.h` and rebuild for that board.

## Project layout

- `firmware/WebTuner/` contains the production XIAO ESP32-C3 sketch and antenna thresholds.
- `staging/` contains the browser editor, display-only pages, recorded seismic replay and decoder license. Browser controls save to the current browser profile. The relay uses its own Chrome session and loads its seismograph settings and sea-lion crop from `relay/scenes.json`.
- `relay/` contains the Chrome capture process and RGB565 server. Only the staging site binds to loopback. The relay listens on the chosen LAN address.
- `hardware/` contains the assembled Desk Alien STEP and the enclosure, bezel, display bracket, and leg STLs. Print three legs. This is the 8.5 mm display-stack design. The mechanical reference model uses an S3 outline, while the gifted firmware targets a C3.
- `web/` is the original standalone browser grid. Run `node web/server.mjs` and open [the grid](http://127.0.0.1:8807/). It also includes earlier channel ideas. The physical dial uses the five pages in `staging/`.

## Try the channels directly on an ESP32-S3

The [headless S3 trial](experiments/README.md) fetches internet sources on the board, draws frames in RAM, and lets you inspect them as PNGs over USB. It is a separate sketch for evaluating what can run without the Mac relay. The five-channel production sketch above still targets the gifted XIAO ESP32-C3 and its round display.
