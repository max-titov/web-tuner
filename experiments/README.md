# Headless ESP32-S3 trial

The trial accepts a channel name over USB. The S3 makes the internet requests over its own Wi-Fi and renders into a 240 × 240 RGB565 buffer. The Mac passes in the current time so TLS can work immediately after boot, asks for a frame, checks the byte count and CRC32, and converts the returned pixels into a PNG. You can inspect the actual output without connecting a display.

## Flash and connect

1. Open `NativeTrial/NativeTrial.ino` in Arduino IDE. Install Espressif's ESP32 core 3.0.5 and GFX Library for Arduino 1.4.9. The latter provides the caption font. For the USB JTAG/serial S3 trial board select **ESP32S3 Dev Module**, hardware CDC/JTAG, USB CDC on boot enabled, DIO flash and OPI PSRAM. Set the PSRAM option to match your board. The sketch also attempts to allocate its frame in internal RAM when external RAM is unavailable.
2. Select the S3 USB serial port and upload. Close Arduino Serial Monitor before opening the Python helper. Install pyserial in a Python environment (`python3 -m pip install pyserial`).
3. Run the commands below from this directory, replacing the example port with the one that appears when the board is plugged in. `wifi` serves a temporary form on this Mac's loopback interface and prints its address. Submit a 2.4 GHz network and password in your browser. The helper sends them to the ESP over USB. Firmware begins by trying the board's saved station settings, so this step is only needed when status shows `setup-needed`.

```sh
python3 verify.py /dev/cu.usbmodem2101 status
python3 verify.py /dev/cu.usbmodem2101 wifi
python3 verify.py /dev/cu.usbmodem2101 photo --out /tmp/web-tuner-photo.png
```

Other run names are `seismic`, `camera`, `albums`, and `edits`. Each run fetches current source data. A channel that cannot fetch or draw its source reports a failure. The helper writes a new image only after the board reports success and its RGB565 output verifies. The seismograph first tries the live SeedLink stream on TCP 18000. If that connection fails, it requests the latest 30-second miniSEED window for the same station over HTTPS. Both paths check sample continuity and age. Both a Wi-Fi connection and upstream internet access are needed. The photo and cover-art routines use the ESP ROM baseline JPEG decoder, so a source format such as PNG or progressive JPEG can fail. The default camera build renders the publisher's updating JPEG. The [optional H.264 build and motion benchmark](NativeTrial/CAMERA.md) can decode the camera's video on a board with sufficient PSRAM.

This sketch uses no LCD or antenna pins. It tests the network, decoding, and rendering workload independently of the production dial. Before migrating a successful channel into the C3 firmware, measure its memory usage there while the antenna, display, and Wi-Fi tasks are running.

## Autonomous playback

After connecting once, use `python3 verify.py PORT auto --channel cycle` to cycle all five channels, or replace `cycle` with one channel name to refresh only that channel. The S3 saves the choice in flash and resumes after boot once Wi-Fi and network time are ready. It can run from a charger with the Mac shut down. Use `status` to read the frame sequence counter and `capture --out /tmp/current.png` to export the most recent frame. Running `capture` does not trigger a source fetch. `auto --channel off` returns to single-shot operation.

Single-channel seismic, camera snapshot and edit modes wait 15 seconds between completed fetches. Successful H.264 camera keyframes in the optional decoder build use a 2.2-second pause. Single-channel photo and album modes wait 60 seconds. Cycle mode pauses 12 seconds on each completed attempt. A network timeout or slow source adds to this interval. Commands are processed between fetches.

## Verify a whole pass

```sh
python3 verify.py PORT all --out /tmp/tuner-frames
python3 verify.py PORT auto --channel cycle
python3 verify.py PORT watch --frames 5 --out /tmp/tuner-cycle
```

`all` requests each channel once and retries any failed source once after the other channels. `watch` observes the ESP's scheduler without setting the time or asking it to run a channel. It writes a numbered PNG for each successful autonomous frame. On this Mac, opening native USB serial briefly reboots the S3. The saved mode and network survive that reset.

The physical test S3 reported 8 MiB of flash and 8 MiB of PSRAM. Its enhanced video build uses the generic ESP32S3 Dev Module profile, USB CDC on boot, hardware CDC/JTAG, DIO flash, 4 MiB configured flash layout, OPI PSRAM and Minimal SPIFFS. Both the application and the rest of the configured partitions fit within the first 4 MiB. See [camera build and diagnostics](NativeTrial/CAMERA.md) for the optional decoder. `all --with-motion` additionally exercises the motion benchmark.

## Physical test on November 27, 2026

An ESP32-S3 with 8 MiB of PSRAM and 8 MiB of flash resumed the saved cycle after resetting, obtained network time, and fetched all five channels using its own Wi-Fi. The USB observer received 115,200 bytes per frame and checked the board's CRC32 before writing each PNG.

| Channel | What the board fetched and drew |
| --- | --- |
| Seismograph | Two consecutive live SeedLink records at 100 samples/s from Marin County station BK.MCCM.00.HHZ. The graph uses a fixed vertical scale and shows peak ground velocity. |
| Pier 39 | The optional decoder produced a 240 × 240 crop from a real 640 × 360 H.264 keyframe. The publisher's 1280 × 720 JPEG also decoded on the S3. |
| Picture of the Day | The S3 looked up the current Commons selection and decoded its JPEG thumbnail. |
| Album anniversaries | The S3 matched the San Francisco calendar date, retrieved cover art, and drew the release title, artist, and year. |
| Wikipedia edits | The S3 requested recent human edits to English articles, selected an article with a free lead image, and drew the image and page title. |

The test used USB to read the finished pixels. LCD wiring, antenna calibration and the smaller memory budget of the gifted C3 require a separate on-device check.
