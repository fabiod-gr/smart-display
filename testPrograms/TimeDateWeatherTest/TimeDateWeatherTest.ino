#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <time.h>

// ========================================
// 1. USER SETTINGS
// ========================================

const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

// Example: Atlanta, Georgia
// Replace with your preferred city.
const float LATITUDE = 33.7490;
const float LONGITUDE = -84.3880;
const char* CITY_NAME = "Atlanta";

// US Eastern Time, including daylight saving
const char* TZ_INFO =
  "EST5EDT,M3.2.0/2,M11.1.0/2";

// ========================================
// 2. DISPLAY PINS
// ========================================

#define TFT_CS    10
#define TFT_DC     9
#define TFT_RST    8
#define TFT_MOSI  11
#define TFT_SCLK  12

Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);

// RGB565 colors
#define BG_COLOR      ILI9341_BLACK
#define GREEN         0x07E0
#define GRAY          0x8410
#define BLUE          0x05FF
#define YELLOW        0xFFE0

// ========================================
// 3. WEATHER DATA
// ========================================

float temperatureF = 0;
float humidity = 0;
float windMPH = 0;
int weatherCode = -1;

bool weatherAvailable = false;

unsigned long lastWeatherAttempt = 0;
unsigned long lastClockUpdate = 0;
unsigned long lastWiFiAttempt = 0;

const unsigned long WEATHER_INTERVAL = 900000;
const unsigned long RETRY_INTERVAL = 60000;

// ========================================
// 4. WEATHER CODE DESCRIPTION
// ========================================

const char* weatherDescription(int code) {

  switch (code) {
    case 0: return "Clear sky";

    case 1: return "Mostly clear";
    case 2: return "Partly cloudy";
    case 3: return "Overcast";

    case 45:
    case 48: return "Fog";

    case 51:
    case 53:
    case 55: return "Drizzle";

    case 56:
    case 57: return "Freezing drizzle";

    case 61:
    case 63:
    case 65: return "Rain";

    case 66:
    case 67: return "Freezing rain";

    case 71:
    case 73:
    case 75:
    case 77: return "Snow";

    case 80:
    case 81:
    case 82: return "Rain showers";

    case 85:
    case 86: return "Snow showers";

    case 95:
    case 96:
    case 99: return "Thunderstorm";

    default: return "Unknown";
  }
}

// ========================================
// 5. DRAW BASIC SCREEN
// ========================================

void drawLayout() {

  tft.fillScreen(BG_COLOR);
  tft.setTextWrap(false);

  tft.setTextColor(GREEN);
  tft.setTextSize(2);
  tft.setCursor(10, 10);
  tft.print("MY DESK DISPLAY");

  tft.drawFastHLine(
    10, 38, 300, GRAY
  );

  tft.setTextColor(ILI9341_WHITE);
  tft.setTextSize(1);
  tft.setCursor(10, 45);
  tft.print("DATE:");

  tft.setCursor(10, 150);
  tft.print("CURRENT WEATHER");

  tft.drawFastHLine(
    10, 140, 300, GRAY
  );

  tft.drawFastHLine(
    10, 229, 300, GRAY
  );
}

// ========================================
// 6. UPDATE CLOCK
// ========================================

void drawClock() {

  struct tm timeinfo;

  if (!getLocalTime(&timeinfo, 50)) {
    return;
  }

  char dateBuffer[40];
  char timeBuffer[20];

  strftime(
    dateBuffer,
    sizeof(dateBuffer),
    "%a, %b %d, %Y",
    &timeinfo
  );

  strftime(
    timeBuffer,
    sizeof(timeBuffer),
    "%I:%M:%S %p",
    &timeinfo
  );

  // Clear only clock region to reduce flicker
  tft.fillRect(
    10, 57, 300, 75, BG_COLOR
  );

  tft.setTextColor(ILI9341_WHITE);

  // Date
  tft.setTextSize(2);
  tft.setCursor(10, 60);
  tft.print(dateBuffer);

  // Time
  tft.setTextColor(GREEN);
  tft.setTextSize(3);
  tft.setCursor(10, 96);
  tft.print(timeBuffer);
}

// ========================================
// 7. DRAW WEATHER
// ========================================

void drawWeather() {

  // Clear weather section
  tft.fillRect(
    10, 165, 300, 60, BG_COLOR
  );

  if (!weatherAvailable) {

    tft.setTextSize(2);
    tft.setTextColor(YELLOW);
    tft.setCursor(10, 175);
    tft.print("Weather unavailable");

    return;
  }

  // Temperature
  tft.setTextColor(ILI9341_WHITE);
  tft.setTextSize(3);
  tft.setCursor(10, 166);

  tft.print(temperatureF, 0);
  tft.print(" F");

  // Condition
  tft.setTextColor(BLUE);
  tft.setTextSize(1);
  tft.setCursor(143, 174);
  tft.print(weatherDescription(weatherCode));

  // Humidity and wind
  tft.setTextColor(ILI9341_WHITE);
  tft.setTextSize(1);
  tft.setCursor(10, 205);

  tft.print("Humidity: ");
  tft.print(humidity, 0);
  tft.print("%");

  tft.setCursor(170, 205);
  tft.print("Wind: ");
  tft.print(windMPH, 0);
  tft.print(" mph");
}

// ========================================
// 8. FETCH WEATHER
// ========================================

bool fetchWeather() {

  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }

  WiFiClientSecure client;

  // Prototype only: skips certificate validation.
  // Replace with trusted CA validation for V2.
  client.setInsecure();

  HTTPClient http;

  String url =
    "https://api.open-meteo.com/v1/forecast"
    "?latitude=" + String(LATITUDE, 4) +
    "&longitude=" + String(LONGITUDE, 4) +
    "&current=temperature_2m,"
    "relative_humidity_2m,"
    "weather_code,wind_speed_10m"
    "&temperature_unit=fahrenheit"
    "&wind_speed_unit=mph"
    "&timezone=auto"
    "&forecast_days=1";

  Serial.println("Fetching weather...");

  if (!http.begin(client, url)) {
    Serial.println("HTTP setup failed");
    return false;
  }

  http.setTimeout(10000);

  int status = http.GET();

  if (status != 200) {

    Serial.print("HTTP error: ");
    Serial.println(status);

    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  JsonDocument doc;

  DeserializationError error =
    deserializeJson(doc, payload);

  if (error) {
    Serial.println("JSON parsing failed");
    return false;
  }

  if (doc["current"]["temperature_2m"].isNull() ||
      doc["current"]["relative_humidity_2m"].isNull() ||
      doc["current"]["weather_code"].isNull() ||
      doc["current"]["wind_speed_10m"].isNull()) {

    Serial.println("Weather fields missing");
    return false;
  }

  temperatureF =
    doc["current"]["temperature_2m"].as<float>();

  humidity =
    doc["current"]["relative_humidity_2m"].as<float>();

  weatherCode =
    doc["current"]["weather_code"].as<int>();

  windMPH =
    doc["current"]["wind_speed_10m"].as<float>();

  weatherAvailable = true;

  Serial.print("Temperature: ");
  Serial.println(temperatureF);

  Serial.print("Condition: ");
  Serial.println(weatherDescription(weatherCode));

  return true;
}

// ========================================
// 9. SETUP
// ========================================

void setup() {

  Serial.begin(115200);

  SPI.begin(
    TFT_SCLK, -1, TFT_MOSI, TFT_CS
  );

  tft.begin();
  tft.setRotation(1);

  drawLayout();

  tft.setTextColor(YELLOW);
  tft.setTextSize(2);
  tft.setCursor(10, 90);
  tft.print("Connecting WiFi...");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long start = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - start < 15000) {

    delay(300);
  }

  if (WiFi.status() == WL_CONNECTED) {

    Serial.println("WiFi connected!");

    configTzTime(
      TZ_INFO,
      "pool.ntp.org",
      "time.google.com"
    );

    struct tm timeinfo;

    if (getLocalTime(&timeinfo, 10000)) {
      Serial.println("Time synchronized!");
    } else {
      Serial.println("Time sync pending");
    }

  } else {
    Serial.println("WiFi not connected");
  }

  drawLayout();
  drawClock();
  drawWeather();
}

// ========================================
// 10. MAIN LOOP
// ========================================

void loop() {

  unsigned long now = millis();

  // Reconnect WiFi when needed
  if (WiFi.status() != WL_CONNECTED &&
      now - lastWiFiAttempt >= 10000) {

    lastWiFiAttempt = now;
    WiFi.reconnect();
  }

  // Update clock every second
  if (now - lastClockUpdate >= 1000) {

    lastClockUpdate = now;
    drawClock();
  }

  // Refresh weather periodically
  bool due = (lastWeatherAttempt == 0) ||
             (now - lastWeatherAttempt >=
                (weatherAvailable ?
                 WEATHER_INTERVAL :
                 RETRY_INTERVAL));

  if (due && WiFi.status() == WL_CONNECTED) {

    lastWeatherAttempt = now;

    if (fetchWeather()) {
      Serial.println("Weather updated!");
    } else {
      Serial.println("Weather request failed");
    }

    drawWeather();
  }

  delay(10);
}
