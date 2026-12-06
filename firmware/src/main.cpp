#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>

#include <soc/gpio_reg.h>

#include "config.h"
#include "screens.h"

// Screen designs selectable with SCREEN_DESIGN in config.h.
#define SCREEN_DESIGN_DOT_RING 1    // 1a: dot ring
#define SCREEN_DESIGN_FILL_LEVEL 2  // 1c: fill level

#ifndef SCREEN_DESIGN
#define SCREEN_DESIGN SCREEN_DESIGN_FILL_LEVEL
#endif

#if SCREEN_DESIGN != SCREEN_DESIGN_DOT_RING && SCREEN_DESIGN != SCREEN_DESIGN_FILL_LEVEL
#error "SCREEN_DESIGN must be SCREEN_DESIGN_DOT_RING or SCREEN_DESIGN_FILL_LEVEL"
#endif

// What to do with a room name that is too wide for the screen.
#define ROOM_LABEL_ELLIPSIS 1  // cut off with "..."
#define ROOM_LABEL_SCROLL 2    // scroll sideways

#ifndef ROOM_LABEL_OVERFLOW
#define ROOM_LABEL_OVERFLOW ROOM_LABEL_ELLIPSIS
#endif

#if ROOM_LABEL_OVERFLOW != ROOM_LABEL_ELLIPSIS && ROOM_LABEL_OVERFLOW != ROOM_LABEL_SCROLL
#error "ROOM_LABEL_OVERFLOW must be ROOM_LABEL_ELLIPSIS or ROOM_LABEL_SCROLL"
#endif

// Options added after the first release; defaults keep older config.h files working.
#ifndef BRIDGE_OFFLINE_AFTER_FAILURES
#define BRIDGE_OFFLINE_AFTER_FAILURES 3
#endif

#ifndef STATUS_POLL_OFFLINE_MS
#define STATUS_POLL_OFFLINE_MS 20000
#endif

#ifndef DISPLAY_LABEL
#define DISPLAY_LABEL ""
#endif

// 1 flips which way turns the volume up, without rewiring CLK and DT.
#ifndef ENCODER_REVERSE
#define ENCODER_REVERSE 0
#endif

Adafruit_GC9A01A display(PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_RST);

struct AppState {
  bool wifiConnected = false;
  bool bridgeConnected = false;
  bool muted = false;
  bool haveStatus = false;

  int volume = -1;
  String playback = "UNKNOWN";
  String groupName = "";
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
bool displayDirty = true;

unsigned long lastStatusPoll = 0;
bool statusPollDue = true;
int bridgeFailures = 0;
unsigned long lastWifiAttempt = 0;

// Rotary encoder state.
//
// The encoder is decoded in a pin-change interrupt, so clicks made while the
// main loop is blocked (an HTTP request to the bridge, a redraw) are not
// lost. The interrupt queues each detent with its time; the main loop drains
// the queue and applies acceleration using those times.
struct EncoderEvent {
  uint32_t at;
  int8_t direction;
};

constexpr uint8_t ENCODER_QUEUE_SIZE = 64;  // power of two

volatile EncoderEvent encoderQueue[ENCODER_QUEUE_SIZE];
volatile uint8_t encoderQueueHead = 0;  // written by the interrupt only
volatile uint8_t encoderQueueTail = 0;  // written by the main loop only

// Interrupt-only decoder state.
uint8_t encoderLastAB = 0;
uint8_t encoderRestAB = 0;  // AB at a detent, read at boot
int8_t encoderQuarterSteps = 0;

int pendingVolumeDelta = 0;
unsigned long lastEncoderMovement = 0;
unsigned long lastDetentAt = 0;
int lastDetentDirection = 0;

DRAM_ATTR const int8_t ENCODER_TRANSITIONS[16] = {
    0, -1, +1, 0,
    +1, 0, 0, -1,
    -1, 0, 0, +1,
    0, +1, -1, 0
};

// Button state.
//
// Like the encoder, the button is captured in a pin-change interrupt: every
// edge is queued with its time and level, and the main loop replays the edges
// through the debounce. Presses made while the loop is blocked are not lost,
// and their length is measured from when they really happened.
constexpr unsigned long BUTTON_DEBOUNCE_MS = 25;

struct ButtonEdge {
  uint32_t at;
  uint8_t level;
};

constexpr uint8_t BUTTON_QUEUE_SIZE = 32;  // power of two

volatile ButtonEdge buttonQueue[BUTTON_QUEUE_SIZE];
volatile uint8_t buttonQueueHead = 0;  // written by the interrupt only
volatile uint8_t buttonQueueTail = 0;  // written by the main loop only

bool buttonStable = HIGH;
bool buttonCandidateLevel = HIGH;
bool buttonCandidatePending = false;
unsigned long buttonCandidateAt = 0;
unsigned long buttonPressedAt = 0;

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

// A failed request only marks the bridge offline after several in a row, so a
// single slow reply (e.g. while the bridge rediscovers Sonos) does not flash
// the offline screen.
void recordBridgeFailure() {
  bridgeFailures++;

  if (bridgeFailures >= BRIDGE_OFFLINE_AFTER_FAILURES) {
    markBridgeOffline();
  }
}

// Status polls back off while the bridge keeps failing.
unsigned long statusPollInterval() {
  unsigned long interval = STATUS_POLL_MS;

  for (int i = 0; i < bridgeFailures && interval < STATUS_POLL_OFFLINE_MS; i++) {
    interval *= 2;
  }

  return min(interval, (unsigned long)STATUS_POLL_OFFLINE_MS);
}

void applyJsonState(JsonDocument &doc) {
  bool changed = false;

  if (doc["volume"].is<int>()) {
    // Clicks not yet sent stay visible on top of the reported volume.
    int value = clampVolume(doc["volume"].as<int>() + pendingVolumeDelta);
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

  if (doc["group_name"].is<const char *>()) {
    String value = String(doc["group_name"].as<const char *>());
    if (value != state.groupName) {
      state.groupName = value;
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

  // setTimeout() only covers reading the reply; without a connect timeout an
  // unreachable bridge blocks for the 5 s library default.
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);

  if (!http.begin(url)) {
    recordBridgeFailure();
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
    recordBridgeFailure();
    return false;
  }

  DeserializationError error = deserializeJson(response, payload);
  if (error) {
    Serial.printf("[WARN] JSON parse error: %s\n", error.c_str());
    recordBridgeFailure();
    return false;
  }

  bridgeFailures = 0;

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

    statusPollDue = true;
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
// Display
// -----------------------------------------------------------------------------

void updateEncoder();

void flushDisplayRows(int y, int rows, const uint16_t *pixels, void *) {
  display.drawRGBBitmap(
      0,
      y,
      const_cast<uint16_t *>(pixels),
      screens::kSize,
      rows
  );
}

// Apply queued clicks while a redraw is being pushed to the panel, so the
// volume shown keeps up with the knob.
void pollInputWhileDrawing(void *) {
  updateEncoder();
}

screens::Renderer screen(
    static_cast<screens::Design>(SCREEN_DESIGN),
    static_cast<screens::RoomOverflow>(ROOM_LABEL_OVERFLOW),
    flushDisplayRows,
    pollInputWhileDrawing
);

const char *roomLabel() {
  if (strlen(DISPLAY_LABEL) > 0) {
    return DISPLAY_LABEL;
  }

  return state.groupName.c_str();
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

  // Cleared first: the encoder can mark the display dirty again mid-redraw.
  displayDirty = false;

  ScreenMode wanted = currentScreenMode();

  if (wanted == ScreenMode::MAIN) {
    screen.drawMain({state.volume, state.muted, roomLabel()});
  } else if (wanted != renderedMode) {
    switch (wanted) {
      case ScreenMode::NO_WIFI:
        screen.drawStatus({"SONOS KNOB", "No Wi-Fi", "reconnecting..."});
        break;

      case ScreenMode::BRIDGE_OFFLINE:
        screen.drawStatus({"SONOS KNOB", "Bridge offline", BRIDGE_URL});
        break;

      case ScreenMode::CONNECTING:
        screen.drawStatus({"SONOS KNOB", "Connecting", "to Sonos..."});
        break;

      default:
        break;
    }
  }

  renderedMode = wanted;
}

// -----------------------------------------------------------------------------
// Encoder
// -----------------------------------------------------------------------------

IRAM_ATTR uint8_t readEncoderAB() {
  // Direct register read: fast and safe inside the interrupt.
  uint32_t levels = REG_READ(GPIO_IN_REG);
  uint8_t a = (levels >> PIN_ENCODER_CLK) & 1;
  uint8_t b = (levels >> PIN_ENCODER_DT) & 1;

  return (a << 1) | b;
}

IRAM_ATTR bool encoderAtRest(uint8_t ab) {
  if (ENCODER_STEPS_PER_DETENT >= 4) {
    return ab == encoderRestAB;
  }

  if (ENCODER_STEPS_PER_DETENT == 2) {
    // Half-step encoders rest in both the boot state and its opposite.
    return ab == encoderRestAB || ab == (encoderRestAB ^ 3);
  }

  return true;
}

IRAM_ATTR void onEncoderChange() {
  uint8_t ab = readEncoderAB();

  if (ab == encoderLastAB) {
    return;
  }

  encoderQuarterSteps += ENCODER_TRANSITIONS[(encoderLastAB << 2) | ab];
  encoderLastAB = ab;

  if (!encoderAtRest(ab)) {
    return;
  }

  // A detent counts once the knob settles at a rest position after moving at
  // least half a detent. Missed transitions (fast turns, contact bounce) then
  // cannot make the count drift: it starts from zero at every rest position.
  int8_t half = ENCODER_STEPS_PER_DETENT >= 2 ? ENCODER_STEPS_PER_DETENT / 2 : 1;
  int8_t direction = 0;

  if (encoderQuarterSteps >= half) {
    direction = +1;
  } else if (encoderQuarterSteps <= -half) {
    direction = -1;
  }

  encoderQuarterSteps = 0;

  if (direction == 0) {
    return;
  }

#if ENCODER_REVERSE
  direction = -direction;
#endif

  uint8_t head = encoderQueueHead;
  uint8_t next = (head + 1) & (ENCODER_QUEUE_SIZE - 1);

  if (next == encoderQueueTail) {
    return;  // Queue full; far more clicks than can be applied anyway.
  }

  encoderQueue[head].at = millis();
  encoderQueue[head].direction = direction;
  encoderQueueHead = next;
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

void onEncoderDetent(int direction, unsigned long now) {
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

  int previousPending = pendingVolumeDelta;

  pendingVolumeDelta =
      constrain(
          pendingVolumeDelta + delta,
          -20,
          20
      );

  // Clicks beyond the pending limit are dropped, so they are not shown either.
  int accepted = pendingVolumeDelta - previousPending;

  // Optimistic UI update.
  if (state.volume >= 0 && accepted != 0) {
    state.volume =
        clampVolume(
            state.volume + accepted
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

// Applies the clicks queued by the encoder interrupt.
void updateEncoder() {
  while (encoderQueueTail != encoderQueueHead) {
    uint8_t tail = encoderQueueTail;
    unsigned long at = encoderQueue[tail].at;
    int direction = encoderQueue[tail].direction;

    encoderQueueTail = (tail + 1) & (ENCODER_QUEUE_SIZE - 1);
    onEncoderDetent(direction, at);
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

    // Fetch the real volume soon to replace the optimistic one.
    statusPollDue = true;
  }
}

// -----------------------------------------------------------------------------
// Encoder push button
// -----------------------------------------------------------------------------

IRAM_ATTR void onButtonChange() {
  uint8_t level = (REG_READ(GPIO_IN_REG) >> PIN_ENCODER_SW) & 1;
  uint8_t head = buttonQueueHead;
  uint8_t next = (head + 1) & (BUTTON_QUEUE_SIZE - 1);

  if (next == buttonQueueTail) {
    return;  // Queue full; updateButton() falls back to the pin level.
  }

  buttonQueue[head].at = millis();
  buttonQueue[head].level = level;
  buttonQueueHead = next;
}

// Acts on a debounced level change that started at `at`.
void applyButtonLevel(bool level, unsigned long at) {
  if (level == buttonStable) {
    return;
  }

  buttonStable = level;

  if (buttonStable == LOW) {
    buttonPressedAt = at;
    return;
  }

  unsigned long heldFor =
      at - buttonPressedAt;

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

// A level counts once it lasted BUTTON_DEBOUNCE_MS without another edge.
void onButtonEdge(bool level, unsigned long at) {
  if (
      buttonCandidatePending &&
      at - buttonCandidateAt >= BUTTON_DEBOUNCE_MS
  ) {
    applyButtonLevel(buttonCandidateLevel, buttonCandidateAt);
  }

  buttonCandidateLevel = level;
  buttonCandidateAt = at;
  buttonCandidatePending = true;
}

void updateButton() {
  while (buttonQueueTail != buttonQueueHead) {
    uint8_t tail = buttonQueueTail;
    unsigned long at = buttonQueue[tail].at;
    bool level = buttonQueue[tail].level;

    buttonQueueTail = (tail + 1) & (BUTTON_QUEUE_SIZE - 1);
    onButtonEdge(level, at);
  }

  if (buttonQueueTail != buttonQueueHead) {
    return;  // An edge arrived meanwhile; it is replayed next time with its time.
  }

  bool level = digitalRead(PIN_ENCODER_SW);

  if (!buttonCandidatePending) {
    // Safety net for edges that were not queued (queue full).
    if (level != buttonStable) {
      onButtonEdge(level, millis());
    }
    return;
  }

  if (millis() - buttonCandidateAt >= BUTTON_DEBOUNCE_MS) {
    buttonCandidatePending = false;

    if (level == buttonCandidateLevel) {
      applyButtonLevel(buttonCandidateLevel, buttonCandidateAt);
    }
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

  screen.drawStatus({"SONOS KNOB", "Starting", ""});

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

  // The knob rests at a detent at power-on; that pin state marks a detent.
  encoderLastAB =
      readEncoderAB();
  encoderRestAB = encoderLastAB;

  attachInterrupt(
      digitalPinToInterrupt(PIN_ENCODER_CLK),
      onEncoderChange,
      CHANGE
  );

  attachInterrupt(
      digitalPinToInterrupt(PIN_ENCODER_DT),
      onEncoderChange,
      CHANGE
  );

  attachInterrupt(
      digitalPinToInterrupt(PIN_ENCODER_SW),
      onButtonChange,
      CHANGE
  );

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
          statusPollDue ||
          millis() -
          lastStatusPoll >=
          statusPollInterval()
      )
  ) {
    statusPollDue = false;
    fetchStatus();

    // Measured from the end of the request, so a slow or failing bridge
    // still leaves the loop time to read the encoder and button.
    lastStatusPoll = millis();
  }

  drawDisplay();
  screen.tick(millis());

  delay(1);
}
