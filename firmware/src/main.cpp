#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>

#include "config.h"

Adafruit_GC9A01A display(PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_RST);

struct AppState {
  bool wifiConnected = false;
  bool bridgeConnected = false;
  bool muted = false;
  bool haveStatus = false;

  int volume = -1;
  String playback = "UNKNOWN";
};

AppState state;

enum class ScreenMode {
  UNKNOWN,
  NO_WIFI,
  BRIDGE_OFFLINE,
  CONNECTING,
  MAIN
};

ScreenMode renderedMode = ScreenMode::UNKNOWN;

int renderedVolume = -999;
bool renderedMuted = false;
bool renderedBridgeConnected = false;
String renderedPlayback = "";
bool displayDirty = true;

unsigned long lastStatusPoll = 0;
unsigned long lastWifiAttempt = 0;

// Rotary encoder state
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

// Button state
bool buttonRaw = HIGH;
bool buttonStable = HIGH;
unsigned long buttonChangedAt = 0;
unsigned long buttonPressedAt = 0;

// Colors
uint16_t COLOR_BG;
uint16_t COLOR_TEXT;
uint16_t COLOR_DIM;
uint16_t COLOR_ACCENT;
uint16_t COLOR_MUTE;

void markDisplayDirty() {
  displayDirty = true;
}

int clampVolume(int value) {
  return constrain(value, 0, 100);
}

void markBridgeOffline() {
  if (state.bridgeConnected) {
    state.bridgeConnected = false;
    markDisplayDirty();
  }
}

void applyJsonState(JsonDocument &doc) {
  bool changed = false;

  if (doc["volume"].is<int>()) {
    int value = clampVolume(doc["volume"].as<int>());
    if (value != state.volume) {
      state.volume = value;
      changed = true;
    }
  }

  if (doc["muted"].is<bool>()) {
    bool value = doc["muted"].as<bool>();
    if (value != state.muted) {
      state.muted = value;
      changed = true;
    }
  }

  if (doc["playback"].is<const char *>()) {
    String value = String(doc["playback"].as<const char *>());
    if (value != state.playback) {
      state.playback = value;
      changed = true;
    }
  }

  bool connected = true;
  if (doc["connected"].is<bool>()) {
    connected = doc["connected"].as<bool>();
  }

  if (connected != state.bridgeConnected) {
    state.bridgeConnected = connected;
    changed = true;
  }

  if (!state.haveStatus) {
    state.haveStatus = true;
    changed = true;
  }

  if (changed) {
    markDisplayDirty();
  }
}

// -----------------------------------------------------------------------------
// HTTP
// -----------------------------------------------------------------------------

bool apiRequest(
    const char *method,
    const String &path,
    const String &body,
    JsonDocument &response
) {
  if (WiFi.status() != WL_CONNECTED) {
    if (state.wifiConnected) {
      state.wifiConnected = false;
      markDisplayDirty();
    }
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

  if (!state.bridgeConnected) {
    state.bridgeConnected = true;
    markDisplayDirty();
  }

  return true;
}

bool fetchStatus() {
  JsonDocument response;

  if (!apiRequest("GET", "/api/v1/status", "", response)) {
    return false;
  }

  applyJsonState(response);

  Serial.printf(
      "[INFO] volume=%d mute=%d playback=%s\n",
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

// -----------------------------------------------------------------------------
// Wi-Fi
// -----------------------------------------------------------------------------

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
    markDisplayDirty();

    Serial.printf(
        "[INFO] Wi-Fi connected: %s\n",
        WiFi.localIP().toString().c_str()
    );

    lastStatusPoll = 0;
  } else if (!connected) {
    if (state.wifiConnected || state.bridgeConnected) {
      state.wifiConnected = false;
      state.bridgeConnected = false;
      markDisplayDirty();
    }

    if (millis() - lastWifiAttempt >= 10000) {
      Serial.println("[INFO] Retrying Wi-Fi");
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
      lastWifiAttempt = millis();
    }
  }
}

// -----------------------------------------------------------------------------
// Display helpers
// -----------------------------------------------------------------------------

void drawCenteredText(
    const String &text,
    int16_t y,
    uint8_t size,
    uint16_t color
) {
  display.setTextSize(size);
  display.setTextColor(color);
  display.setTextWrap(false);

  int16_t x1, y1;
  uint16_t w, h;

  display.getTextBounds(text.c_str(), 0, y, &x1, &y1, &w, &h);

  int16_t x = (240 - (int16_t)w) / 2;
  display.setCursor(x, y);
  display.print(text);
}

void drawSpeakerIcon(int cx, int cy, uint16_t color) {
  display.fillRect(cx - 11, cy - 4, 5, 8, color);
  display.fillTriangle(
      cx - 6, cy - 7,
      cx + 1, cy,
      cx - 6, cy + 7,
      color
  );

  // Sound waves.
  display.drawLine(cx + 5, cy - 4, cx + 8, cy - 1, color);
  display.drawLine(cx + 8, cy - 1, cx + 8, cy + 1, color);
  display.drawLine(cx + 8, cy + 1, cx + 5, cy + 4, color);

  display.drawLine(cx + 9, cy - 7, cx + 13, cy - 3, color);
  display.drawLine(cx + 13, cy - 3, cx + 13, cy + 3, color);
  display.drawLine(cx + 13, cy + 3, cx + 9, cy + 7, color);
}

void drawPlayIcon(int cx, int cy, uint16_t color) {
  display.fillTriangle(
      cx - 6, cy - 9,
      cx - 6, cy + 9,
      cx + 10, cy,
      color
  );
}

void drawPauseIcon(int cx, int cy, uint16_t color) {
  display.fillRoundRect(cx - 9, cy - 9, 6, 18, 2, color);
  display.fillRoundRect(cx + 3, cy - 9, 6, 18, 2, color);
}

void drawMuteIcon(int cx, int cy, uint16_t color) {
  display.fillRect(cx - 12, cy - 4, 5, 8, color);
  display.fillTriangle(
      cx - 7, cy - 7,
      cx, cy,
      cx - 7, cy + 7,
      color
  );

  display.drawLine(cx + 4, cy - 9, cx + 13, cy + 9, color);
  display.drawLine(cx + 4, cy + 9, cx + 13, cy - 9, color);
}

void drawVolumeRingBase() {
  const float startDeg = 135.0f;
  const float totalDeg = 270.0f;
  const int points = 92;

  for (int i = 0; i <= points; i++) {
    float fraction = (float)i / (float)points;
    float angleRad =
        (startDeg + totalDeg * fraction) * DEG_TO_RAD;

    int16_t x = 120 + cosf(angleRad) * 101;
    int16_t y = 120 + sinf(angleRad) * 101;

    display.fillCircle(x, y, 2, COLOR_DIM);
  }
}

void updateVolumeRing(int volume) {
  int safeVolume = constrain(volume, 0, 100);

  const float startDeg = 135.0f;
  const float totalDeg = 270.0f;
  const int points = 92;

  for (int i = 0; i <= points; i++) {
    float fraction = (float)i / (float)points;
    float angleRad =
        (startDeg + totalDeg * fraction) * DEG_TO_RAD;

    int16_t x = 120 + cosf(angleRad) * 101;
    int16_t y = 120 + sinf(angleRad) * 101;

    int pointVolume = (i * 100) / points;

    uint16_t color =
        pointVolume <= safeVolume ? COLOR_ACCENT : COLOR_DIM;

    display.fillCircle(x, y, 2, color);
  }
}

void drawStatusScreen(
    const String &title,
    const String &line1,
    const String &line2
) {
  display.fillScreen(COLOR_BG);

  display.drawCircle(120, 120, 114, COLOR_DIM);
  display.drawCircle(120, 120, 113, COLOR_DIM);

  drawCenteredText(title, 62, 2, COLOR_TEXT);
  drawCenteredText(line1, 106, 2, COLOR_ACCENT);

  if (line2.length()) {
    drawCenteredText(line2, 140, 1, COLOR_DIM);
  }
}

void drawMainStaticLayout() {
  display.fillScreen(COLOR_BG);

  drawVolumeRingBase();

  // Top icon
  drawSpeakerIcon(120, 37, COLOR_TEXT);

  // Optional short display label.
  if (strlen(DISPLAY_LABEL) > 0) {
    drawCenteredText(DISPLAY_LABEL, 56, 2, COLOR_TEXT);
  }

  // Static "VOLUME" caption.
  drawCenteredText("VOLUME", 145, 1, COLOR_ACCENT);

  renderedVolume = -999;
  renderedMuted = !state.muted;
  renderedBridgeConnected = !state.bridgeConnected;
  renderedPlayback = "";
  renderedMode = ScreenMode::MAIN;
}

void updateVolumeDisplay() {
  if (renderedVolume == state.volume) {
    return;
  }

  int shownVolume = state.volume >= 0 ? state.volume : 0;

  updateVolumeRing(shownVolume);

  // Clear only the center area.
  display.fillRect(38, 78, 164, 62, COLOR_BG);

  String volumeText =
      state.volume >= 0 ? String(state.volume) : "--";

  uint8_t textSize =
      volumeText.length() >= 3 ? 6 : 7;

  drawCenteredText(
      volumeText,
      88,
      textSize,
      COLOR_TEXT
  );

  renderedVolume = state.volume;
}

String normalizedPlayback() {
  if (state.playback == "PLAYING") {
    return "PLAYING";
  }

  if (state.playback == "PAUSED_PLAYBACK") {
    return "PAUSED";
  }

  if (state.playback == "STOPPED") {
    return "STOPPED";
  }

  return state.playback;
}

void updatePlaybackIcon() {
  String playback = normalizedPlayback();

  if (
      renderedMuted == state.muted &&
      renderedPlayback == playback
  ) {
    return;
  }

  // Clear only the status icon area.
  display.fillRect(90, 166, 60, 35, COLOR_BG);

  if (state.muted) {
    drawMuteIcon(120, 182, COLOR_MUTE);
  } else if (state.playback == "PLAYING") {
    // When music is currently playing, show pause as the available action.
    drawPauseIcon(120, 182, COLOR_TEXT);
  } else {
    // When paused/stopped, show play as the available action.
    drawPlayIcon(120, 182, COLOR_TEXT);
  }

  renderedMuted = state.muted;
  renderedPlayback = playback;
}

ScreenMode currentScreenMode() {
  if (!state.wifiConnected) {
    return ScreenMode::NO_WIFI;
  }

  if (!state.bridgeConnected && state.haveStatus) {
    return ScreenMode::BRIDGE_OFFLINE;
  }

  if (!state.haveStatus) {
    return ScreenMode::CONNECTING;
  }

  return ScreenMode::MAIN;
}

void drawDisplay() {
  if (!displayDirty) {
    return;
  }

  ScreenMode wanted = currentScreenMode();

  if (wanted != renderedMode) {
    switch (wanted) {
      case ScreenMode::NO_WIFI:
        drawStatusScreen(
            "SONOS KNOB",
            "NO WIFI",
            "reconnecting..."
        );
        break;

      case ScreenMode::BRIDGE_OFFLINE:
        drawStatusScreen(
            "SONOS KNOB",
            "BRIDGE",
            "offline"
        );
        break;

      case ScreenMode::CONNECTING:
        drawStatusScreen(
            "SONOS KNOB",
            "CONNECTING",
            "Sonos..."
        );
        break;

      case ScreenMode::MAIN:
        drawMainStaticLayout();
        break;

      default:
        break;
    }
  }

  if (wanted == ScreenMode::MAIN) {
    updateVolumeDisplay();
    updatePlaybackIcon();
  }

  displayDirty = false;
}

// -----------------------------------------------------------------------------
// Encoder
// -----------------------------------------------------------------------------

int readEncoderAB() {
  int a =
      digitalRead(PIN_ENCODER_CLK) ? 1 : 0;

  int b =
      digitalRead(PIN_ENCODER_DT) ? 1 : 0;

  return (a << 1) | b;
}

int accelerationMultiplier(
    unsigned long now,
    int direction
) {
  if (
      lastDetentAt == 0 ||
      direction != lastDetentDirection
  ) {
    return 1;
  }

  unsigned long dt =
      now - lastDetentAt;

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

  int multiplier =
      accelerationMultiplier(
          now,
          direction
      );

  int delta =
      direction * multiplier;

  lastDetentAt = now;
  lastDetentDirection = direction;
  lastEncoderMovement = now;

  pendingVolumeDelta += delta;

  pendingVolumeDelta =
      constrain(
          pendingVolumeDelta,
          -20,
          20
      );

  // Optimistic UI update.
  if (state.volume >= 0) {
    state.volume =
        clampVolume(
            state.volume + delta
        );

    markDisplayDirty();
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

  int tableIndex =
      (encoderLastAB << 2) | newAB;

  encoderQuarterSteps +=
      ENCODER_TRANSITIONS[tableIndex];

  encoderLastAB = newAB;

  if (
      encoderQuarterSteps >=
      ENCODER_STEPS_PER_DETENT
  ) {
    encoderQuarterSteps = 0;
    onEncoderDetent(+1);
  } else if (
      encoderQuarterSteps <=
      -ENCODER_STEPS_PER_DETENT
  ) {
    encoderQuarterSteps = 0;
    onEncoderDetent(-1);
  }
}

void flushPendingVolume() {
  if (pendingVolumeDelta == 0) {
    return;
  }

  bool timeToFlush =
      (
          millis() -
          lastEncoderMovement >=
          ENCODER_FLUSH_MS
      ) ||
      abs(pendingVolumeDelta) >= 10;

  if (!timeToFlush) {
    return;
  }

  int delta =
      constrain(
          pendingVolumeDelta,
          -10,
          10
      );

  pendingVolumeDelta -= delta;

  Serial.printf(
      "[INFO] Sending volume delta %+d\n",
      delta
  );

  if (!sendRelativeVolume(delta)) {
    Serial.println(
        "[WARN] Volume command failed"
    );

    pendingVolumeDelta = 0;
  }
}

// -----------------------------------------------------------------------------
// Encoder push button
// -----------------------------------------------------------------------------

void updateButton() {
  bool raw =
      digitalRead(PIN_ENCODER_SW);

  if (raw != buttonRaw) {
    buttonRaw = raw;
    buttonChangedAt = millis();
  }

  // Debounce.
  if (
      millis() -
      buttonChangedAt < 25
  ) {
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

  unsigned long heldFor =
      millis() - buttonPressedAt;

  if (heldFor >= LONG_PRESS_MS) {
    Serial.println(
        "[INFO] Long press -> mute toggle"
    );

    toggleMute();
  } else {
    Serial.println(
        "[INFO] Short press -> playback toggle"
    );

    togglePlayback();
  }
}

// -----------------------------------------------------------------------------
// Setup
// -----------------------------------------------------------------------------

void setupDisplay() {
  SPI.begin(
      PIN_LCD_SCL,
      -1,
      PIN_LCD_SDA,
      PIN_LCD_CS
  );

  display.begin(LCD_SPI_FREQUENCY);
  display.setRotation(0);

  COLOR_BG =
      GC9A01A_BLACK;

  COLOR_TEXT =
      GC9A01A_WHITE;

  COLOR_DIM =
      display.color565(
          22,
          48,
          98
      );

  COLOR_ACCENT =
      display.color565(
          30,
          195,
          255
      );

  COLOR_MUTE =
      display.color565(
          255,
          70,
          70
      );

  display.fillScreen(COLOR_BG);

  drawSpeakerIcon(
      120,
      70,
      COLOR_TEXT
  );

  drawCenteredText(
      "SONOS",
      98,
      3,
      COLOR_TEXT
  );

  drawCenteredText(
      "starting...",
      145,
      1,
      COLOR_DIM
  );

  delay(500);

  renderedMode =
      ScreenMode::UNKNOWN;

  markDisplayDirty();
}

void setup() {
  Serial.begin(115200);
  delay(100);

  pinMode(
      PIN_ENCODER_CLK,
      INPUT_PULLUP
  );

  pinMode(
      PIN_ENCODER_DT,
      INPUT_PULLUP
  );

  pinMode(
      PIN_ENCODER_SW,
      INPUT_PULLUP
  );

  encoderLastAB =
      readEncoderAB();

  setupDisplay();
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
      (
          lastStatusPoll == 0 ||
          millis() -
          lastStatusPoll >=
          STATUS_POLL_MS
      )
  ) {
    lastStatusPoll = millis();
    fetchStatus();
  }

  drawDisplay();

  delay(1);
}
