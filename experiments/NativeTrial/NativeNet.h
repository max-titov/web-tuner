#ifndef WEB_TUNER_NATIVE_NET_H
#define WEB_TUNER_NATIVE_NET_H
#include <Arduino.h>
#include <memory>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <esp_jpg_decode.h>

extern uint16_t *pixels;

struct NativeHttp {
  esp_http_client_handle_t client = nullptr;
  int status = 0;
  int64_t length = -1;
  ~NativeHttp() { if (client) esp_http_client_cleanup(client); }
  int read(uint8_t *buf, size_t len) {
    return esp_http_client_read(client, reinterpret_cast<char *>(buf), len);
  }
};

inline std::unique_ptr<NativeHttp> nativeGet(const String &url, const char *accept = "*/*") {
  if (!url.startsWith("https://")) return {};
  std::unique_ptr<NativeHttp> result(new NativeHttp);
  esp_http_client_config_t config{};
  config.url = url.c_str();
  config.user_agent = "WebTuner/1.0 (ESP32 live display trial)";
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.timeout_ms = 10000;
  config.buffer_size_tx = std::max<size_t>(1536, url.length() + 384);
  result->client = esp_http_client_init(&config);
  if (!result->client) return {};
  esp_http_client_set_header(result->client, "Accept", accept);
  esp_http_client_set_header(result->client, "Accept-Encoding", "identity");
  for (int redirects = 0; redirects <= 3; ++redirects) {
    esp_err_t opened = esp_http_client_open(result->client, 0);
    if (opened != ESP_OK) {
      Serial.printf("HTTPS open failed: %s errno=%d\n", esp_err_to_name(opened), esp_http_client_get_errno(result->client));
      return {};
    }
    const auto length = esp_http_client_fetch_headers(result->client);
    if (length < 0) {
      Serial.printf("HTTPS response headers failed: %lld errno=%d\n", (long long)length, esp_http_client_get_errno(result->client));
      return {};
    }
    result->length = length ? length : -1;
    result->status = esp_http_client_get_status_code(result->client);
    if (result->status < 300 || result->status >= 400 || result->status == 304) {
      return result;
    }
    if (esp_http_client_set_redirection(result->client) != ESP_OK) return {};
    char next[2048];
    if (esp_http_client_get_url(result->client, next, sizeof(next)) != ESP_OK ||
        strncmp(next, "https://", 8) != 0) return {};
    esp_http_client_close(result->client);
  }
  return {};
}

inline bool nativeText(const String &url, String &out, size_t limit,
                       const char *accept = "application/json") {
  out = "";
  auto res = nativeGet(url, accept);
  if (!res || res->status != 200 || res->length > int64_t(limit)) {
    Serial.printf("HTTP text unavailable status=%d\n", res ? res->status : 0);
    return false;
  }
  if (res->length > 0 && !out.reserve(res->length)) return false;
  uint8_t buf[768];
  for (;;) {
    int count = res->read(buf, sizeof(buf));
    if (count < 0) return false;
    if (count == 0) return esp_http_client_is_complete_data_received(res->client);
    if (out.length() + count > limit || !out.concat((const char *)buf, count)) return false;
  }
}

struct NativePhoto {
  NativeHttp *http;
  size_t bytes = 0;
  unsigned width = 0, height = 0;
  bool painted = false;
};

inline size_t readPhoto(void *arg, size_t offset, uint8_t *data, size_t len) {
  auto *photo = static_cast<NativePhoto *>(arg);
  if (offset != photo->bytes || offset + len > 2 * 1024 * 1024) return 0;
  uint8_t skip[128];
  size_t total = 0;
  while (total < len) {
    int n = photo->http->read(data ? data + total : skip,
                             data ? len - total : std::min(len - total, sizeof(skip)));
    if (n <= 0) break;
    total += n;
  }
  photo->bytes += total;
  return total;
}

inline bool paintPhoto(void *arg, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t *data) {
  auto *photo = static_cast<NativePhoto *>(arg);
  if (!data) {
    if (x == 0 && y == 0) { photo->width = w; photo->height = h; }
    return true;
  }
  // Crop a square around the source center and map it to the 240x240 framebuffer.
  const int span = std::min(photo->width, photo->height);
  if (span <= 0) return false;
  const int left = (photo->width - span) / 2, top = (photo->height - span) / 2;
  const auto edge = [span](int src) {
    return std::max(0, std::min(240, (src * 240 + span - 1) / span));
  };
  const int xEnd = edge(int(x) + w - left), yEnd = edge(int(y) + h - top);
  const int xBegin = edge(int(x) - left);
  for (int py = edge(int(y) - top); py < yEnd; ++py) {
    int sourceY = top + py * span / 240 - y;
    for (int px = xBegin; px < xEnd; ++px) {
      int sourceX = left + px * span / 240 - x;
      const uint8_t *rgb = data + 3 * (sourceY * w + sourceX);
      pixels[py * 240 + px] = (uint16_t(rgb[0] & 248) << 8) | (uint16_t(rgb[1] & 252) << 3) | (rgb[2] >> 3);
      photo->painted = true;
    }
  }
  return true;
}

inline bool nativeJpeg(const String &url) {
  if (!pixels) return false;
  auto res = nativeGet(url, "image/jpeg");
  if (!res || res->status != 200 || res->length > 2 * 1024 * 1024) {
    Serial.printf("JPEG unavailable status=%d\n", res ? res->status : 0);
    return false;
  }
  NativePhoto photo{res.get()};
  bool ok = esp_jpg_decode(res->length > 0 ? res->length : 0, JPG_SCALE_NONE,
                           readPhoto, paintPhoto, &photo) == ESP_OK && photo.painted;
  Serial.printf("JPEG %s %ux%u bytes=%u\n", ok ? "decoded" : "failed", photo.width, photo.height, unsigned(photo.bytes));
  return ok;
}

#endif
