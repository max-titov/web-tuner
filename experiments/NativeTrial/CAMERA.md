# Pier 39 on the S3

The default camera trial fetches the current low-resolution HLS playlist, validates a movie fragment and a prefix of its media payload, then renders the publisher's JPEG snapshot. During testing the public JPEG changed between consecutive 15-second requests. Its update cadence is controlled by the publisher. It can work on boards that have enough room for the framebuffer and TLS but lack the multi-megabyte memory needed for H.264.

The optional decoder reads the latest complete HLS segment, extracts its first independent H.264 sample, decodes it to YUV on the ESP, and renders the saved sea-lion crop into the same 240 × 240 framebuffer. It decodes one current keyframe per request. Run the camera command again after a few seconds to get a new one. The current stream uses High-profile H.264 at 640 × 360. The trial uses the community ESP port of OpenH264 and requires at least 3 MiB of free PSRAM before it attempts a decode. On stream-format changes, decoding errors, or insufficient memory it tries the JPEG.

From the checkout root, prepare the optional dependency and compile for the trial S3. Match the flash and PSRAM settings to your own board.

```sh
python3 experiments/NativeTrial/prepare-camera-decoder.py /tmp/WebTunerOpenH264
arduino-cli compile \
  --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc,PSRAM=opi,FlashMode=dio,PartitionScheme=min_spiffs \
  --library /tmp/WebTunerOpenH264 \
  --build-property 'compiler.cpp.extra_flags=-MMD -c -fno-strict-aliasing -DWEB_TUNER_CAMERA_H264' \
  experiments/NativeTrial
```

Install the other libraries from the [trial instructions](../README.md) before compiling. This combined test needs the **Minimal SPIFFS** partition scheme on the development board. The default 1.25 MiB slot is too small. Upload the matching partition table as well as the application. Changing partition schemes can invalidate existing application or filesystem data. Use an empty directory name for each decoder install. The helper verifies the pinned upstream archive before extracting its decoder sources and notices. Source and packaging details are in the [OpenH264 ESP port](https://github.com/jonasborn/openh264-esp32/tree/4a7856e61919d2c7b580413151f3cfb1323a3585).

After uploading, run the camera helper from the trial instructions. The board prints **H.264 keyframe rendered** only after it has decoded the actual segment. **Publisher snapshot rendered** identifies the JPEG path. A **live HLS fragment received** message by itself only verifies access to the live transport. Both images can be exported over USB using the trial helper. [PIER 39 official webcam](https://www.pier39.com/sealions/)

## Measure motion throughput

With the optional decoder enabled, run `python3 verify.py PORT motion --out /tmp/pier39-motion.png` from the experiments directory. The ESP fetches one fresh segment, scans consecutive H.264 samples and decodes up to twelve reference I/P pictures from that segment, converts each decoded picture to the saved 240 × 240 crop, and measures frame changes. It exports the last decoded picture over USB. The publisher also includes disposable B pictures. This S3 trial skips them because the extra B-prediction buffer exhausted memory in the decoder during a hardware test. A successful run requires at least two reference pictures, one output per accepted input, and changing pixels.

The serial `MOTION` line identifies the segment, input and output counts, number of changed transitions, and times. `decode_render_fps` includes software decode, crop, RGB565 conversion, and hashing. `end_to_end_fps` also includes obtaining the playlist and downloading the segment. The source produces about 15 frames per second. A short USB-triggered burst measures capacity. The autonomous camera mode periodically decodes a current keyframe.

### Measured on the headless ESP32-S3

On November 27, 2026 an S3 with 8 MiB of PSRAM fetched a 99,565-byte live Pier 39 segment directly over Wi-Fi in 3.247 seconds. It scanned all 31 H.264 samples, decoded all 11 reference pictures, and recorded ten changes between consecutive RGB565 frames. Decode, crop, conversion, and framebuffer hashing took 3.547 seconds (**3.10 frames/s**). The full request took 6.795 seconds (**1.62 frames/s** including the playlist and segment download). USB verified the last 115,200-byte framebuffer with CRC32 `b2e60ff4`. This measurement covers one segment on one network. A separate on-board run decoded an independent H.264 keyframe with CRC32 `8576330c`. The C3 inside the gifted dial has not been tested with this decoder.
