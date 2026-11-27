#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <cJSON.h>
#include "DailyPhoto.h"
#include "Seismic.h"
#include "Camera.h"
#include "Catalog.h"

// The H.264 decoder and TLS calls exceed the Arduino default 8 KiB loop stack.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

uint16_t *pixels = nullptr;
constexpr size_t frameBytes = 240 * 240 * sizeof(uint16_t);
String lastFrame;
bool clockStarted = false;
Preferences preferences;
String autoMode = "off";
uint32_t nextAutoAt = 0;
uint32_t frameSequence = 0;
size_t nextChannel = 0;
const char *const channelNames[] = {"seismic", "camera", "photo", "albums", "edits"};

bool validMode(const String &mode) {
  if (mode == "off" || mode == "cycle") return true;
  for (const auto *channel : channelNames) if (mode == channel) return true;
  return false;
}

void status() {
  Serial.printf("BOARD %s revision=%d psram=%u flash=%u heap=%u largest=%u wifi=%s rssi=%d local=%s gateway=%s clock=%s mode=%s sequence=%u frame=%s\n",
                ESP.getChipModel(), ESP.getChipRevision(), ESP.getPsramSize(), ESP.getFlashChipSize(),
                ESP.getFreeHeap(), ESP.getMaxAllocHeap(), WiFi.status() == WL_CONNECTED ? "connected" : "setup-needed", WiFi.RSSI(), WiFi.localIP().toString().c_str(),
                WiFi.gatewayIP().toString().c_str(), time(nullptr) > 1700000000 ? "ready" : "pending", autoMode.c_str(), unsigned(frameSequence), lastFrame.c_str());
}

void takeFrame(const String &name) {
  if (!pixels || WiFi.status() != WL_CONNECTED || time(nullptr) < 1700000000) {
    Serial.println("RESULT unavailable; check status / Wi-Fi / clock");
    return;
  }
  lastFrame = "";
  memset(pixels, 0, frameBytes);
  bool ok = false;
  if (name == "photo") ok = runPhoto();
  else if (name == "seismic") ok = runSeismic();
  else if (name == "camera") ok = runCamera();
  else if (name == "motion") ok = runCameraBurst();
  else if (name == "albums") ok = runAlbums();
  else if (name == "edits") ok = runEdits();
  if (ok) { lastFrame = name; ++frameSequence; }
  Serial.printf("RESULT %s %s\n", name.c_str(), ok ? "frame" : "failed");
}

void handle(const String &line) {
  if (line == "status") return status();
  if (line.startsWith("auto ")) {
    String mode = line.substring(5);
    if (!validMode(mode)) { Serial.println("AUTO invalid mode"); return; }
    if (mode != autoMode && !preferences.putString("mode", mode)) {
      Serial.println("AUTO could not save mode"); return;
    }
    autoMode = mode;
    nextChannel = 0;
    nextAutoAt = millis() + 1500;
    Serial.printf("AUTO %s\n", mode.c_str());
    return;
  }
  if (line.startsWith("run ")) {
    takeFrame(line.substring(4));
    nextAutoAt = millis() + 8000;
    return;
  }
  if (line == "frame" && lastFrame.length()) {
    const auto *data = reinterpret_cast<const uint8_t *>(pixels);
    Serial.printf("FRAME %s %u %08lx\n", lastFrame.c_str(), unsigned(frameBytes),
                  (unsigned long)esp_rom_crc32_le(0, data, frameBytes));
    Serial.write(data, frameBytes);
    Serial.print("\nEND FRAME\n");
  } else if (line.startsWith("time ")) {
    const long epoch = line.substring(5).toInt();
    if (epoch > 1700000000) {
      timeval tv{epoch, 0};
      settimeofday(&tv, nullptr);
      Serial.println("TIME accepted from USB");
    }
  } else if (line.startsWith("wifi ")) {
    cJSON *cfg = cJSON_Parse(line.c_str() + 5);
    char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(cfg, "ssid"));
    char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(cfg, "password"));
    if (ssid && pass && strlen(ssid) > 0 && strlen(ssid) <= 32 && strlen(pass) <= 63) {
      WiFi.begin(ssid, pass);
      Serial.println("WIFI joining");
    } else {
      Serial.println("WIFI invalid input");
    }
    cJSON_Delete(cfg);
  }
}

void setup() {
  Serial.begin(115200);
  setenv("TZ", "PST8PDT,M3.2.0,M11.1.0", 1);
  tzset();
  // Allocate external RAM first, with an internal-RAM fallback for boards without PSRAM.
  pixels = (uint16_t *)heap_caps_malloc(frameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pixels) pixels = (uint16_t *)malloc(frameBytes);
  if (preferences.begin("native-trial", false)) {
    String saved = preferences.getString("mode", "off");
    if (validMode(saved)) autoMode = saved;
  }
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin();
}

void loop() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') { handle(line); line = ""; }
    else if (c != '\r' && line.length() < 512) line += c;
  }
  if (!clockStarted && WiFi.status() == WL_CONNECTED) {
    configTzTime("PST8PDT,M3.2.0,M11.1.0", "time.cloudflare.com", "pool.ntp.org");
    clockStarted = true;
    Serial.println("WIFI connected");
  }
  if (autoMode != "off" && WiFi.status() == WL_CONNECTED && time(nullptr) > 1700000000 &&
      int32_t(millis() - nextAutoAt) >= 0) {
    const String name = autoMode == "cycle" ? String(channelNames[nextChannel]) : autoMode;
    if (autoMode == "cycle") nextChannel = (nextChannel + 1) % 5;
    takeFrame(name);
    // A successful export is available over USB between updates. Be gentle with public APIs.
    const bool slow = name == "albums" || name == "photo";
    uint32_t pauseMs = slow ? 60000 : 15000;
    if (name == "camera" && pier39::lastWasKeyframe) pauseMs = 2200;
    if (autoMode == "cycle") pauseMs = 12000;
    nextAutoAt = millis() + pauseMs;
  }
  delay(2);
}
