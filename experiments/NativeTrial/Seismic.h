#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include "MccmRecord.h"
#include "FrameText.h"
#include "NativeNet.h"

extern uint16_t *pixels;
namespace mccm {
inline bool ack(WiFiClient &client, const char *cmd) {
  client.print(String(cmd) + "\r\n");
  String line = client.readStringUntil('\n');
  line.trim();
  if (line == "OK") return true;
  Serial.printf("SEISMIC command %s, reply %.60s, socket %d\n", cmd, line.c_str(), int(client.connected()));
  return false;
}

inline bool packet(WiFiClient &client, uint8_t *buf, uint32_t deadline) {
  size_t used = 0;
  while (used < 520 && int32_t(deadline - millis()) > 0) {
    int available = client.available();
    if (!available) {
      if (!client.connected()) return false;
      delay(5);
      continue;
    }
    int n = client.read(buf + used, std::min(size_t(available), 520 - used));
    if (n <= 0) return false;
    used += n;
  }
  return used == 520 && buf[0] == 'S' && buf[1] == 'L';
}

struct Trace {
  float history[2000];
  size_t kept = 0;
  double baseline = 0;
  int64_t endMs = 0;
  unsigned consecutive = 0;

  void accept(const uint8_t *bytes) {
    static Record record;
    if (!decode(bytes, record) || record.startMs < endMs - 5) return;
    if (!kept || record.startMs > endMs + 15) {
      baseline = record.samples[0];
      kept = consecutive = 0;
    }
    const size_t keepOld = std::min(kept, size_t(2000 - record.count));
    memmove(history, history + kept - keepOld, keepOld * sizeof(float));
    kept = keepOld;
    for (size_t i = 0; i < record.count; i++) {
      baseline += 0.00249688 * (record.samples[i] - baseline);
      history[kept++] = (record.samples[i] - baseline) * (1e6 / 2.51658e9);
    }
    endMs = record.startMs + record.count * 10;
    ++consecutive;
  }

  bool fresh() const {
    const int64_t age = int64_t(time(nullptr)) - endMs / 1000;
    return consecutive >= 2 && age >= -10 && age <= 120;
  }
};

inline bool seedLink(Trace &trace) {
  WiFiClient client;
  client.setTimeout(3500);
  IPAddress ip;
  if (!WiFi.hostByName("rtserve.earthscope.org", ip)) {
    Serial.println("SEISMIC EarthScope DNS failed");
    return false;
  }
  if (!client.connect(ip, 18000, 8000)) {
    Serial.printf("SEISMIC TCP connect to %s:18000 failed errno=%d\n", ip.toString().c_str(), errno);
    return false;
  }
  if (!ack(client, "STATION MCCM BK") || !ack(client, "SELECT 00HHZ.D") || !ack(client, "DATA")) {
    Serial.println("SEISMIC EarthScope TCP 18000 negotiation failed");
    return false;
  }
  client.print("END\r\n");
  uint8_t raw[520];
  const uint32_t until = millis() + 35000;
  while (trace.consecutive < 2 && packet(client, raw, until)) trace.accept(raw + 8);
  return trace.fresh();
}

// Same station on HTTPS for networks that block SeedLink's dedicated TCP port.
inline bool recentWindow(Trace &trace) {
  time_t end = time(nullptr) - 6, start = end - 30;
  char from[22], to[22];
  struct tm utc{};
  gmtime_r(&start, &utc);
  strftime(from, sizeof(from), "%Y-%m-%dT%H:%M:%S", &utc);
  gmtime_r(&end, &utc);
  strftime(to, sizeof(to), "%Y-%m-%dT%H:%M:%S", &utc);
  String url = String("https://service.earthscope.org/fdsnws/dataselect/1/query?net=BK&sta=MCCM&loc=00&cha=HHZ&starttime=") + from + "&endtime=" + to;
  auto res = nativeGet(url, "application/vnd.fdsn.mseed, application/octet-stream");
  if (!res || res->status != 200) {
    Serial.printf("SEISMIC recent HTTPS window status=%d\n", res ? res->status : 0);
    return false;
  }
  uint8_t raw[512];
  const uint32_t until = millis() + 15000;
  for (unsigned n = 0; n < 32 && int32_t(until - millis()) > 0; n++) {
    size_t used = 0;
    while (used < sizeof(raw)) {
      const int count = res->read(raw + used, sizeof(raw) - used);
      if (count <= 0) return trace.fresh();
      used += count;
    }
    trace.accept(raw);
  }
  return trace.fresh();
}
}  // namespace mccm

inline bool runSeismic() {
  if (!pixels) return false;
  static mccm::Trace trace;
  trace.kept = trace.consecutive = 0;
  trace.endMs = 0;
  if (mccm::seedLink(trace)) {
    Serial.println("SEISMIC live SeedLink stream");
  } else {
    trace.kept = trace.consecutive = 0;
    trace.endMs = 0;
    if (!mccm::recentWindow(trace)) return false;
    Serial.println("SEISMIC recent HTTPS waveform window");
  }
  const size_t kept = trace.kept;
  const float *history = trace.history;
  std::fill_n(pixels, 240 * 240, uint16_t(0x0842));
  for (int y : {40,80,120,160,200})
    for (int x = 0; x < 240; x++) pixels[y * 240 + x] = 0x2a26;
  float peak = 0;
  int last = 120;
  for (size_t i = 0; i < kept; i++) {
    const int x = int((2000 - kept + i) * 240 / 2000);
    const int y = 120 - int(std::max(-110.f, std::min(110.f, history[i] * 40)));
    if (!i) last = y;
    for (int row = std::min(last, y); row <= std::max(last, y); row++) pixels[row * 240 + x] = 0x9f75;
    last = y;
    peak = std::max(peak, fabsf(history[i]));
  }
  drawCenteredLine("MCCM  HHZ", 21, 1, 18);
  drawCenteredLine("1 um/s per division", 34, 1, 22);
  char label[24];
  snprintf(label, sizeof(label), "%.2f um/s", peak);
  drawCenteredLine(label, 201, 2, 15);
  Serial.printf("SEISMIC BK.MCCM.00.HHZ 100 Hz samples=%u latest_epoch_ms=%lld peak=%.3f um/s scale=1 um/s/grid\n",
                unsigned(kept), (long long)trace.endMs, peak);
  return true;
}
