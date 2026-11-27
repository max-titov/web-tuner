#pragma once

#include "NativeNet.h"

namespace pier39 {
static bool lastWasKeyframe = false;
constexpr char directory[] = "https://watch.hdrelay.io/live/cam_pier39_1779299143961_low/";
constexpr char poster[] = "https://watch.hdrelay.io/api/public/poster/cam_pier39_1779299143961";

inline bool localMediaName(const String &name) {
  if (!name.endsWith(".mp4") || name.length() > 128) return false;
  for (size_t i = 0; i < name.length(); ++i) {
    const char c = name[i];
    if (!isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '.' && c != '-') return false;
  }
  return true;
}

inline bool mediaNames(String &initName, String &segmentName) {
  String playlist;
  const uint32_t start = millis();
  if (!nativeText(String(directory) + "video1_stream.m3u8", playlist, 16384, "application/vnd.apple.mpegurl") ||
      !playlist.startsWith("#EXTM3U")) {
    Serial.printf("CAMERA playlist failed after %lu ms, bytes=%u\n", (unsigned long)(millis() - start), unsigned(playlist.length()));
    return false;
  }
  int cursor = 0;
  while (cursor < int(playlist.length())) {
    int end = playlist.indexOf('\n', cursor);
    if (end < 0) end = playlist.length();
    String line = playlist.substring(cursor, end);
    line.trim();
    if (line.startsWith("#EXT-X-MAP:URI=\"")) {
      const int start = line.indexOf('"') + 1;
      const int close = line.indexOf('"', start);
      if (close > start) initName = line.substring(start, close);
    } else if (localMediaName(line)) {
      segmentName = line; // Last complete segment, usually within seconds of live.
    }
    cursor = end + 1;
  }
  Serial.printf("CAMERA playlist %lu ms, segment=%s\n", (unsigned long)(millis() - start), segmentName.c_str());
  return localMediaName(initName) && localMediaName(segmentName);
}

inline bool readExact(NativeHttp &http, uint8_t *dst, size_t size) {
  while (size) {
    const int n = http.read(dst, size);
    if (n <= 0) {
      Serial.printf("CAMERA read stopped rc=%d, bytes remaining=%u\n", n, unsigned(size));
      return false;
    }
    dst += n;
    size -= n;
  }
  return true;
}

inline uint32_t be32(const uint8_t *p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

// Current low-latency feed concatenates moof/mdat fragments. Bound reads even
// if the upstream container changes. This verifies transport, independently of JPEG.
inline bool verifyFragment(const String &name) {
  auto res = nativeGet(String(directory) + name, "video/mp4");
  if (!res || res->status != 200) return false;
  uint8_t buf[128];
  if (!readExact(*res, buf, 8) || memcmp(buf + 4, "moof", 4)) return false;
  const uint32_t size = be32(buf);
  if (size < 8 || size > 16384) return false;
  for (uint32_t left = size - 8; left;) {
    size_t n = std::min<size_t>(left, sizeof(buf));
    if (!readExact(*res, buf, n)) return false;
    left -= n;
  }
  if (!readExact(*res, buf, 8) || memcmp(buf + 4, "mdat", 4) || be32(buf) < 8 + sizeof(buf)) return false;
  return readExact(*res, buf, sizeof(buf));
}
} // namespace pier39

#ifdef WEB_TUNER_CAMERA_H264
#include "CameraKeyframe.h"
#endif

inline bool runCamera() {
  pier39::lastWasKeyframe = false;
  String initName, segmentName;
  const bool listed = pier39::mediaNames(initName, segmentName);
#ifdef WEB_TUNER_CAMERA_H264
  if (listed && pier39::renderSegment(segmentName)) {
    pier39::lastWasKeyframe = true;
    Serial.printf("Pier 39 H.264 keyframe rendered: %s\n", segmentName.c_str());
    return true;
  }
#endif
  if (listed && pier39::verifyFragment(segmentName)) {
    Serial.printf("Pier 39 live HLS fragment received: %s\n", segmentName.c_str());
  } else {
    Serial.println("Pier 39 HLS fragment unavailable");
  }
  const bool ok = nativeJpeg(pier39::poster);
  Serial.printf("Pier 39 publisher snapshot %s\n", ok ? "rendered" : "unavailable");
  return ok;
}

inline bool runCameraBurst() {
#ifdef WEB_TUNER_CAMERA_H264
  const uint32_t started = millis();
  String initName, segmentName;
  return pier39::mediaNames(initName, segmentName) && pier39::burst(segmentName, started);
#else
  Serial.println("Motion test requires the optional H.264 decoder build");
  return false;
#endif
}
