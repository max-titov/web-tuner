#include <Arduino_GFX_Library.h>
#include "TunerSelection.h"
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <atomic>
#include <driver/gpio.h>
#include <esp_cpu.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <hal/gpio_ll.h>
#include <esp_sntp.h>
#include <esp_system.h>

namespace {

constexpr uint8_t lcdBacklight = D6;
constexpr uint8_t backlightDuty = 153;  // 60% of the 8-bit PWM range.
constexpr uint8_t touchIrq = D7;
constexpr uint8_t touchAddress = 0x2E;
constexpr uint32_t connectTimeout = 20000;
constexpr char deviceName[] = "Web Tuner";
constexpr char wifiHostname[] = "web-tuner";
constexpr uint8_t displayRotation = 3;

// D0 is shared with the Round Display battery monitor. Its A0 switch stays off.
constexpr gpio_num_t sensePin = static_cast<gpio_num_t>(D0);
constexpr uint32_t sampleIntervalMs = 20;
constexpr uint32_t displayIntervalMs = 40;
constexpr uint32_t chargeTimeoutUs = 200;
constexpr size_t pulsesPerReading = 9;
constexpr int noiseWidth = 184;
constexpr int noiseHeight = 120;
constexpr int noiseCenter = noiseHeight / 2;
constexpr int minimumNoiseAmplitude = 19;
constexpr int maximumNoiseAmplitude = 3 * minimumNoiseAmplitude;
constexpr int noiseColumnsPerSample = 2;
constexpr uint32_t noiseFloor = 1100;

struct NoisePoint {
  uint8_t y;
  uint8_t ghostY;
};

struct Scene {
  const char *name;
  const char *path;
};

constexpr Scene scenes[] = {
  {"Seismograph", "/seismograph.rgb565"},
  {"Sea lions", "/sea-lions.rgb565"},
  {"Picture of the Day", "/picture-of-the-day.rgb565"},
  {"Album Anniversaries", "/album-anniversaries.rgb565"},
  {"Wikipedia Edits", "/wikipedia-edits.rgb565"},
};
constexpr size_t sceneCount = sizeof(scenes) / sizeof(scenes[0]);
static_assert(sceneCount == WebTuner::channelThresholds.size(), "Every channel needs a scene");
constexpr int screenSize = 240;
constexpr int stripeRows = 12;
constexpr uint32_t frameStaleAfter = 4500;

Arduino_ESP32SPI displayBus(D3, D1, SCK, MOSI, MISO, FSPI);
Arduino_GC9A01 display(&displayBus, GFX_NOT_DEFINED, displayRotation, true);
Arduino_Canvas noiseCanvas(noiseWidth, noiseHeight, &display, 28, 61);
Preferences preferences;
WebServer server(80);

struct Credentials {
  char ssid[33];
  char password[64];
  uint32_t relayIP;
};

enum class State { Starting, Setup, Connecting, Online };
State state = State::Starting;
Credentials credentials{};
bool storeOnConnect = false;
bool setupActive = false;
bool connectQueued = false;
bool setupFailed = false;
bool lastTouchLow = false;
bool panelReady = false;
bool backlightPwm = false;
bool settingsReady = false;
std::atomic<uint32_t> activeRelayIP{0};
std::atomic_bool timeSynced{false};
char setupPassword[13];
uint32_t connectAt = 0;
uint32_t connectStarted = 0;
uint32_t lastTouch = 0;
uint32_t touchCount = 0;

WebTuner::TunerSelection tuner;
uint32_t timeoutTicks = 0;
uint32_t lastAntennaTicks = 0;
bool noiseReady = false;
uint8_t displayedChannel = UINT8_MAX;
std::array<NoisePoint, noiseWidth> noiseHistory{};
size_t nextNoiseColumn = 0;
uint32_t noisePhase = 0x14000;

struct FrameStripe {
  uint32_t target;
  int16_t row;
  uint16_t pixels[screenSize * stripeRows];
};
constexpr int16_t unchangedFrame = -1;
constexpr int16_t incompleteFrame = -2;
QueueHandle_t stripeQueue = nullptr;
FrameStripe outgoingStripe{};
FrameStripe incomingStripe{};
std::atomic<uint32_t> frameTarget{0};
uint32_t targetEpoch = 0;
uint8_t requestedChannel = 0;
uint32_t lastFrame = 0;
uint32_t framesDrawn = 0;
bool frameShowing = false;

const char setupHtml[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Web Tuner</title>
<style>
:root{color-scheme:dark;font:16px/1.45 system-ui,sans-serif;background:#151918;color:#edf2ee}
*{box-sizing:border-box}
main{width:min(100% - 32px,360px);margin:clamp(28px,8vh,76px) auto}
h1{font-size:2rem;letter-spacing:-.045em;margin:0 0 8px}
p{color:#aebbb3;margin:0 0 20px}
form,label{display:grid;gap:8px}
form{gap:16px}
input,button{width:100%;border:1px solid #536257;border-radius:8px;padding:11px 12px;font:inherit}
input{background:#202722;color:inherit}
button{background:#a5ecc2;color:#102318;font-weight:650;cursor:pointer}
:focus-visible{outline:2px solid #a5ecc2;outline-offset:3px}
</style>
</head>
<body><main>
<h1>Web Tuner</h1>
<p>Connect to your 2.4 GHz Wi-Fi.</p>
<form action="/connect" method="post">
<label>Network name<input name="ssid" required maxlength="32" autocomplete="off"></label>
<label>Password<input name="password" type="password" maxlength="63" autocomplete="off"></label>
<label>Mac relay IP<input name="relay" required maxlength="15" placeholder="Shown by the Mac relay" autocomplete="off"></label>
<button type="submit">Connect</button>
</form>
</main></body>
</html>)HTML";

void centered(const char *label, int16_t y, uint8_t size, uint16_t color = WHITE) {
  int16_t x1, y1;
  uint16_t width, height;
  display.setTextSize(size);
  display.setTextColor(color);
  display.getTextBounds(label, 0, y, &x1, &y1, &width, &height);
  display.setCursor((240 - width) / 2 - x1, y);
  display.print(label);
}

uint32_t chargeTicks() {
  gpio_ll_set_level(&GPIO, sensePin, 0);
  delayMicroseconds(5);

  const uint32_t start = esp_cpu_get_cycle_count();
  gpio_ll_set_level(&GPIO, sensePin, 1);  // Release the open-drain output.
  while (!gpio_ll_get_level(&GPIO, sensePin)) {
    if (esp_cpu_get_cycle_count() - start >= timeoutTicks) return timeoutTicks;
  }
  return std::min(esp_cpu_get_cycle_count() - start, timeoutTicks);
}

bool configurePullup() {
  gpio_set_pull_mode(sensePin, GPIO_FLOATING);
  for (int sample = 0; sample < 3; ++sample) {
    if (chargeTicks() == timeoutTicks) {
      gpio_set_pull_mode(sensePin, GPIO_PULLUP_ONLY);
      return false;
    }
  }
  return true;
}

uint32_t readChargeTime() {
  uint32_t samples[pulsesPerReading];
  for (uint32_t &sample : samples) sample = chargeTicks();
  std::sort(samples, samples + pulsesPerReading);
  return samples[pulsesPerReading / 2];
}

int noiseLevel(uint32_t ticks) {
  if (ticks == timeoutTicks || ticks <= noiseFloor) return 0;
  if (ticks >= WebTuner::channelThresholds.back()) return 255;

  // Equal space per tuning range keeps small changes near idle visible.
  const auto upper = std::upper_bound(WebTuner::channelThresholds.begin(), WebTuner::channelThresholds.end(), ticks);
  const uint32_t band = upper - WebTuner::channelThresholds.begin();
  const uint32_t lower = band == 0 ? noiseFloor : *(upper - 1);
  return (band * 255 + (ticks - lower) * 255 / (*upper - lower)) / WebTuner::channelThresholds.size();
}

int noiseAmplitude(int level) {
  const int wakeLevel = noiseLevel(WebTuner::wakeThreshold);
  return minimumNoiseAmplitude +
         std::max(0, level - wakeLevel) * (maximumNoiseAmplitude - minimumNoiseAmplitude) /
             (255 - wakeLevel);
}

int noiseKnot(uint32_t index) {
  index = (index ^ (index >> 16)) * 0x45d9f3bu;
  index = (index ^ (index >> 16)) * 0x45d9f3bu;
  return static_cast<int>((index ^ (index >> 16)) & 255) - 128;
}

int noiseAt(uint32_t phase) {
  const uint32_t index = phase >> 8;
  const int fraction = phase & 255;
  const int left = noiseKnot(index);
  return left + (noiseKnot(index + 1) - left) * fraction / 256;
}

void appendNoise(uint32_t ticks, int columns) {
  const int level = noiseLevel(ticks);
  const uint32_t phaseStep = 30 + level * 220 / 255;
  const int amplitude = noiseAmplitude(level);
  for (int column = 0; column < columns; ++column) {
    noisePhase += phaseStep;
    const int mixedNoise = 3 * noiseAt(noisePhase) + noiseAt(noisePhase * 3 + 0x2d00);
    const int y = noiseCenter + mixedNoise * amplitude / 512;
    const int ghostY = noiseCenter + noiseAt(noisePhase - 0x340) * amplitude / 160;
    noiseHistory[nextNoiseColumn] = {static_cast<uint8_t>(y), static_cast<uint8_t>(ghostY)};
    nextNoiseColumn = (nextNoiseColumn + 1) % noiseHistory.size();
  }
}

void drawNoise() {
  if (!noiseReady) return;
  const uint16_t ghost = display.color565(24, 64, 40);
  const uint16_t glow = display.color565(40, 103, 63);
  const uint16_t line = display.color565(101, 211, 133);
  noiseCanvas.fillScreen(BLACK);

  // Previously generated points keep their height as they scroll left.
  NoisePoint previous = noiseHistory[nextNoiseColumn];
  for (int x = 1; x < noiseWidth; ++x) {
    const NoisePoint point = noiseHistory[(nextNoiseColumn + x) % noiseHistory.size()];
    const bool atEdge = x < 12 || x >= noiseWidth - 12;
    noiseCanvas.drawLine(x - 1, previous.ghostY, x, point.ghostY, ghost);
    noiseCanvas.drawLine(x - 1, previous.y + 1, x, point.y + 1, glow);
    noiseCanvas.drawLine(x - 1, previous.y, x, point.y, atEdge ? glow : line);
    previous = point;
  }
  noiseCanvas.flush();
}

bool showTuner() {
  return tuner.active() && state != State::Starting && state != State::Setup;
}

void drawTuner(bool reset) {
  if (!panelReady) return;
  if (reset) {
    display.fillScreen(BLACK);
    displayedChannel = UINT8_MAX;
  }

  const uint8_t channel = tuner.candidate();
  if (channel != displayedChannel) {
    char label[8];
    if (channel) snprintf(label, sizeof(label), "CH %u", static_cast<unsigned>(channel));
    else snprintf(label, sizeof(label), "CH -");
    int16_t x1, y1;
    uint16_t width, height;
    display.setTextSize(2);
    display.getTextBounds(label, 0, 0, &x1, &y1, &width, &height);
    display.setCursor((display.width() - width) / 2 - x1, 36 - y1);
    display.setTextColor(display.color565(145, 235, 164), BLACK);
    display.print(label);
    displayedChannel = channel;
  }
  drawNoise();
  static uint32_t lastReadingAt = 0;
  if (reset || millis() - lastReadingAt >= 150) {
    lastReadingAt = millis();
    char reading[20];
    snprintf(reading, sizeof(reading), "%lu ticks", (unsigned long)lastAntennaTicks);
    display.fillRect(55, 186, 130, 18, BLACK);
    centered(reading, 186, 2);
  }
}

void drawScreen() {
  if (!panelReady || showTuner()) return;
  if (state == State::Online && frameShowing && millis() - lastFrame < frameStaleAfter) return;
  frameShowing = false;
  const uint16_t green = display.color565(145, 235, 164);
  display.fillScreen(BLACK);
  display.drawCircle(119, 119, 113, display.color565(37, 70, 49));
  centered(deviceName, 60, 2, green);
  switch (state) {
    case State::Starting:
      break;
    case State::Setup:
      if (setupActive) {
        centered("Join the Web Tuner Wi-Fi", 94, 1);
        centered(setupPassword, 115, 2);
        centered("Open 192.168.4.1", 144, 1);
        if (setupFailed) centered("Check Wi-Fi and retry", 163, 1);
      } else {
        centered("Wi-Fi setup unavailable", 110, 1);
      }
      break;
    case State::Connecting:
      centered("Connecting to Wi-Fi", 107, 1);
      break;
    case State::Online: {
      char channel[12];
      snprintf(channel, sizeof(channel), "CH %u", static_cast<unsigned>(tuner.selected));
      centered(channel, 96, 2);
      centered(scenes[tuner.selected - 1].name, 121, 1);
      centered("Waiting for stream", 146, 1);
      centered("Tap 5 times for setup", 164, 1);
      break;
    }
  }
}

void updateFrameTarget(bool refresh = false) {
  const uint8_t wanted = panelReady && stripeQueue && state == State::Online && !showTuner()
                             ? tuner.selected : 0;
  if (wanted == requestedChannel && !refresh) return;
  requestedChannel = wanted;
  // A mode or channel change invalidates every stripe from the previous request.
  frameTarget.store((++targetEpoch << 8) | wanted);
  frameShowing = false;
}

bool sendStripe(uint32_t target, int16_t row) {
  outgoingStripe.target = target;
  outgoingStripe.row = row;
  while (frameTarget.load() == target) {
    if (xQueueSend(stripeQueue, &outgoingStripe, pdMS_TO_TICKS(20)) == pdTRUE) return true;
  }
  return false;
}

void fetchFrame(uint32_t target, String &tag) {
  const uint8_t channel = target & 0xff;
  WiFiClient client;
  HTTPClient request;
  String url = "http://" + IPAddress(activeRelayIP.load()).toString() + ":8806" + scenes[channel - 1].path;
  if (!request.begin(client, url)) return;
  request.setConnectTimeout(850);
  request.setTimeout(1200);
  request.setReuse(false);
  const char *headers[] = {"ETag"};
  request.collectHeaders(headers, 1);
  if (!tag.isEmpty()) request.addHeader("If-None-Match", tag);

  const int response = request.GET();
  if (response == HTTP_CODE_NOT_MODIFIED && !tag.isEmpty()) {
    sendStripe(target, unchangedFrame);
  } else if (response == HTTP_CODE_OK && request.getSize() == screenSize * screenSize * int(sizeof(uint16_t))) {
    auto *stream = request.getStreamPtr();
    for (int16_t y = 0; y < screenSize && frameTarget.load() == target; y += stripeRows) {
      if (stream->readBytes(reinterpret_cast<char *>(outgoingStripe.pixels),
                            sizeof(outgoingStripe.pixels)) != sizeof(outgoingStripe.pixels)) {
        tag = "";
        sendStripe(target, incompleteFrame);
        break;
      }
      if (!sendStripe(target, y)) break;
      if (y + stripeRows == screenSize) tag = request.header("ETag");
    }
  }
  request.end();
}

void frameWorker(void *) {
  uint32_t previous = 0;
  String tag;
  for (;;) {
    const uint32_t target = frameTarget.load();
    if (previous != target) {
      previous = target;
      tag = "";
    }
    if ((target & 0xff) == 0) {
      vTaskDelay(pdMS_TO_TICKS(15));
      continue;
    }
    const uint32_t next = millis() + 180;
    fetchFrame(target, tag);
    while (frameTarget.load() == target && static_cast<int32_t>(next - millis()) > 0) {
      vTaskDelay(1);
    }
  }
}

void updateAntenna() {
  static uint32_t lastSample = 0;
  static uint32_t lastDraw = 0;
  const uint32_t now = millis();
  if (state == State::Starting || state == State::Setup || now - lastSample < sampleIntervalMs) return;
  lastSample = now;
  const bool wasTuning = showTuner();
  const uint8_t previous = tuner.selected;
  const uint32_t ticks = readChargeTime();
  lastAntennaTicks = ticks;
  tuner.sample(ticks, timeoutTicks, now);
  if (noiseReady) appendNoise(ticks, noiseColumnsPerSample);
  const bool tuning = showTuner();
  if (tuning != wasTuning) {
    updateFrameTarget();
    if (!tuning) {
      drawScreen();
      if (previous != tuner.selected) {
        Serial.printf("Channel %u · %s\n", static_cast<unsigned>(tuner.selected), scenes[tuner.selected - 1].name);
      }
    }
  }
  if (tuning && (!wasTuning || now - lastDraw >= displayIntervalMs)) {
    lastDraw = now;
    drawTuner(!wasTuning);
  }
}

void updateScene() {
  updateFrameTarget();
  if (!stripeQueue || !requestedChannel) return;
  if (xQueueReceive(stripeQueue, &incomingStripe, 0) == pdTRUE &&
      incomingStripe.target == frameTarget.load()) {
    const int16_t row = incomingStripe.row;
    if (row == unchangedFrame) {
      if (frameShowing) lastFrame = millis();
    } else if (row == incompleteFrame) {
      frameShowing = false;
      drawScreen();
    } else {
      display.draw16bitRGBBitmap(0, row, incomingStripe.pixels, screenSize, stripeRows);
      if (row + stripeRows == screenSize) {
        lastFrame = millis();
        frameShowing = true;
        ++framesDrawn;
      }
    }
  }
  if (frameShowing && millis() - lastFrame >= frameStaleAfter) {
    updateFrameTarget(true);
    drawScreen();
  }
}

void reportSetup() {
  Serial.printf("Setup: join %s, password %s, open http://%s\n",
                deviceName, setupPassword, WiFi.softAPIP().toString().c_str());
}

void showSetup() {
  state = State::Setup;
  tuner.cancel();
  updateFrameTarget();
  if (!setupActive) {
    snprintf(setupPassword, sizeof(setupPassword), "web%08lx", (unsigned long)esp_random());
    setupActive = WiFi.softAP(deviceName, setupPassword, 1, 0, 1);
    if (setupActive) {
      server.begin();
      reportSetup();
    } else {
      Serial.println("Failed to start setup access point");
    }
  }
  drawScreen();
}

void beginConnection() {
  WiFi.disconnect();
  timeSynced = false;
  WiFi.begin(credentials.ssid, credentials.password);
  connectStarted = millis();
  state = State::Connecting;
  updateFrameTarget();
  Serial.println("Joining Wi-Fi");
  drawScreen();
}

void receiveNetwork() {
  server.sendHeader("Cache-Control", "no-store");
  if (state != State::Setup || connectQueued) {
    server.send(409, "text/plain", "A Wi-Fi connection is already in progress.");
    return;
  }
  const String ssid = server.arg("ssid");
  const String password = server.arg("password");
  if (ssid.isEmpty() || ssid.length() > 32 ||
      (!password.isEmpty() && (password.length() < 8 || password.length() > 63))) {
    server.send(400, "text/plain", "Enter a 1-32 byte SSID and an 8-63 byte password (or blank for open Wi-Fi).");
    return;
  }
  IPAddress address;
  if (!address.fromString(server.arg("relay")) || uint32_t(address) == 0 ||
      address[0] == 127 || address[0] >= 224) {
    server.send(400, "text/plain", "Enter the Mac LAN IPv4 address printed by the relay.");
    return;
  }
  credentials.relayIP = uint32_t(address);
  ssid.toCharArray(credentials.ssid, sizeof(credentials.ssid));
  password.toCharArray(credentials.password, sizeof(credentials.password));
  storeOnConnect = true;
  server.send(200, "text/html; charset=utf-8",
              R"HTML(<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Web Tuner</title><h1>Web Tuner</h1><p>Connecting to Wi-Fi. Check the display.</p>)HTML");
  connectQueued = true;
  connectAt = millis();
}

void updateNetwork() {
  if (setupActive) server.handleClient();
  if (connectQueued && millis() - connectAt > 500) {
    connectQueued = false;
    beginConnection();
  }

  const bool connected = WiFi.status() == WL_CONNECTED;
  if (state == State::Connecting) {
    if (connected) {
      activeRelayIP.store(credentials.relayIP);
      state = State::Online;
      updateFrameTarget();
      if (storeOnConnect) {
        const bool saved = settingsReady &&
                           preferences.putBytes("network", &credentials, sizeof(credentials)) == sizeof(credentials);
        Serial.println(saved ? "Wi-Fi settings saved" : "Wi-Fi settings could not be saved");
        storeOnConnect = false;
      }
      setupFailed = false;
      if (setupActive) {
        server.stop();
        WiFi.softAPdisconnect(true);
        setupActive = false;
      }
      Serial.printf("Wi-Fi connected, IP %s\n", WiFi.localIP().toString().c_str());
      configTime(0, 0, "time.cloudflare.com", "pool.ntp.org");
      drawScreen();
    } else if (millis() - connectStarted >= connectTimeout) {
      WiFi.disconnect();
      Serial.println("Wi-Fi connection timed out");
      setupFailed = true;
      showSetup();
    }
  } else if (state == State::Online && !connected) {
    beginConnection();
  }
}

void returnToSetup() {
  connectQueued = false;
  storeOnConnect = false;
  setupFailed = false;
  WiFi.disconnect();
  showSetup();
}

void updateTouch() {
  static uint8_t setupTaps = 0;
  static uint32_t firstTap = 0;
  const bool touchLow = digitalRead(touchIrq) == LOW;
  if (touchLow && !lastTouchLow && millis() - lastTouch > 50) {
    uint8_t report[5];
    if (Wire.requestFrom(touchAddress, sizeof(report)) == sizeof(report) &&
        Wire.readBytes(report, sizeof(report)) == sizeof(report) && report[0] == 1) {
      ++touchCount;
      lastTouch = millis();
      if (!setupTaps || lastTouch - firstTap > 3000) {
        setupTaps = 0;
        firstTap = lastTouch;
      }
      if (state != State::Setup && ++setupTaps == 5) {
        setupTaps = 0;
        returnToSetup();
      }
      Serial.printf("Touch %lu at %u,%u\n", (unsigned long)touchCount, report[2], report[4]);
    }
  }
  lastTouchLow = touchLow;
}

void reportHardware() {
  for (uint8_t address : {touchAddress, uint8_t{0x51}}) {
    Wire.beginTransmission(address);
    Serial.printf("I2C 0x%02X: %s\n", address, Wire.endTransmission() == 0 ? "present" : "no response");
  }
  Serial.printf("Web Tuner: GC9A01 driver %s\n", panelReady ? "started" : "failed to start");
  if (backlightPwm) {
    Serial.printf("Backlight: %lu/255 PWM\n", static_cast<unsigned long>(ledcRead(lcdBacklight)));
  } else {
    Serial.println("Backlight: PWM unavailable");
  }
}

void updateSerial() {
  static String command;
  while (Serial.available()) {
    const char character = Serial.read();
    if (character != '\n' && character != '\r') {
      if (command.length() < 24) command += character;
      continue;
    }
    if (command == "status") {
      reportHardware();
      if (setupActive) reportSetup();
      if (state == State::Online) Serial.printf("Relay: %s:8806\n", IPAddress(activeRelayIP.load()).toString().c_str());
      if (state == State::Online) {
        Serial.printf("Wi-Fi connected, IP %s, Internet time %s\n",
                      WiFi.localIP().toString().c_str(), timeSynced ? "synced" : "pending");
        Serial.printf("Display: CH %u %s, %lu frames, %s\n", static_cast<unsigned>(tuner.selected),
                      scenes[tuner.selected - 1].name, (unsigned long)framesDrawn,
                      showTuner() ? "tuning" : frameShowing ? "live" : "waiting");
        Serial.printf("Antenna: %lu ticks, peak %lu, candidate %u\n",
                      static_cast<unsigned long>(lastAntennaTicks),
                      static_cast<unsigned long>(tuner.peak), static_cast<unsigned>(tuner.candidate()));
        Serial.printf("Idle: %lu ticks, wake above %lu, release at %lu\n",
                      static_cast<unsigned long>(tuner.idleTicks),
                      static_cast<unsigned long>(tuner.wakeAt()),
                      static_cast<unsigned long>(tuner.releaseAt()));
      } else if (state == State::Connecting) {
        Serial.println("Joining Wi-Fi");
      }
    } else if (command == "wifi-reset") {
      if (settingsReady) {
        preferences.remove("network");
        if (preferences.isKey("wifi")) preferences.remove("wifi");
      }
      returnToSetup();
    }
    command = "";
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(D2, OUTPUT);
  digitalWrite(D2, HIGH);  // Deselect the unused microSD slot on the display's SPI bus.
  const bool backlightAttached = ledcAttach(lcdBacklight, 5000, 8);
  backlightPwm = backlightAttached && ledcWrite(lcdBacklight, backlightDuty);
  if (!backlightPwm) {
    if (backlightAttached) ledcDetach(lcdBacklight);
    pinMode(lcdBacklight, OUTPUT);
    digitalWrite(lcdBacklight, HIGH);
  }
  panelReady = display.begin(20000000);
  if (panelReady) {
    display.setTextWrap(false);
    noiseReady = noiseCanvas.begin(GFX_SKIP_OUTPUT_BEGIN);
    drawScreen();
    stripeQueue = xQueueCreate(1, sizeof(FrameStripe));
    if (stripeQueue && xTaskCreate(frameWorker, "web-tuner-http", 6144, nullptr, 1, nullptr) != pdPASS) {
      vQueueDelete(stripeQueue);
      stripeQueue = nullptr;
    }
    if (!stripeQueue) Serial.println("Web Tuner frame worker could not start");
  }
  gpio_set_level(sensePin, 1);
  gpio_set_direction(sensePin, GPIO_MODE_INPUT_OUTPUT_OD);
  timeoutTicks = getCpuFrequencyMhz() * chargeTimeoutUs;
  configurePullup();
  if (noiseReady) appendNoise(readChargeTime(), noiseWidth);

  pinMode(touchIrq, INPUT_PULLUP);
  Wire.begin(SDA, SCL);
  Wire.setTimeOut(20);
  reportHardware();

  server.on("/", HTTP_GET, [] {
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/html", setupHtml);
  });
  server.on("/connect", HTTP_POST, receiveNetwork);
  settingsReady = preferences.begin("web-tuner", false);
  WiFi.persistent(false);
  WiFi.setHostname(wifiHostname);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  esp_sntp_set_time_sync_notification_cb([](struct timeval *) {
    timeSynced = true;
  });
  if (settingsReady && preferences.getBytesLength("network") == sizeof(credentials) &&
      preferences.getBytes("network", &credentials, sizeof(credentials)) == sizeof(credentials) &&
      credentials.ssid[0]) {
    beginConnection();
  } else {
    showSetup();
  }
}

void loop() {
  updateSerial();
  updateNetwork();
  updateAntenna();
  updateTouch();
  updateScene();
  delay(1);
}
