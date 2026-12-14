// ESP32-S3 / ILI9341 backlight isolation test. Wi-Fi starts off.
// GPIO 13 drives the module's active-high backlight control input.
#include <SPI.h>
#include <WiFi.h>
#include <ping/ping_sock.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>

constexpr uint8_t TFT_CS = 10, TFT_DC = 9, TFT_RST = 8;
constexpr uint8_t TFT_MOSI = 11, TFT_SCLK = 12;
constexpr uint8_t MODE_PIN = 7, BACKLIGHT_PIN = 13;
constexpr uint8_t NEXT_PIN = 6, PLAY_PIN = 5;
Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);
bool usingPWM = false;
enum RadioTest { RADIO_OFF, SAVE_POWER, STAY_AWAKE };
RadioTest radio = RADIO_OFF;
esp_ping_handle_t pingSession = nullptr;
uint32_t startedAt = 0;

void stopTraffic() {
  if (!pingSession) return;
  esp_ping_stop(pingSession);
  esp_ping_delete_session(pingSession);
  pingSession = nullptr;
}

void toggleTraffic() {
  if (pingSession) {
    stopTraffic();
    return;
  }
  if (radio == RADIO_OFF || WiFi.status() != WL_CONNECTED) return;
  // Use the local gateway so the comparison needs no Spotify or web service.
  esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
  if (!ipaddr_aton(WiFi.gatewayIP().toString().c_str(), &config.target_addr)) return;
  config.count = ESP_PING_COUNT_INFINITE;
  config.data_size = 512;
  config.interval_ms = 1000;
  esp_ping_callbacks_t callbacks = {};
  if (esp_ping_new_session(&config, &callbacks, &pingSession) == ESP_OK &&
      esp_ping_start(pingSession) != ESP_OK) stopTraffic();
}

void cycleRadio() {
  if (radio == STAY_AWAKE) {
    stopTraffic();
    if (WiFi.mode(WIFI_OFF)) radio = RADIO_OFF;
    return;
  }
  if (radio == RADIO_OFF) {
    startedAt = millis();
    WiFi.begin();  // Reuse the ESP32's saved network, without copying secrets.
  }
  bool sleep = radio == RADIO_OFF;
  if (WiFi.setSleep(sleep)) radio = sleep ? SAVE_POWER : STAY_AWAKE;
}

void showRadio() {
  static const char* previous = nullptr;
  const char* label = "Wi-Fi off";
  if (radio != RADIO_OFF) {
    if (WiFi.status() != WL_CONNECTED) {
      stopTraffic();
      label = millis() - startedAt < 15000 ? "Connecting..." : "Not connected";
    } else if (radio == SAVE_POWER) {
      label = pingSession ? "Save power + ping" : "Save power";
    } else {
      label = pingSession ? "Awake + ping" : "Awake";
    }
  }
  if (previous == label) return;
  previous = label;
  tft.setTextSize(2);
  tft.setCursor(16, 126);
  tft.printf("%-20s", label);
}

void setBacklight(bool half) {
  if (half) {
    if (ledcAttach(BACKLIGHT_PIN, 20000, 8)) {
      usingPWM = ledcWrite(BACKLIGHT_PIN, 128);
      if (!usingPWM) ledcDetach(BACKLIGHT_PIN);
    }
  } else if (usingPWM) {
    ledcDetach(BACKLIGHT_PIN);
    usingPWM = false;
  }

  if (!usingPWM) {
    pinMode(BACKLIGHT_PIN, OUTPUT);
    digitalWrite(BACKLIGHT_PIN, HIGH);
  }
  tft.setTextSize(2);
  tft.setCursor(16, 94);
  if (half && !usingPWM) {
    tft.print("PWM failed - steady ");
  } else {
    tft.print(usingPWM ? "50% fixed PWM       " : "100% steady GPIO    ");
  }
}

void setup() {
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.begin();
  tft.setRotation(1);
  pinMode(MODE_PIN, INPUT_PULLUP);
  pinMode(NEXT_PIN, INPUT_PULLUP);
  pinMode(PLAY_PIN, INPUT_PULLUP);
  tft.fillScreen(0x8410);
  tft.setTextColor(ILI9341_WHITE, ILI9341_BLACK);
  tft.setTextSize(2);
  tft.setCursor(16, 24);
  tft.print("BACKLIGHT TEST");
  tft.setTextSize(1);
  tft.setCursor(16, 175);
  tft.print("Mode: brightness    Next: Wi-Fi mode");
  tft.setCursor(16, 195);
  tft.print("Play: toggle router ping when connected");
  setBacklight(false);
  showRadio();
}

void loop() {
  // Update only the label on a debounced press. Leave the image static
  // between presses so display traffic cannot cause periodic flashes.
  static const uint8_t pins[] = {MODE_PIN, NEXT_PIN, PLAY_PIN};
  static uint8_t previous[] = {HIGH, HIGH, HIGH};
  static uint8_t stable[] = {HIGH, HIGH, HIGH};
  static uint32_t changedAt[3] = {};
  for (int i = 0; i < 3; ++i) {
    int reading = digitalRead(pins[i]);
    if (reading != previous[i]) {
      previous[i] = reading;
      changedAt[i] = millis();
    }
    if (reading == stable[i] || millis() - changedAt[i] < 30) continue;
    stable[i] = reading;
    if (reading == HIGH) continue;
    if (pins[i] == MODE_PIN) setBacklight(!usingPWM);
    if (pins[i] == NEXT_PIN) cycleRadio();
    if (pins[i] == PLAY_PIN) toggleTraffic();
  }
  showRadio();
  delay(5);
}
