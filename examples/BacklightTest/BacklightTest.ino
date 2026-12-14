// ESP32-S3 / ILI9341 backlight isolation test. No Wi-Fi or knob sampling.
// GPIO 13 drives the module's active-high backlight control input.
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>

constexpr uint8_t TFT_CS = 10, TFT_DC = 9, TFT_RST = 8;
constexpr uint8_t TFT_MOSI = 11, TFT_SCLK = 12;
constexpr uint8_t MODE_PIN = 7, BACKLIGHT_PIN = 13;
Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);
bool usingPWM = false;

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
  tft.fillScreen(0x8410);
  tft.setTextColor(ILI9341_WHITE, ILI9341_BLACK);
  tft.setTextSize(2);
  tft.setCursor(16, 24);
  tft.print("BACKLIGHT TEST");
  tft.setTextSize(1);
  tft.setCursor(16, 175);
  tft.print("Press Mode to switch brightness");
  tft.setCursor(16, 195);
  tft.print("Wi-Fi and brightness knob disabled");
  setBacklight(false);
}

void loop() {
  // Update only the label on a debounced press. Leave the image static
  // between presses so display traffic cannot cause periodic flashes.
  static int previous = HIGH;
  static int stable = HIGH;
  static uint32_t changedAt = 0;
  int reading = digitalRead(MODE_PIN);
  if (reading != previous) {
    previous = reading;
    changedAt = millis();
  }
  if (reading != stable && millis() - changedAt >= 30) {
    stable = reading;
    if (stable == LOW) setBacklight(!usingPWM);
  }
  delay(5);
}
