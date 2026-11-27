# Set up the gifted Web Tuner

The recipient has the only available C3 dial. Its installed firmware expects a Mac relay. The work below turns it into a standalone device. The [headless S3 trial](experiments/README.md) is a working reference for all five sources.

At the recipient’s place, the dial showed **“Waiting for stream.”** The installed firmware shows that message after it joins Wi-Fi and while it is waiting for frames. It was configured to fetch those frames from the maker’s Mac on the original local network. An unreachable relay fits what happened. The exact cause was never verified, and the incident provides no evidence of an incorrect Wi-Fi password.

## Preview the dial

- [ ] From the repo root, run `python3 -m http.server 8805 --bind 127.0.0.1 --directory staging` and open the [interactive staging site](http://127.0.0.1:8805/). Use it to check the crop, album timing and text placement. Browser settings stay in that browser. For the original dial framing, open the [saved Pier 39 view](http://127.0.0.1:8805/sea-lions.html?view=display#1.35,26,6). A fresh browser currently starts with a different crop.

## Bring up the C3

- [ ] **Identify the board and compile the starting sketch.** Connect the dial by USB data cable. Build [WebTuner.ino](firmware/WebTuner/WebTuner.ino) for **XIAO_ESP32C3** with Arduino ESP32 core **3.0.5**, **GFX Library for Arduino 1.4.9**, and USB CDC enabled. Leave flash erase disabled. Send `status` at **115200** baud with a newline.
- [ ] **Set up Wi-Fi without a relay address.** Adapt the **Web Tuner** setup page at `192.168.4.1` to accept just the recipient’s 2.4 GHz network and password. Upload the C3 build over USB. As a separate recovery test for the new firmware, deliberately enter a wrong password, confirm setup returns after roughly 20 seconds, then join successfully and reboot. Power-cycle once after a failed attempt and move from one saved network to another. Confirm the user can reach setup whenever the old network is unavailable. With Wi-Fi connected, an unreachable upstream should show a feed error and retry without asking for the password again. Verify five quick screen taps and serial `wifi-reset` each reopen setup.
- [ ] **Draw the first sea-lion JPEG.** Fetch the [Pier 39 snapshot](https://watch.hdrelay.io/api/public/poster/cam_pier39_1779299143961) directly over HTTPS. Skip the S3 trial’s video requests. Use a C3-compatible JPEG decoder, apply the [saved crop](relay/scenes.json), and draw in small blocks to fit RAM. Verify two visibly different images on the LCD. Record time to first image, interval between changed images, and minimum free heap. The source changed about every 16 seconds in our test. Measure the delivered cadence here.
- [ ] **Bring up all five channels.** Reuse the [native fetchers](experiments/NativeTrial/) and compare the LCD with [staging](staging/).
  1. Marin seismograph with fresh samples, a fixed scale and peak ground velocity.
  2. Pier 39’s updating JPEG.
  3. Wikimedia Picture of the Day.
  4. Album anniversaries with cover art, album title, artist and year. Start from the staging defaults of 60 seconds per album and centered text at (120, 185).
  5. Recent human edits to English Wikipedia articles. Center the full-size lead image, with the page title at the bottom and “Latest Wikipedia edit” underneath.
- [ ] **Tune the wire antenna.** Keep the display’s A0 battery-monitor switch off for D0 sensing. Use `status` while online to measure untouched ticks and gesture peaks. Original idle was about **1350**, wake was **1400 for 500 ms**, and the channel cutoffs for the next build are **1500 / 1700 / 2600 / 4600 / 7600**. Verify CH4 (album anniversaries) starts at 4600 ticks. Adjust [thresholds](firmware/WebTuner/TunerSelection.h) from the measured ranges. On screen, check the channel label above the waveform and the live tick count below. At rest the current channel should keep playing. Verify the half-second hold opens the tuner, release commits the selected channel, and a later gesture can leave CH5 even during a slow fetch.
- [ ] **Test the gift as it will be used.** Disconnect USB from the computer, stop any relay, and cold-boot from the recipient’s wall charger. If the tuner stays shut or stuck open, temporarily show idle and peak ticks on the LCD during diagnosis, so plugging into USB does not change the measurement. Check all five channels, antenna release on that supply, 90° left rotation, and 60% brightness. Interrupt Wi-Fi once and verify recovery. Record the working firmware revision, antenna range, JPEG interval, and any open issue here.

## Optional upgrade

- [ ] **Swap to a display-compatible XIAO ESP32-S3 with 8 MiB PSRAM** if faster sea-lion motion is worth a hardware change. Check the enclosure, headers and pin mapping first. Port the LCD and antenna controls, then repeat the wall-power tests and recalibrate. The S3 [camera benchmark](experiments/NativeTrial/CAMERA.md) decoded 11 live video frames in 6.8 seconds including download. That was a short headless test.
