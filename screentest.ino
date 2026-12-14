#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>

// ESP32-S3 pin assignments
#define TFT_CS    10
#define TFT_DC     9
#define TFT_RST    8
#define TFT_MOSI  11
#define TFT_SCLK  12

Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);

void setup() {
  Serial.begin(115200);

  // Initialize SPI using our selected pins
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);

  // Initialize LCD
  tft.begin();
  tft.setRotation(1);

  // Clear the screen
  tft.fillScreen(ILI9341_BLACK);

  // Project title
  tft.setTextColor(ILI9341_GREEN);
  tft.setTextSize(3);
  tft.setCursor(20, 25);
  tft.println("Spotify");

  // Subtitle
  tft.setTextColor(ILI9341_WHITE);
  tft.setTextSize(2);
  tft.setCursor(20, 75);
  tft.println("Display V1");

  // Draw a mock album art square
  tft.fillRect(20, 120, 90, 90, ILI9341_BLUE);

  // Mock song information
  tft.setCursor(130, 135);
  tft.println("Song Title");

  tft.setTextSize(1);
  tft.setCursor(130, 170);
  tft.println("Artist Name");

  // Progress bar
  tft.fillRect(20, 225, 280, 5, ILI9341_DARKGREY);
  tft.fillRect(20, 225, 100, 5, ILI9341_GREEN);

  Serial.println("Display initialized!");
}

void loop() {
  // Nothing needed yet
}
