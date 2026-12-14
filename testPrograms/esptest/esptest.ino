
#include <WiFi.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>

// ===================================
// WIFI SETTINGS
// ===================================

const char* ssid = "WIFI_NAME";
const char* password = "WIFI_PASSWORD";

// ===================================
// LCD PINS (SAME AS PHASE 1)
// ===================================

#define TFT_CS    10
#define TFT_DC     9
#define TFT_RST    8
#define TFT_MOSI  11
#define TFT_SCLK  12

Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);

// ===================================
// COLORS
// ===================================

#define SPOTIFY_GREEN 0x07E0
#define BG_COLOR     ILI9341_BLACK

// ===================================
// WIFI TIMERS
// ===================================

unsigned long lastReconnect = 0;
unsigned long lastDisplayUpdate = 0;

bool wasConnected = false;

// ===================================
// DRAW WIFI SCREEN
// ===================================

void drawWiFiScreen() {

  tft.fillScreen(BG_COLOR);

  // Header
  tft.setTextColor(SPOTIFY_GREEN);
  tft.setTextSize(2);
  tft.setCursor(15, 15);
  tft.println("Spotify Display");

  tft.drawFastHLine(
    15, 45, 290, ILI9341_DARKGREY
  );

  if (WiFi.status() == WL_CONNECTED) {

    tft.setTextColor(SPOTIFY_GREEN);
    tft.setCursor(15, 60);
    tft.println("WiFi Connected!");

    // Network name
    tft.setTextColor(ILI9341_WHITE);
    tft.setTextSize(1);
    tft.setCursor(15, 105);
    tft.println("NETWORK:");

    tft.setTextSize(2);
    tft.setCursor(15, 120);
    tft.println(WiFi.SSID());

    // IP address
    tft.setTextSize(1);
    tft.setCursor(15, 155);
    tft.println("IP ADDRESS:");

    tft.setTextSize(2);
    tft.setCursor(15, 170);
    tft.println(WiFi.localIP());

    // Signal strength
    tft.setTextSize(1);
    tft.setCursor(15, 205);
    tft.print("SIGNAL: ");
    tft.print(WiFi.RSSI());
    tft.println(" dBm");

  } else {

    tft.setTextColor(ILI9341_YELLOW);
    tft.setCursor(15, 75);
    tft.println("Connecting...");

    tft.setTextSize(1);
    tft.setTextColor(ILI9341_WHITE);
    tft.setCursor(15, 115);
    tft.println("Checking WiFi connection");
  }
}

// ===================================
// SETUP
// ===================================

void setup() {

  Serial.begin(115200);

  // Initialize LCD
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);

  tft.begin();
  tft.setRotation(1);
  tft.fillScreen(BG_COLOR);

  tft.setTextColor(SPOTIFY_GREEN);
  tft.setTextSize(2);
  tft.setCursor(15, 30);
  tft.println("Starting WiFi...");

  // Connect to WiFi
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  Serial.println("Connecting to WiFi...");

  drawWiFiScreen();
}

// ===================================
// MAIN LOOP
// ===================================

void loop() {

  bool connected = WiFi.status() == WL_CONNECTED;

  // Detect a connection change
  if (connected != wasConnected) {

    wasConnected = connected;

    if (connected) {

      Serial.println("WiFi Connected!");
      Serial.print("IP: ");
      Serial.println(WiFi.localIP());

    } else {

      Serial.println("WiFi Disconnected!");
    }

    drawWiFiScreen();
  }

  // Retry connection every 10 seconds
  if (!connected &&
      millis() - lastReconnect >= 10000) {

    Serial.println("Retrying WiFi...");
    WiFi.reconnect();

    lastReconnect = millis();
  }

  // Refresh screen every 5 seconds
  if (millis() - lastDisplayUpdate >= 5000) {

    if (connected) {
      Serial.print("RSSI: ");
      Serial.println(WiFi.RSSI());
    }

    drawWiFiScreen();

    lastDisplayUpdate = millis();
  }
}
