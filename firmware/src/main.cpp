#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <SPI.h>

#include "config.h"

U8G2_SSD1306_128X64_NONAME_F_4W_HW_SPI display(
    U8G2_R0,
    PIN_OLED_CS,
    PIN_OLED_DC,
    PIN_OLED_RST
);

struct AppState {
  bool wifiConnected = false;
  bool bridgeConnected = false;
  bool muted = false;
  bool haveStatus = false;

  int volume = -1;
  String groupName = "Sonos";
  String playback = "UNKNOWN";
};

AppState state;

unsigned long lastStatusPoll = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastDisplayDraw = 0;

int encoderLastAB = 0;
int encoderQuarterSteps = 0;
int pendingVolumeDelta = 0;
unsigned long lastEncoderMovement = 0;
unsigned long lastDetentAt = 0;
int lastDetentDirection = 0;

const int8_t ENCODER_TRANSITIONS[16] = {
    0, -1, +1, 0,
    +1, 0, 0, -1,
    -1, 0, 0, +1,
    0, +1, -1, 0
};

bool buttonRaw = HIGH;
bool buttonStable = HIGH;
unsigned long buttonChangedAt = 0;
unsigned long buttonPressedAt = 0;

int clampVolume(int value) {
  return constrain(value, 0, 100);
}

String fitText(const String &input, uint8_t maxWidth) {
  if (display.getStrWidth(input.c_str()) <= maxWidth) {
    return input;
  }

  String result = input;
  while (result.length() > 1) {
    result.remove(result.length() - 1);
    String candidate = result + "...";
    if (display.getStrWidth(candidate.c_str()) <= maxWidth) {
      return candidate;
    }
  }
  return "...";
}

void markBridgeOffline() {
  state.bridgeConnected = false;
}

void applyJsonState(JsonDocument &doc) {
  if (doc["volume"].is<int>()) {
    state.volume = clampVolume(doc["volume"].as<int>());
  }

  if (doc["muted"].is<bool>()) {
    state.muted = doc["muted"].as<bool>();
  }

  if (doc["playback"].is<const char *>()) {
    state.playback = String(doc["playback"].as<const char *>());
  }

  if (doc["group_name"].is<const char *>()) {
    state.groupName = String(doc["group_name"].as<const char *>());
  }

  if (doc["connected"].is<bool>()) {
    state.bridgeConnected = doc["connected"].as<bool>();
  } else {
    state.bridgeConnected = true;
  }

  state.haveStatus = true;
}

bool apiRequest(
    const char *method,
    const String &path,
    const String &body,
    JsonDocument &response
) {
  if (WiFi.status() != WL_CONNECTED) {
    state.wifiConnected = false;
    markBridgeOffline();
    return false;
  }

  state.wifiConnected = true;

  HTTPClient http;
  String url = String(BRIDGE_URL) + path;

  http.setTimeout(HTTP_TIMEOUT_MS);

  if (!http.begin(url)) {
    markBridgeOffline();
    return false;
  }

  http.addHeader("X-API-Key", BRIDGE_API_KEY);
  http.addHeader("Accept", "application/json");

  int statusCode = -1;

  if (strcmp(method, "GET") == 0) {
    statusCode = http.GET();
  } else {
    http.addHeader("Content-Type", "application/json");

    if (strcmp(method, "POST") == 0) {
      statusCode = http.POST(body);
    } else if (strcmp(method, "PUT") == 0) {
      statusCode = http.PUT(body);
    }
  }

  String payload = http.getString();
  http.end();

  if (statusCode < 200 || statusCode >= 300) {
    Serial.printf(
        "[WARN] API %s %s failed: HTTP %d %s\n",
        method,
        path.c_str(),
        statusCode,
        payload.c_str()
    );
    markBridgeOffline();
    return false;
  }

  DeserializationError error = deserializeJson(response, payload);
  if (error) {
    Serial.printf("[WARN] JSON parse error: %s\n", error.c_str());
    markBridgeOffline();
    return false;
  }

  state.bridgeConnected = true;
  return true;
}

bool fetchStatus() {
  JsonDocument response;

  if (!apiRequest("GET", "/api/v1/status", "", response)) {
    return false;
  }

  applyJsonState(response);

  Serial.printf(
      "[INFO] %s | volume=%d mute=%d playback=%s\n",
      state.groupName.c_str(),
      state.volume,
      state.muted,
      state.playback.c_str()
  );

  return true;
}

bool sendRelativeVolume(int delta) {
  delta = constrain(delta, -10, 10);
  if (delta == 0) {
    return true;
  }

  JsonDocument request;
  request["delta"] = delta;

  String body;
  serializeJson(request, body);

  JsonDocument response;
  if (!apiRequest("POST", "/api/v1/volume/relative", body, response)) {
    return false;
  }

  applyJsonState(response);
  return true;
}

bool togglePlayback() {
  JsonDocument response;
  if (!apiRequest("POST", "/api/v1/playback/toggle", "{}", response)) {
    return false;
  }

  applyJsonState(response);
  return true;
}

bool toggleMute() {
  JsonDocument response;
  if (!apiRequest("POST", "/api/v1/mute/toggle", "{}", response)) {
    return false;
  }

  applyJsonState(response);
  return true;
}

void beginWifi() {
  Serial.printf("[INFO] Connecting to Wi-Fi: %s\n", WIFI_SSID);

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(DEVICE_HOSTNAME);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  lastWifiAttempt = millis();
}

void updateWifi() {
  bool connected = WiFi.status() == WL_CONNECTED;

  if (connected && !state.wifiConnected) {
    state.wifiConnected = true;
    Serial.printf(
        "[INFO] Wi-Fi connected: %s\n",
        WiFi.localIP().toString().c_str()
    );
    lastStatusPoll = 0;
  } else if (!connected) {
    if (state.wifiConnected) {
      Serial.println("[WARN] Wi-Fi disconnected");
    }

    state.wifiConnected = false;
    state.bridgeConnected = false;

    if (millis() - lastWifiAttempt >= 10000) {
      Serial.println("[INFO] Retrying Wi-Fi");
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
      lastWifiAttempt = millis();
    }
  }
}

void drawDisplay() {
  if (millis() - lastDisplayDraw < 40) {
    return;
  }
  lastDisplayDraw = millis();

  display.clearBuffer();

  display.setFont(u8g2_font_6x12_tf);

  if (!state.wifiConnected) {
    display.drawStr(0, 12, "SONOS KNOB");
    display.setFont(u8g2_font_helvB12_tf);
    display.drawStr(18, 37, "NO WIFI");
    display.setFont(u8g2_font_5x8_tf);
    display.drawStr(25, 55, "reconnecting...");
    display.sendBuffer();
    return;
  }

  if (!state.bridgeConnected && state.haveStatus) {
    display.drawStr(0, 12, "SONOS KNOB");
    display.setFont(u8g2_font_helvB10_tf);
    display.drawStr(9, 36, "BRIDGE OFFLINE");
    display.setFont(u8g2_font_5x8_tf);
    display.drawStr(25, 54, "retrying...");
    display.sendBuffer();
    return;
  }

  display.setFont(u8g2_font_6x12_tf);
  String group = fitText(state.groupName, 96);
  display.drawStr(0, 10, group.c_str());

  if (state.bridgeConnected) {
    display.drawDisc(123, 6, 2);
  } else {
    display.drawCircle(123, 6, 2);
  }

  String volumeText = state.volume >= 0 ? String(state.volume) : "--";
  display.setFont(u8g2_font_logisoso28_tn);
  int width = display.getStrWidth(volumeText.c_str());
  display.drawStr((128 - width) / 2, 45, volumeText.c_str());

  display.setFont(u8g2_font_5x8_tf);

  String left;
  if (state.playback == "PLAYING") {
    left = "PLAY";
  } else if (state.playback == "PAUSED_PLAYBACK") {
    left = "PAUSE";
  } else {
    left = state.playback;
  }

  display.drawStr(0, 63, left.c_str());

  if (state.muted) {
    display.drawStr(96, 63, "MUTE");
  } else {
    display.drawStr(102, 63, "VOL");
  }

  display.sendBuffer();
}

int readEncoderAB() {
  int a = digitalRead(PIN_ENCODER_CLK) ? 1 : 0;
  int b = digitalRead(PIN_ENCODER_DT) ? 1 : 0;
  return (a << 1) | b;
}

int accelerationMultiplier(unsigned long now, int direction) {
  if (lastDetentAt == 0 || direction != lastDetentDirection) {
    return 1;
  }

  unsigned long dt = now - lastDetentAt;

  if (dt < ACCEL_FAST_MS) {
    return 3;
  }

  if (dt < ACCEL_MEDIUM_MS) {
    return 2;
  }

  return 1;
}

void onEncoderDetent(int direction) {
  unsigned long now = millis();
  int multiplier = accelerationMultiplier(now, direction);
  int delta = direction * multiplier;

  lastDetentAt = now;
  lastDetentDirection = direction;
  lastEncoderMovement = now;

  pendingVolumeDelta += delta;
  pendingVolumeDelta = constrain(pendingVolumeDelta, -20, 20);

  if (state.volume >= 0) {
    state.volume = clampVolume(state.volume + delta);
  }

  Serial.printf(
      "[DEBUG] Encoder direction=%d multiplier=%d pending=%d\n",
      direction,
      multiplier,
      pendingVolumeDelta
  );
}

void updateEncoder() {
  int newAB = readEncoderAB();

  if (newAB == encoderLastAB) {
    return;
  }

  int tableIndex = (encoderLastAB << 2) | newAB;
  encoderQuarterSteps += ENCODER_TRANSITIONS[tableIndex];
  encoderLastAB = newAB;

  if (encoderQuarterSteps >= ENCODER_STEPS_PER_DETENT) {
    encoderQuarterSteps = 0;
    onEncoderDetent(+1);
  } else if (encoderQuarterSteps <= -ENCODER_STEPS_PER_DETENT) {
    encoderQuarterSteps = 0;
    onEncoderDetent(-1);
  }
}

void flushPendingVolume() {
  if (pendingVolumeDelta == 0) {
    return;
  }

  bool timeToFlush =
      (millis() - lastEncoderMovement >= ENCODER_FLUSH_MS) ||
      abs(pendingVolumeDelta) >= 10;

  if (!timeToFlush) {
    return;
  }

  int delta = constrain(pendingVolumeDelta, -10, 10);
  pendingVolumeDelta -= delta;

  Serial.printf("[INFO] Sending volume delta %+d\n", delta);

  if (!sendRelativeVolume(delta)) {
    Serial.println("[WARN] Volume command failed");
    pendingVolumeDelta = 0;
  }
}

void updateButton() {
  bool raw = digitalRead(PIN_ENCODER_SW);

  if (raw != buttonRaw) {
    buttonRaw = raw;
    buttonChangedAt = millis();
  }

  if (millis() - buttonChangedAt < 25) {
    return;
  }

  if (buttonStable == buttonRaw) {
    return;
  }

  buttonStable = buttonRaw;

  if (buttonStable == LOW) {
    buttonPressedAt = millis();
    return;
  }

  unsigned long heldFor = millis() - buttonPressedAt;

  if (heldFor >= LONG_PRESS_MS) {
    Serial.println("[INFO] Long press -> mute toggle");
    toggleMute();
  } else {
    Serial.println("[INFO] Short press -> playback toggle");
    togglePlayback();
  }
}

void setup() {
  Serial.begin(115200);
  delay(100);

  pinMode(PIN_ENCODER_CLK, INPUT_PULLUP);
  pinMode(PIN_ENCODER_DT, INPUT_PULLUP);
  pinMode(PIN_ENCODER_SW, INPUT_PULLUP);

  encoderLastAB = readEncoderAB();

  // 7-pin OLED uses 4-wire SPI.
  // SCL = SPI clock (XIAO D8), SDA = SPI MOSI/data (XIAO D10).
  SPI.begin(PIN_OLED_SCL, -1, PIN_OLED_SDA, PIN_OLED_CS);
  display.begin();

  display.clearBuffer();
  display.setFont(u8g2_font_helvB10_tf);
  display.drawStr(13, 25, "SONOS KNOB");
  display.setFont(u8g2_font_6x12_tf);
  display.drawStr(29, 45, "starting...");
  display.sendBuffer();

  beginWifi();
}

void loop() {
  updateEncoder();
  updateButton();
  updateWifi();

  flushPendingVolume();

  if (
      state.wifiConnected &&
      pendingVolumeDelta == 0 &&
      (lastStatusPoll == 0 || millis() - lastStatusPoll >= STATUS_POLL_MS)
  ) {
    lastStatusPoll = millis();
    fetchStatus();
  }

  drawDisplay();
  delay(1);
}
