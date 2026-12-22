#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <SPI.h>
#include <StreamString.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <TJpg_Decoder.h>
#include <U8g2_for_Adafruit_GFX.h>
#include <time.h>

#include "secrets.h"

// ========================================
// 1. DISPLAY PINS
// ========================================

#define TFT_CS    10
#define TFT_DC     9
#define TFT_RST    8
#define TFT_MOSI  11
#define TFT_SCLK  12

Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);
U8G2_FOR_ADAFRUIT_GFX japaneseText;

// ========================================
// 2. COLORS AND DISPLAY LAYOUT
// ========================================

#define BG     ILI9341_BLACK
#define WHITE  ILI9341_WHITE
#define ACCENT 0x349F
#define GRAY   0x8410
#define DIM    0xBDF7

enum DisplayMode { COMBINED, MUSIC_ONLY, WEATHER_ONLY };
DisplayMode displayMode = COMBINED;
const int MAX_ART_SIZE = 160;
int artX = 170, artY = 23, artSize = 140;

const int TEXT_X = 170;
const int TEXT_W = 140;
const int MUSIC_LABEL_W = 93;  // 93 source pixels at 1.5x fit the 140 px column.

int barX = 170;
const int BAR_Y = 210;
int barW = 140;

// ========================================
// 3. SPOTIFY CONFIGURATION
// ========================================

const char* TOKEN_URL =
  "https://accounts.spotify.com/api/token";

const char* SPOTIFY_URL =
  "https://api.spotify.com/v1/me/player/currently-playing";


const uint32_t POLL_MS = 1800;
const uint32_t IDLE_POLL_MS = 3000;
const uint32_t PLAYBACK_GRACE_MS = 10000;
const uint32_t WIFI_RETRY_MS = 10000;
const uint32_t TOKEN_RETRY_MS = 30000;
const uint32_t ART_RETRY_MS = 60000;

const size_t MAX_JPEG_BYTES = 160000;

// With automatic location disabled, use these manual settings instead.
const bool AUTO_LOCATION = true;
const float WEATHER_LATITUDE = 33.7490;
const float WEATHER_LONGITUDE = -84.3880;
const char* WEATHER_CITY = "Atlanta";
const char* LOCAL_TIME_ZONE = "EST5EDT,M3.2.0/2,M11.1.0/2";
const uint32_t WEATHER_INTERVAL_MS = 900000;
const uint32_t WEATHER_RETRY_MS = 60000;

float latitude = WEATHER_LATITUDE, longitude = WEATHER_LONGITUDE;
String city = AUTO_LOCATION ? "" : WEATHER_CITY;
bool locationFailed = false;
bool haveUtcOffset = false;
int32_t utcOffset = 0;
uint32_t nextLocationAttempt = 0;

struct ForecastDay {
  char weekday[4];
  int code, high, low;
};
ForecastDay forecast[3];
int weatherDay = -1;
float weatherTemperature = 0;
float weatherHumidity = 0;
float weatherWind = 0;
int weatherCode = -1;
bool weatherAvailable = false;
uint32_t lastWeatherAttempt = 0;
bool weatherAttempted = false;
bool lastWeatherSucceeded = false;

// ========================================
// 4. AUTHENTICATION VARIABLES
// ========================================

Preferences spotifyStorage;

String spotifyAccessToken;
String spotifyRefreshToken;

uint32_t tokenReceivedAt = 0;
uint32_t tokenLifetimeMs = 0;

uint32_t nextTokenAttempt = 0;

bool tokenValid = false;
bool authorizationRequired = false;
bool nvsReady = false;

// ========================================
// 5. PLAYBACK VARIABLES
// ========================================

String trackId;
String songTitle;
String artistName;
String albumName;

String artworkURL;
String renderedArtURL;

uint32_t progressAtSync = 0;
uint32_t durationMs = 0;
uint32_t progressSyncMillis = 0;

bool isPlaying = false;
bool hasTrack = false;
bool artworkReady = false;

uint32_t nextPollAt = 0;
uint32_t lastWiFiAttempt = 0;
uint32_t lastProgressDraw = 0;
uint32_t lastArtAttempt = 0;

int previousBarWidth = -1;
int previousElapsedSecond = -1;

String lastStatus;

// Sample switches independently of blocking HTTPS requests. Only loop()
// touches the display and Spotify, so neither needs a cross-task lock.
enum Button { PREVIOUS_TRACK, PLAY_PAUSE, NEXT_TRACK, MODE_BUTTON };
const uint8_t BUTTON_PINS[] = {4, 5, 6, 7};
const uint8_t POT_PIN = 1;
const uint8_t BACKLIGHT_PIN = 13;  // Active-high PWM input on a backlight driver
const bool BACKLIGHT_ACTIVE_LOW = false;
// Arduino-ESP32 4.0 accepts 2^resolution for a constant high output.
const int BACKLIGHT_FULL = 256;
QueueHandle_t presses;
uint32_t rateLimitUntil = 0;

int readKnob() {
  // Drop high and low outliers before averaging each batch of ADC samples.
  int sum = 0, low = 4095, high = 0;
  for (int i = 0; i < 8; ++i) {
    int sample = analogRead(POT_PIN);
    sum += sample;
    low = min(low, sample);
    high = max(high, sample);
  }
  return (sum - low - high) / 6;
}

void sampleControls(void*) {
  uint8_t history[4] = {};
  bool down[4] = {};
  analogReadResolution(12);
  analogRead(POT_PIN);  // Register the ADC channel before configuring attenuation.
  analogSetPinAttenuation(POT_PIN, ADC_11db);
  bool pwm = ledcAttach(BACKLIGHT_PIN, 20000, 8);
  if (!pwm) Serial.println("Backlight PWM setup failed");
  int filtered = readKnob();
  int accepted = -4096;
  int previousDuty = -1;
  uint32_t lastSample = millis() - 25;
  uint32_t lastChange = 0;
  bool report = false;
  for (;;) {
    for (uint8_t i = 0; i < 4; ++i) {
      history[i] = ((history[i] << 1) | (digitalRead(BUTTON_PINS[i]) == LOW)) & 0x1F;
      if (history[i] == 0) down[i] = false;
      if (history[i] == 0x1F && !down[i]) {
        down[i] = true;
        if (i == PLAY_PAUSE) Serial.println("Play/Pause pressed on GPIO 5");
        if (xQueueSend(presses, &i, 0) != pdTRUE) Serial.println("Button queue full");
      }
    }
    uint32_t now = millis();
    if (pwm && now - lastSample >= 25) {
      lastSample = now;
      filtered = (3 * filtered + readKnob() + 2) / 4;
      // Hold the PWM register steady until the knob has moved about 1.5%.
      if (abs(filtered - accepted) >= 64) {
        accepted = filtered;
        int level = constrain(filtered, 80, 3960) - 80;
        int duty = 12 + (BACKLIGHT_FULL - 12UL) * level * level / (3880UL * 3880UL);
        if (duty != previousDuty) {
          int output = BACKLIGHT_ACTIVE_LOW ? BACKLIGHT_FULL - duty : duty;
          if (!ledcWrite(BACKLIGHT_PIN, output)) {
            Serial.println("GPIO 13 PWM write failed");
            pwm = false;
          }
          previousDuty = duty;
          lastChange = now;
          report = true;
        }
      }
    }
    if (report && now - lastChange >= 250) {
      Serial.printf("Knob GPIO 1: %d, GPIO 13 duty: %d/256\n",
                    accepted, pwm ? (int)ledcRead(BACKLIGHT_PIN) : -1);
      report = false;
    }
    delay(5);
  }
}

// ========================================
// 6. TIME AND TLS
// ========================================

// Synchronize time before HTTPS
// certificate verification.

bool synchronizeTime() {

  configTzTime(
    AUTO_LOCATION ? "UTC0" : LOCAL_TIME_ZONE,
    "pool.ntp.org",
    "time.google.com"
  );

  struct tm timeInfo;

  if (!getLocalTime(&timeInfo, 15000)) {
    Serial.println("NTP synchronization failed");
    return false;
  }

  Serial.println("System time synchronized");
  return true;
}

// Configure a secure HTTPS client.
// Requires a recent ESP32 Arduino core.

void configureTLS(WiFiClientSecure& client) {
  client.useBuiltinCACertBundle();
  client.setTimeout(15000);
}

// ========================================
// 7. URL ENCODING
// ========================================

String urlEncode(const String& value) {

  String result;

  const char* hex = "0123456789ABCDEF";

  for (size_t i = 0; i < value.length(); i++) {

    uint8_t c = (uint8_t)value[i];

    if (
      (c >= 'A' && c <= 'Z') ||
      (c >= 'a' && c <= 'z') ||
      (c >= '0' && c <= '9') ||
      c == '-' || c == '_' ||
      c == '.' || c == '~'
    ) {
      result += (char)c;
    } else {
      result += '%';
      result += hex[c >> 4];
      result += hex[c & 15];
    }
  }

  return result;
}

// ========================================
// 8. TOKEN STORAGE
// ========================================

void loadRefreshToken() {

  nvsReady = spotifyStorage.begin(
    "spotify", false
  );

  if (nvsReady) {
    spotifyRefreshToken =
      spotifyStorage.getString("refresh", "");
  }

  String initialToken = INITIAL_REFRESH_TOKEN;
  String savedInitial = nvsReady
    ? spotifyStorage.getString("bootstrap", "") : "";
  bool initialConfigured = !initialToken.isEmpty() &&
    initialToken != "YOUR_SPOTIFY_REFRESH_TOKEN";

  // A changed bootstrap credential replaces the saved token.
  // Otherwise retain any refresh token rotated by Spotify.
  if (initialConfigured &&
      (spotifyRefreshToken.isEmpty() || initialToken != savedInitial)) {
    spotifyRefreshToken =
      initialToken;
  }

  Serial.println(
    spotifyRefreshToken.isEmpty()
      ? "No refresh token configured"
      : "Refresh token loaded"
  );
}

// ========================================
// 9. CHECK TOKEN EXPIRATION
// ========================================

bool accessTokenNeedsRefresh() {

  if (!tokenValid ||
      spotifyAccessToken.isEmpty()) {
    return true;
  }

  // Refresh approximately 60 seconds
  // before the access token expires.

  uint32_t safeLifetime =
    tokenLifetimeMs > 60000UL
      ? tokenLifetimeMs - 60000UL
      : tokenLifetimeMs / 2;

  return (uint32_t)(
    millis() - tokenReceivedAt
  ) >= safeLifetime;
}

// ========================================
// 10. REFRESH SPOTIFY TOKEN
// ========================================

bool refreshSpotifyToken() {

  if (authorizationRequired) return false;

  if (WiFi.status() != WL_CONNECTED ||
      spotifyRefreshToken.isEmpty()) {
    return false;
  }

  Serial.println("Refreshing Spotify token...");

  WiFiClientSecure client;
  configureTLS(client);

  HTTPClient http;

  if (!http.begin(client, TOKEN_URL)) {
    Serial.println("Token HTTP setup failed");
    return false;
  }

  http.setTimeout(15000);

  http.addHeader(
    "Content-Type",
    "application/x-www-form-urlencoded"
  );

  String body =
    "grant_type=refresh_token";

  body += "&refresh_token=" +
    urlEncode(spotifyRefreshToken);

  body += "&client_id=" +
    urlEncode(SPOTIFY_CLIENT_ID);

  int status = http.POST(body);

  Serial.printf(
    "Token refresh HTTP: %d\n",
    status
  );

  if (status != 200) {

    String errorBody = http.getString();
    http.end();

    if (status == 400 || status == 401) {

      JsonDocument errorDoc;
      deserializeJson(errorDoc, errorBody);

      String errorCode =
        errorDoc["error"] | "";

      if (errorCode == "invalid_grant") {
        authorizationRequired = true;
        tokenValid = false;
        spotifyAccessToken = "";

        Serial.println(
          "Refresh token rejected. "
          "Spotify reauthorization required."
        );
      }
    }

    // Never print refresh credentials.
    Serial.println("Token refresh unsuccessful");
    return false;
  }

  String response = http.getString();
  http.end();

  JsonDocument doc;

  DeserializationError error =
    deserializeJson(doc, response);

  if (error) {
    Serial.println("Token JSON parsing failed");
    return false;
  }

  String newAccessToken =
    doc["access_token"] | "";

  uint32_t expiresIn =
    doc["expires_in"] | 0UL;

  if (newAccessToken.isEmpty() ||
      expiresIn == 0) {
    Serial.println("Invalid token response");
    return false;
  }

  // Save replacement refresh tokens
  // whenever Spotify returns one.

  String replacement =
    doc["refresh_token"] | "";

  if (!replacement.isEmpty() &&
      replacement != spotifyRefreshToken) {

    if (!nvsReady ||
        spotifyStorage.putString(
          "refresh", replacement
        ) == 0) {

      Serial.println(
        "Cannot save rotated refresh token"
      );

      // Don't discard the newly returned
      // token if persistence failed.
      spotifyRefreshToken = replacement;
    } else {
      spotifyRefreshToken = replacement;
      Serial.println("Refresh token updated in NVS");
    }
  }

  // Record the bootstrap value only after saving the working token.
  // This lets a changed value in secrets.h replace an old NVS token.
  if (nvsReady && spotifyStorage.putString(
        "refresh", spotifyRefreshToken
      ) > 0) {
    spotifyStorage.putString("bootstrap", INITIAL_REFRESH_TOKEN);
  }

  spotifyAccessToken = newAccessToken;

  tokenReceivedAt = millis();

  uint64_t lifetime =
    (uint64_t)expiresIn * 1000ULL;

  tokenLifetimeMs = (uint32_t)min(
    lifetime,
    (uint64_t)0x7FFFFFFFULL
  );

  tokenValid = true;

  Serial.println(
    "Spotify access token refreshed!"
  );

  return true;
}

// ========================================
// 11. SINGLE-LINE TRACK LABELS
// ========================================

// Clip every glyph to its own strip, including descenders and scrolling text.
GFXcanvas16 labelStrip(TEXT_W, 27);

// Compose every changing text field off-screen. Transfer the entire rectangle,
// including blank cells, in one SPI window so shorter text can't leave pixels.
void drawField(int x, int y, int cells, int scale, uint16_t color, const char* text) {
  uint16_t* pixels = labelStrip.getBuffer();
  if (!pixels) return;
  labelStrip.fillScreen(BG);
  labelStrip.setTextWrap(false);
  labelStrip.setTextSize(1);
  labelStrip.setTextColor(color);
  labelStrip.setCursor(0, 0);
  labelStrip.print(text);
  uint16_t row[320];
  int width = cells * 6 * scale;
  if (width > 320 - x || cells * 6 > TEXT_W || y + 8 * scale > 240) return;
  tft.startWrite();
  tft.setAddrWindow(x, y, width, 8 * scale);
  for (int line = 0; line < 8; ++line) {
    for (int i = 0; i < width; ++i) row[i] = pixels[line * TEXT_W + i / scale];
    for (int repeat = 0; repeat < scale; ++repeat) tft.writePixels(row, width);
  }
  tft.endWrite();
}

int titleOverflow = 0;
int artistOverflow = 0;
uint32_t scrollStart = 0;
int titleOffset = -1;
int artistOffset = -1;

void drawLabel(const String& text, int y, uint16_t color, int overflow,
               uint32_t elapsed, int& previous) {
  int offset = 0;
  if (overflow > 0) {
    // Pause at both ends. Reveal the end, then glide back left-to-right.
    const uint32_t hold = 1400;
    uint32_t travel = overflow * 65UL;
    uint32_t phase = elapsed % (2 * (travel + hold));
    if (phase >= hold + travel + hold)
      offset = overflow - (phase - hold - travel - hold) / 65;
    else if (phase >= hold)
      offset = min(overflow, (int)((phase - hold) / 65));
  }
  if (offset == previous || !labelStrip.getBuffer()) return;
  previous = offset;
  labelStrip.fillScreen(BG);
  japaneseText.setForegroundColor(color);
  japaneseText.drawUTF8(-offset, 14, text.c_str());
  if (displayMode != MUSIC_ONLY) {
    tft.drawRGBBitmap(TEXT_X, y, labelStrip.getBuffer(), TEXT_W, 18);
    return;
  }
  // Expand backwards in place so we never overwrite an unread source pixel.
  uint16_t* pixels = labelStrip.getBuffer();
  for (int dy = 26; dy >= 0; --dy) {
    for (int dx = TEXT_W - 1; dx >= 0; --dx) {
      pixels[dy * TEXT_W + dx] =
        pixels[(dy * 2 / 3) * TEXT_W + dx * MUSIC_LABEL_W / TEXT_W];
    }
  }
  tft.drawRGBBitmap(TEXT_X, y, pixels, TEXT_W, 27);
}

void updateLabels() {
  if (!hasTrack) return;
  uint32_t elapsed = isPlaying ? millis() - scrollStart : 0;
  int y = displayMode == MUSIC_ONLY ? 105 : 168;
  drawLabel(songTitle, y, WHITE, titleOverflow, elapsed, titleOffset);
  drawLabel(artistName, displayMode == MUSIC_ONLY ? 138 : y + 19,
            ACCENT, artistOverflow, elapsed, artistOffset);
}

// ========================================
// 12. BASE SCREEN
// ========================================

const char* weatherDescription(int code) {
  switch (code) {
    case 0: return "Clear";
    case 1: return "Mostly clear";
    case 2: return "Part cloudy";
    case 3: return "Cloudy";
    case 45: case 48: return "Fog";
    case 51: case 53: case 55: case 56: case 57: return "Drizzle";
    case 61: case 63: case 65: case 66: case 67: return "Rain";
    case 71: case 73: case 75: case 77: return "Snow";
    case 80: case 81: case 82: return "Showers";
    case 85: case 86: return "Snow showers";
    case 95: case 96: case 99: return "Thunderstorm";
    default: return "Unknown";
  }
}

void drawWeatherIcon(Adafruit_GFX& target, int code, int x, int y) {
  const uint16_t sun = ILI9341_YELLOW;
  const uint16_t cloud = ILI9341_WHITE;
  const uint16_t rain = ILI9341_CYAN;
  bool sunny = code == 0 || code == 1 || code == 2;
  bool cloudy = code != 0 && code >= 0;

  if (sunny) {
    target.drawCircle(x + 13, y + 10, 6, sun);
    target.drawFastVLine(x + 13, y, 3, sun);
    target.drawFastVLine(x + 13, y + 17, 3, sun);
    target.drawFastHLine(x + 3, y + 10, 3, sun);
    target.drawFastHLine(x + 21, y + 10, 3, sun);
    target.drawLine(x + 6, y + 3, x + 8, y + 5, sun);
    target.drawLine(x + 18, y + 15, x + 20, y + 17, sun);
    target.drawLine(x + 18, y + 5, x + 20, y + 3, sun);
    target.drawLine(x + 6, y + 17, x + 8, y + 15, sun);
  }
  if (cloudy) {
    target.fillCircle(x + 12, y + 22, 7, cloud);
    target.fillCircle(x + 21, y + 19, 9, cloud);
    target.fillCircle(x + 30, y + 23, 6, cloud);
    target.fillRect(x + 12, y + 22, 19, 7, cloud);
  }
  if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {
    for (int i = 0; i < 3; i++)
      target.drawLine(x + 14 + i * 8, y + 32, x + 11 + i * 8, y + 37, rain);
  } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
    for (int i = 0; i < 3; i++) {
      target.drawFastHLine(x + 11 + i * 8, y + 34, 5, rain);
      target.drawFastVLine(x + 13 + i * 8, y + 32, 5, rain);
    }
  } else if (code >= 95) {
    target.fillTriangle(x + 23, y + 29, x + 16, y + 38, x + 22, y + 38, sun);
    target.fillTriangle(x + 22, y + 35, x + 19, y + 43, x + 28, y + 35, sun);
  } else if (code == 45 || code == 48) {
    target.drawFastHLine(x + 10, y + 33, 24, DIM);
    target.drawFastHLine(x + 14, y + 37, 24, DIM);
  }
}
bool displayTime(time_t now, struct tm& result) {
  if (now < 1700000000) return false;
  if (!AUTO_LOCATION) return localtime_r(&now, &result) != nullptr;
  if (!haveUtcOffset) return gmtime_r(&now, &result) != nullptr;
  // Keep the system clock in UTC for TLS. Only shift the displayed time.
  now += utcOffset;
  return gmtime_r(&now, &result) != nullptr;
}

void drawSeconds(int seconds) {
  char text[8];
  snprintf(text, sizeof(text), ":%02d", seconds);
  drawField(226, 27, 3, 4, WHITE, text);
}

void drawClock() {
  struct tm localTime;
  bool synced = displayTime(time(nullptr), localTime);
  char text[32];
  // Keep the clock usable even if both location services are unavailable.
  bool music = displayMode == MUSIC_ONLY;
  drawField(music ? 216 : 114, music ? 12 : 8, 3, 1, DIM,
            synced && AUTO_LOCATION && !haveUtcOffset ? "UTC" : "");
  if (music) {
    if (synced) strftime(text, sizeof(text), "%I:%M %p", &localTime);
    drawField(214, 32, 8, 2, WHITE, synced ? text : "--:--");
    if (synced) strftime(text, sizeof(text), "%a, %b %d %Y", &localTime);
    drawField(214, 56, 16, 1, DIM, synced ? text : "Syncing time");
    return;
  }
  bool full = displayMode == WEATHER_ONLY;
  if (synced) strftime(text, sizeof(text), "%I:%M", &localTime);
  drawField(full ? 16 : 8, 27, 5, full ? 7 : 4, WHITE, synced ? text : "--:--");
  if (full) {
    if (synced) drawSeconds(localTime.tm_sec);
    else drawField(226, 27, 3, 4, WHITE, ":--");
  }
  drawField(full ? 254 : 131, full ? 61 : 41, 2, full ? 3 : 2, WHITE,
            synced ? (localTime.tm_hour < 12 ? "AM" : "PM") : "");
  if (synced) strftime(text, sizeof(text), full ? "%a, %b %d, %Y" : "%a, %b %d", &localTime);
  drawField(8, full ? 89 : 66, full ? 17 : 11, full ? 3 : 2, DIM,
            synced ? text : "Syncing...");
}

// Use a drawn ring instead of relying on the built-in font's character map.
void drawTemperature(int x, int y, int degrees, int scale, uint16_t color, bool unit) {
  char number[12];
  snprintf(number, sizeof(number), "%d", degrees);
  int digits = strlen(number);
  drawField(x, y, digits, scale, color, number);
  int end = x + digits * 6 * scale;
  tft.drawCircle(end + scale, y + scale, scale, color);
  if (unit) drawField(end + 3 * scale, y, 1, scale, color, "F");
}

void drawForecast() {
  tft.drawFastVLine(159, 127, 106, GRAY);
  drawField(167, 130, 11, 1, ACCENT, "NEXT 3 DAYS");
  drawField(237, 130, 4, 1, WHITE, "HIGH");
  drawField(287, 130, 3, 1, DIM, "LOW");
  if (!weatherAvailable) {
    drawField(167, 164, 20, 1, DIM, "Forecast unavailable");
    return;
  }
  static GFXcanvas16 icon(40, 44);
  for (int i = 0; i < 3; ++i) {
    const ForecastDay& day = forecast[i];
    int y = 150 + 30 * i;
    drawField(166, y, 3, 2, WHITE, day.weekday);
    if (icon.getBuffer()) {
      icon.fillScreen(BG);
      drawWeatherIcon(icon, day.code, 0, 0);
      // Preserve thin rays and rain strokes when reducing the icon by half.
      for (int row = 0; row < 22; ++row) {
        for (int col = 0; col < 20; ++col) {
          const uint16_t* p = icon.getBuffer() + row * 80 + col * 2;
          icon.getBuffer()[row * 20 + col] = p[0] | p[1] | p[40] | p[41];
        }
      }
      tft.drawRGBBitmap(204, y - 3, icon.getBuffer(), 20, 22);
    }
    for (int col = 0; col < 2; ++col) {
      int temp = col ? day.low : day.high;
      int digits = String(temp).length();
      int scale = digits > 3 ? 1 : 2;
      int right = col ? 311 : 266;
      drawTemperature(right - (digits * 6 + 2) * scale, y + (2 - scale) * 4,
                      temp, scale, col ? DIM : WHITE, false);
    }
  }
}

void drawWeatherPanel() {
  if (displayMode == MUSIC_ONLY) return;
  bool full = displayMode == WEATHER_ONLY;
  int top = full ? 128 : 96;
  tft.fillRect(0, top, full ? 320 : 159, 240 - top, BG);
  if (full) drawForecast();
  if (AUTO_LOCATION && city.isEmpty()) {
    drawField(8, top, 22, 1, ACCENT, locationFailed ? "Location unavailable" : "Finding location...");
    if (locationFailed) drawField(8, top + 24, 22, 1, DIM, "Retrying in a minute");
    return;
  }
  if (labelStrip.getBuffer()) {
    labelStrip.fillScreen(BG);
    japaneseText.setForegroundColor(ACCENT);
    japaneseText.drawUTF8(0, 14, city.c_str());
    tft.drawRGBBitmap(8, top, labelStrip.getBuffer(), TEXT_W, 18);
  }
  if (!weatherAvailable) {
    drawField(8, top + 26, 19, 1, DIM, "Weather unavailable");
    return;
  }
  int temp = lroundf(weatherTemperature);
  drawTemperature(8, top + 24, temp, temp <= -100 ? 2 : 3, WHITE, true);
  drawWeatherIcon(tft, weatherCode, 110, top + 18);
  drawField(8, top + 63, 12, 2, WHITE, weatherDescription(weatherCode));
  char text[32];
  if (full) {
    snprintf(text, sizeof(text), "RH %.0f%%   Wind %.0f mph", weatherHumidity, weatherWind);
    drawField(8, 219, 23, 1, DIM, text);
  } else {
    snprintf(text, sizeof(text), "RH %3.0f%%", weatherHumidity);
    drawField(8, 188, 7, 2, DIM, text);
    snprintf(text, sizeof(text), "%3.0f mph", weatherWind);
    drawField(8, 213, 7, 2, DIM, text);
  }
}

void drawDashboard() {
  if (displayMode == MUSIC_ONLY) return;
  bool full = displayMode == WEATHER_ONLY;
  drawField(8, 8, 15, 1, ACCENT, "CLOCK & WEATHER");
  tft.drawFastHLine(8, full ? 121 : 88, full ? 304 : 143, GRAY);
  drawClock();
  drawWeatherPanel();
}

WiFiClientSecure playbackClient;

// A manual choice stays put until playback starts in combined mode.
// An automatic switch to weather keeps checking for playback to resume.
bool followPlayback = true;

enum IdlePhase { NOT_IDLE, IDLE_PENDING, IDLE_CONFIRMED };
IdlePhase idlePhase = NOT_IDLE;
uint32_t idleSince = 0;

void selectMode(DisplayMode mode) {
  displayMode = mode;
  bool music = mode == MUSIC_ONLY;
  if (mode == WEATHER_ONLY) playbackClient.stop();
  artX = music ? 6 : 170;
  artY = music ? 33 : 23;
  artSize = music ? MAX_ART_SIZE : 140;
  barX = music ? 10 : TEXT_X;
  barW = music ? 300 : TEXT_W;
  hasTrack = false;
  lastStatus = "";
  if (!music) {
    tft.fillRect(0, 0, mode == WEATHER_ONLY ? 320 : 160, 240, BG);
    drawDashboard();
  }
}

void cycleMode() {
  followPlayback = false;
  idlePhase = NOT_IDLE;
  selectMode(static_cast<DisplayMode>((displayMode + 1) % 3));
  if (displayMode != WEATHER_ONLY) showStatus("Checking Spotify...");
  nextPollAt = 0;
}

void prepareSpotifyPanel() {
  if (displayMode == MUSIC_ONLY) {
    tft.fillScreen(BG);
    return;
  }
  tft.fillRect(160, 0, 160, 240, BG);
  tft.drawFastVLine(159, 8, 224, GRAY);
}

bool networkReady() {
  return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0);
}

bool getWeatherJson(const char* service, const String& url, JsonDocument& doc) {
  if (!networkReady() || time(nullptr) < 1700000000) return false;
  WiFiClientSecure client;
  configureTLS(client);
  HTTPClient http;
  if (!http.begin(client, url)) {
    Serial.printf("%s: HTTPS setup failed\n", service);
    return false;
  }
  http.setConnectTimeout(5000);
  http.setTimeout(8000);
  http.setUserAgent("SmartDisplayFirmware/1.0 (ESP32-S3)");
  http.addHeader("Accept", "application/json");
  int status = http.GET();
  if (status != HTTP_CODE_OK) {
    if (status < 0) Serial.printf("%s: %s (%d)\n", service, HTTPClient::errorToString(status).c_str(), status);
    else Serial.printf("%s: HTTP %d\n", service, status);
    http.end();
    return false;
  }
  DeserializationError error = deserializeJson(doc, http.getString());
  http.end();
  if (error) Serial.printf("%s: invalid JSON (%s)\n", service, error.c_str());
  return !error;
}

bool lookupCity(const char* service, const char* url) {
  // Both services infer location from the connection's public IP.
  // Only the city and coordinates are needed. Open-Meteo resolves the zone.
  JsonDocument doc;
  if (!getWeatherJson(service, url, doc)) return false;
  String name = doc["city"] | "";
  name.trim();
  float lat = doc["latitude"] | NAN;
  float lon = doc["longitude"] | NAN;
  if ((doc["error"] | false) || !(doc["success"] | true) || name.isEmpty() ||
      !isfinite(lat) || !isfinite(lon) || fabsf(lat) > 90 || fabsf(lon) > 180) {
    Serial.printf("%s: no usable city and coordinates\n", service);
    return false;
  }
  Serial.printf("Location resolved by %s\n", service);
  if (lat != latitude || lon != longitude || name != city) {
    latitude = lat;
    longitude = lon;
    city = name;
    haveUtcOffset = false;
    weatherAvailable = false;
    weatherAttempted = false;
    lastWeatherSucceeded = false;
    weatherDay = -1;
  }
  return true;
}

bool detectLocation() {
  return lookupCity("ipapi.co", "https://ipapi.co/json/") ||
         lookupCity("ipwho.is", "https://ipwho.is/");
}

bool fetchWeather(bool& changed) {
  String url = String("https://api.open-meteo.com/v1/forecast?latitude=") +
    String(latitude, 4) + "&longitude=" + String(longitude, 4) +
    "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m"
    "&daily=weather_code,temperature_2m_max,temperature_2m_min"
    "&temperature_unit=fahrenheit&wind_speed_unit=mph&forecast_days=4&timezone=auto";

  JsonDocument doc;
  if (!getWeatherJson("Open-Meteo", url, doc)) return false;
  JsonObject current = doc["current"];
  JsonObject daily = doc["daily"];
  if (!current["temperature_2m"].is<float>() ||
      !current["relative_humidity_2m"].is<float>() ||
      !current["wind_speed_10m"].is<float>() || !current["weather_code"].is<int>() ||
      !doc["utc_offset_seconds"].is<int>() ||
      abs(doc["utc_offset_seconds"].as<int>()) > 14 * 3600) {
    Serial.println("Open-Meteo: incomplete current conditions or UTC offset");
    return false;
  }

  // Daily index zero is today in the requested time zone. Validate the whole
  // forecast before replacing the previous successful reading.
  ForecastDay days[3] = {};
  for (int i = 1; i <= 3; ++i) {
    const char* date = daily["time"][i] | "";
    struct tm day = {};
    if (!strptime(date, "%Y-%m-%d", &day) ||
        !daily["weather_code"][i].is<int>() ||
        !daily["temperature_2m_max"][i].is<float>() ||
        !daily["temperature_2m_min"][i].is<float>()) {
      Serial.println("Open-Meteo: incomplete three-day forecast");
      return false;
    }
    day.tm_hour = 12;
    day.tm_isdst = -1;
    mktime(&day);
    ForecastDay& entry = days[i - 1];
    strftime(entry.weekday, sizeof(entry.weekday), "%a", &day);
    entry.code = daily["weather_code"][i].as<int>();
    entry.high = lroundf(daily["temperature_2m_max"][i].as<float>());
    entry.low = lroundf(daily["temperature_2m_min"][i].as<float>());
  }
  // Skip clearing and repainting the panel when the visible values match.
  changed = !weatherAvailable ||
            lroundf(weatherTemperature) != lroundf(current["temperature_2m"].as<float>()) ||
            lroundf(weatherHumidity) != lroundf(current["relative_humidity_2m"].as<float>()) ||
            lroundf(weatherWind) != lroundf(current["wind_speed_10m"].as<float>()) ||
            weatherCode != current["weather_code"].as<int>() ||
            (displayMode == WEATHER_ONLY && memcmp(forecast, days, sizeof(days)) != 0);
  memcpy(forecast, days, sizeof(days));
  weatherTemperature = current["temperature_2m"].as<float>();
  weatherHumidity = current["relative_humidity_2m"].as<float>();
  weatherWind = current["wind_speed_10m"].as<float>();
  weatherCode = current["weather_code"].as<int>();
  // Open-Meteo supplies the current offset on each refresh, including DST.
  if (AUTO_LOCATION) {
    utcOffset = doc["utc_offset_seconds"].as<int>();
    haveUtcOffset = true;
  }
  Serial.println("Open-Meteo: weather and local time updated");
  struct tm local;
  if (displayTime(time(nullptr), local)) weatherDay = local.tm_yday;
  weatherAvailable = true;
  return true;
}

void drawPlaybackHeading() {
  bool music = displayMode == MUSIC_ONLY;
  const char* heading = isPlaying ? "NOW PLAYING" : "";
  if (idlePhase == IDLE_CONFIRMED) heading = music ? "     PAUSED" : "PAUSED";
  drawField(music ? 244 : TEXT_X, music ? 12 : 10, 11, 1, ACCENT, heading);
}

void drawBaseScreen() {
  prepareSpotifyPanel();
  drawPlaybackHeading();
  if (displayMode == MUSIC_ONLY) drawClock();

  tft.drawRect(
    artX - 1,
    artY - 1,
    artSize + 2,
    artSize + 2,
    GRAY
  );

  tft.fillRect(
    barX, BAR_Y, barW, 7, GRAY
  );

  previousBarWidth = -1;
  previousElapsedSecond = -1;
}

// ========================================
// 13. STATUS SCREEN
// ========================================

void showStatus(const String& message) {
  if (displayMode == WEATHER_ONLY) return;

  if (!hasTrack && message == lastStatus) {
    return;
  }

  hasTrack = false;
  lastStatus = message;
  prepareSpotifyPanel();
  tft.setTextColor(ACCENT);
  tft.setTextSize(1);
  if (displayMode == MUSIC_ONLY) drawClock();
  tft.setTextColor(ACCENT);
  tft.setCursor(displayMode == MUSIC_ONLY ? 268 : TEXT_X, 10);
  tft.print("SPOTIFY");

  tft.setTextColor(WHITE);
  tft.setTextSize(1);
  // Keep long status messages inside the Spotify column.
  for (size_t start = 0; start < message.length(); start += 23) {
    tft.setCursor(displayMode == MUSIC_ONLY ? 91 : TEXT_X, 75 + (start / 23) * 12);
    tft.print(message.substring(start, start + 23));
  }
}

// ========================================
// 14. DRAW SONG TEXT
// ========================================

void drawSongText() {
  int width = displayMode == MUSIC_ONLY ? MUSIC_LABEL_W : TEXT_W;
  titleOverflow = japaneseText.getUTF8Width(songTitle.c_str()) - width;
  artistOverflow = japaneseText.getUTF8Width(artistName.c_str()) - width;
  titleOffset = artistOffset = -1;
  scrollStart = millis();
  updateLabels();
}

// ========================================
// 15. PLAYBACK PROGRESS
// ========================================

uint32_t currentProgress() {

  uint64_t pos = progressAtSync;

  if (isPlaying) {
    pos += (uint32_t)(
      millis() - progressSyncMillis
    );
  }

  return (uint32_t)min(
    pos, (uint64_t)durationMs
  );
}

void drawProgress(bool force = false) {

  if (!hasTrack) return;

  uint32_t progress = currentProgress();

  int barWidth = 0;

  if (durationMs > 0) {
    barWidth = (int)(
      (uint64_t)progress * barW /
      durationMs
    );
  }

  barWidth = constrain(barWidth, 0, barW);

  if (force || previousBarWidth < 0) {

    tft.fillRect(
      barX, BAR_Y, barW, 7, GRAY
    );

    if (barWidth > 0) {
      tft.fillRect(
        barX, BAR_Y, barWidth, 7, ACCENT
      );
    }

  } else if (barWidth < previousBarWidth) {
    tft.fillRect(barX + barWidth, BAR_Y,
                 previousBarWidth - barWidth, 7, GRAY);
  } else if (barWidth > previousBarWidth) {

    tft.fillRect(
      barX + previousBarWidth,
      BAR_Y,
      barWidth - previousBarWidth,
      7,
      ACCENT
    );
  }

  previousBarWidth = barWidth;

  int seconds = progress / 1000;

  if (force ||
      seconds != previousElapsedSecond) {

    previousElapsedSecond = seconds;

    char text[16];
    snprintf(text, sizeof(text), "%d:%02d", seconds / 60, seconds % 60);
    drawField(barX, 224, 8, 1, WHITE, text);
    snprintf(text, sizeof(text), "%5lu:%02lu", (unsigned long)(durationMs / 60000UL),
             (unsigned long)((durationMs / 1000UL) % 60));
    drawField(barX + barW - 48, 224, 8, 1, WHITE, text);
  }
}

// ========================================
// 16. JPEG DRAW CALLBACK
// ========================================

uint16_t decodedArtWidth = 0;
uint16_t decodedArtHeight = 0;

bool jpegOutput(
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  uint16_t* bitmap
) {

  if (x < 0 || y < 0 || !decodedArtWidth || !decodedArtHeight) return false;

  // Map each decoder block onto the artwork square using nearest-neighbor
  // sampling, including upscaling when the source image is small.
  int left = ((uint32_t)x * artSize + decodedArtWidth - 1) / decodedArtWidth;
  int right = ((uint32_t)(x + w) * artSize + decodedArtWidth - 1) / decodedArtWidth;
  int top = ((uint32_t)y * artSize + decodedArtHeight - 1) / decodedArtHeight;
  int bottom = ((uint32_t)(y + h) * artSize + decodedArtHeight - 1) / decodedArtHeight;
  right = min(right, artSize);
  bottom = min(bottom, artSize);
  uint16_t row[MAX_ART_SIZE];
  for (int destY = top; destY < bottom; destY++) {
    int sourceY = (uint32_t)destY * decodedArtHeight / artSize - y;
    for (int destX = left; destX < right; destX++) {
      int sourceX = (uint32_t)destX * decodedArtWidth / artSize - x;
      row[destX - left] = bitmap[sourceY * w + sourceX];
    }
    if (right > left)
      tft.drawRGBBitmap(artX + left, artY + destY, row, right - left, 1);
  }
  return true;
}

// ========================================
// 17. SELECT ARTWORK URL
// ========================================

String chooseArtwork(JsonArray images, String& smallest) {

  String selected;
  String fallback;

  int smallestSuitable = INT_MAX;
  int largestFallback = -1;
  int smallestWidth = INT_MAX;

  for (JsonObject image : images) {

    int width = image["width"] | 0;
    String url = image["url"] | "";

    if (url.isEmpty()) continue;

    if (width > 0 && width < smallestWidth) {
      smallest = url;
      smallestWidth = width;
    }

    if (width >= artSize &&
        width < smallestSuitable) {

      selected = url;
      smallestSuitable = width;
    }

    if (width > largestFallback) {
      largestFallback = width;
      fallback = url;
    }
  }

  return selected.isEmpty()
    ? fallback
    : selected;
}

// ========================================
// 18. DOWNLOAD ARTWORK
// ========================================

// Bound the download even when the server uses chunked transfer.
class CoverBuffer : public StreamString {
public:
  size_t write(const uint8_t* data, size_t count) override {
    if (count > MAX_JPEG_BYTES - length()) return 0;
    return StreamString::write(data, count);
  }
  size_t write(uint8_t byte) override {
    return write(&byte, 1);
  }
};

bool downloadArtwork(const String& url) {
  if (url.isEmpty()) {
    Serial.println("Spotify supplied no album image URL");
    return false;
  }

  WiFiClientSecure client;
  configureTLS(client);

  HTTPClient http;

  if (!http.begin(client, url)) {
    Serial.println("Artwork HTTPS setup failed");
    return false;
  }

  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(15000);

  int status = http.GET();

  Serial.printf(
    "Artwork HTTP: %d\n", status
  );

  if (status != 200) {
    http.end();
    return false;
  }

  int contentLength = http.getSize();

  CoverBuffer cover;
  if (contentLength == 0 || contentLength > (int)MAX_JPEG_BYTES ||
      (contentLength > 0 && !cover.reserve(contentLength + 1))) {
    Serial.printf("Cannot buffer artwork (%d bytes)\n", contentLength);
    http.end();
    return false;
  }

  int bytes = http.writeToStream(&cover);
  http.end();

  if (bytes <= 0 || (size_t)bytes != cover.length() ||
      (contentLength > 0 && bytes != contentLength)) {
    Serial.printf("Artwork transfer failed (%d of %d bytes)\n", bytes, contentLength);
    return false;
  }

  Serial.printf(
    "Artwork downloaded: %d bytes\n",
    bytes
  );

  return renderCover(reinterpret_cast<const uint8_t*>(cover.c_str()), bytes);
}

// ========================================
// 19. RENDER ARTWORK
// ========================================

bool renderCover(const uint8_t* jpeg, uint32_t length) {
  uint16_t width = 0;
  uint16_t height = 0;

  JRESULT result = TJpgDec.getJpgSize(&width, &height, jpeg, length);

  if (result != JDR_OK) {
    Serial.printf("Artwork JPEG header error: %d\n", result);
    return false;
  }

  int scale = 1;

  while (scale < 8 &&
         width / (scale * 2) >= artSize &&
         height / (scale * 2) >= artSize) {
    scale *= 2;
  }

  decodedArtWidth = width / scale;
  decodedArtHeight = height / scale;
  if (!decodedArtWidth || !decodedArtHeight) {
    return false;
  }

  TJpgDec.setJpgScale(scale);

  result = TJpgDec.drawJpg(0, 0, jpeg, length);

  Serial.printf(
    "JPEG render result: %d\n",
    result
  );

  return result == JDR_OK;
}

void showMissingArtwork() {
  tft.fillRect(artX, artY, artSize, artSize, BG);
  tft.setTextColor(DIM);
  tft.setTextSize(1);
  tft.setCursor(artX + 40, artY + artSize / 2);
  tft.print("No artwork");
}

// ========================================
// 20. FETCH SPOTIFY PLAYBACK
// ========================================

void respectRateLimit(HTTPClient& http) {
  long seconds = http.header("Retry-After").toInt();
  rateLimitUntil = millis() + (seconds > 0 ? seconds : 60) * 1000UL;
}

// A pause command, a paused item and a 204 response all share one timer.
// Repeated polls must not restart it. Freeze progress but keep the last song.
void beginPlaybackIdle() {
  if (idlePhase != NOT_IDLE) return;
  idleSince = millis();
  idlePhase = IDLE_PENDING;
  progressAtSync = currentProgress();
  isPlaying = false;
  if (hasTrack) drawPlaybackHeading();
}

void sendPlaybackCommand(uint8_t button) {
  const bool toggle = button == PLAY_PAUSE;
  bool playing = isPlaying;
  if (toggle) {
    // Playback may have changed on another device since our last display poll.
    JsonDocument state;
    if (!readPlayback(state)) {
      Serial.println("Play/Pause: could not check playback state");
      return;
    }
    playing = state["is_playing"].as<bool>();
  }
  const char* action = toggle ? (playing ? "pause" : "play") :
                       (button == NEXT_TRACK ? "next" : "previous");
  playbackClient.stop();
  WiFiClientSecure client;
  configureTLS(client);
  HTTPClient http;
  if (!http.begin(client, String("https://api.spotify.com/v1/me/player/") + action)) {
    Serial.println("Playback HTTPS setup failed");
    return;
  }
  http.setTimeout(6000);
  const char* headers[] = {"Retry-After"};
  http.collectHeaders(headers, 1);
  http.addHeader("Authorization", "Bearer " + spotifyAccessToken);
  if (toggle) http.addHeader("Content-Type", "application/json");
  http.addHeader("Content-Length", "0");
  int status = toggle ? http.PUT(String()) : http.sendRequest("POST");
  Serial.printf("Spotify %s HTTP: %d\n", action, status);
  if (status >= 400) {
    JsonDocument error;
    if (!deserializeJson(error, http.getString())) {
      Serial.printf("Spotify reason: %s\n", error["error"]["reason"] | "unspecified");
    }
  }
  if (status == 429) respectRateLimit(http);
  http.end();
  if (status == 200 || status == 204) {
    if (toggle) {
      idlePhase = NOT_IDLE;
      if (playing) {
        if (displayMode == COMBINED) followPlayback = true;
        beginPlaybackIdle();
      } else {
        progressSyncMillis = millis();
        isPlaying = true;
        if (hasTrack) {
          drawPlaybackHeading();
          scrollStart = millis();
        }
      }
    }
    nextPollAt = millis() + 300;
  } else if (status == 401) {
    tokenValid = false;
    nextTokenAttempt = 0;
    Serial.println("Refreshing login. Retry the button after refresh.");
  } else if (status == 403) {
    Serial.println("Check Premium, playback permissions and device restrictions");
  } else if (status == 404) {
    Serial.println("Start Spotify on a phone or computer first");
  }
}

uint32_t playbackSampleAt = 0;
QueueHandle_t playbackRequests = nullptr;
QueueHandle_t playbackResults = nullptr;

bool requestPlayback(JsonDocument& doc) {
  if (!tokenValid) return false;

  // Reuse the TLS session between polls instead of reconnecting each time.
  static HTTPClient http;
  if (!http.begin(playbackClient, SPOTIFY_URL)) {
    Serial.println("Spotify HTTP setup failed");
    return false;
  }

  http.setReuse(true);
  http.setTimeout(5000);

  const char* headers[] = {"Retry-After"};
  http.collectHeaders(headers, 1);

  http.addHeader(
    "Authorization",
    "Bearer " + spotifyAccessToken
  );

  uint32_t started = millis();
  int status = http.GET();
  uint32_t received = millis();
  // Estimate the server sample time. Cap the correction on slow handshakes.
  playbackSampleAt = received - min((received - started) / 2, uint32_t(250));
  if (status < 0) playbackClient.stop();
  if (status != 200 && status != 204) Serial.printf("Spotify HTTP: %d\n", status);

  if (status == 204) {
    http.end();
    doc["is_playing"] = false;
    return true;
  }

  if (status == 401) {
    http.end();

    // Access token was rejected.
    // Attempt to refresh on the next loop.
    tokenValid = false;
    spotifyAccessToken = "";
    nextTokenAttempt = 0;
    nextPollAt = millis() + 1000;

    Serial.println("Access token rejected");
    return false;
  }

  if (status == 429) {
    respectRateLimit(http);
    http.end();

    Serial.println("Spotify rate limited");
    return false;
  }

  if (status != 200) {
    http.end();
    return false;
  }

  String response = http.getString();
  http.end();

  if (deserializeJson(doc, response) || !doc["is_playing"].is<bool>()) {
    Serial.println("Spotify JSON error");
    return false;
  }
  return true;
}

void animatePlayback() {
  updateLabels();
  if (hasTrack && millis() - lastProgressDraw >= 100) {
    lastProgressDraw = millis();
    drawProgress();
  }
}

void playbackWorker(void*) {
  JsonDocument* target;
  for (;;) {
    if (xQueueReceive(playbackRequests, &target, portMAX_DELAY) == pdTRUE) {
      bool ok = requestPlayback(*target);
      xQueueSend(playbackResults, &ok, portMAX_DELAY);
    }
  }
}

bool readPlayback(JsonDocument& doc) {
  if (!playbackRequests) return requestPlayback(doc);
  // The worker owns doc until it replies. Only animate existing display data
  // while waiting, so no other command can touch the same client or token.
  JsonDocument* target = &doc;
  xQueueSend(playbackRequests, &target, portMAX_DELAY);
  bool ok;
  while (xQueueReceive(playbackResults, &ok, pdMS_TO_TICKS(20)) != pdTRUE) {
    animatePlayback();
  }
  return ok;
}

void fetchSpotify() {
  uint32_t requestedAt = millis();
  JsonDocument doc;
  if (!readPlayback(doc)) {
    if (tokenValid) nextPollAt = millis() + IDLE_POLL_MS;
    return;
  }
  JsonVariant track = doc["item"];

  bool newPlaying = doc["is_playing"] | false;
  bool missing = track.isNull() || !track["name"].is<const char*>();
  if (missing || !newPlaying) {
    bool firstIdle = idlePhase == NOT_IDLE;
    beginPlaybackIdle();
    nextPollAt = millis() + IDLE_POLL_MS;
    if (displayMode == WEATHER_ONLY) return;
    if (idlePhase == IDLE_PENDING) {
      // A fresh response to a request made at or after the deadline confirms
      // the pause. A failed poll or a brief gap between tracks can't switch modes.
      uint32_t elapsed = firstIdle ? 0 : requestedAt - idleSince;
      if (elapsed < PLAYBACK_GRACE_MS) {
        uint32_t interval = firstIdle && hasTrack ? 500 : IDLE_POLL_MS;
        nextPollAt = idleSince + min(elapsed + interval, PLAYBACK_GRACE_MS);
        if (missing || displayMode == COMBINED) return;
      } else {
        idlePhase = IDLE_CONFIRMED;
        if (displayMode == COMBINED && followPlayback) {
          selectMode(WEATHER_ONLY);
          return;
        }
        if (hasTrack && !missing && displayMode == MUSIC_ONLY) drawPlaybackHeading();
      }
    }
    if (missing || displayMode == COMBINED) {
      if (idlePhase == IDLE_CONFIRMED) showStatus("No active playback");
      return;
    }
  } else {
    idlePhase = NOT_IDLE;
    nextPollAt = millis() + POLL_MS;
    if (displayMode == WEATHER_ONLY) selectMode(COMBINED);
    if (displayMode == COMBINED) followPlayback = true;
  }

  String newId = track["id"] | "";
  String newTitle = track["name"] | "";
  String newAlbum = track["album"]["name"] | "";

  String newArtist;

  for (JsonObject artist :
       track["artists"].as<JsonArray>()) {

    if (newArtist.length()) {
      newArtist += ", ";
    }

    newArtist += artist["name"].as<String>();
  }

  String smallArt;
  String newArt = chooseArtwork(
    track["album"]["images"].as<JsonArray>(), smallArt
  );

  uint32_t newProgress =
    doc["progress_ms"] | 0UL;

  uint32_t newDuration =
    track["duration_ms"] | 0UL;

  bool redrawText =
    !hasTrack ||
    newId != trackId ||
    newTitle != songTitle ||
    newArtist != artistName ||
    newAlbum != albumName ||
    newPlaying != isPlaying;

  bool artChanged =
    !hasTrack ||
    newArt != renderedArtURL;

  trackId = newId;
  songTitle = newTitle;
  artistName = newArtist;
  albumName = newAlbum;
  artworkURL = newArt;

  bool playbackChanged = isPlaying != newPlaying;
  isPlaying = newPlaying;

  progressAtSync = min(
    newProgress, newDuration
  );

  if (durationMs != newDuration) previousElapsedSecond = -1;
  durationMs = newDuration;
  progressSyncMillis = playbackSampleAt;
  if (newPlaying && durationMs > progressAtSync) {
    uint32_t remaining = durationMs - progressAtSync;
    if (remaining < POLL_MS) nextPollAt = millis() + remaining + 150;
  }

  if (!hasTrack) {
    drawBaseScreen();
    hasTrack = true;
  } else if (playbackChanged) {
    drawPlaybackHeading();
  }

  if (redrawText) {
    drawSongText();
  }
  drawProgress();

  bool retryArt =
    !artworkReady &&
    millis() - lastArtAttempt >= ART_RETRY_MS;

  if (artChanged || retryArt) {

    lastArtAttempt = millis();
    renderedArtURL = newArt;

    // Release the playback response before opening the artwork connection.
    doc.clear();
    playbackClient.stop();
    artworkReady = downloadArtwork(newArt);
    if (!artworkReady && !smallArt.isEmpty() && smallArt != newArt) {
      Serial.println("Trying smaller album image");
      artworkReady = downloadArtwork(smallArt);
    }
    if (!artworkReady) showMissingArtwork();
  }

  drawProgress();

  if (redrawText) Serial.printf("Song: %s - %s\n", songTitle.c_str(), artistName.c_str());
}

// ========================================
// 21. SETUP
// ========================================

void setup() {

  Serial.begin(115200);
  configureTLS(playbackClient);
  playbackRequests = xQueueCreate(1, sizeof(JsonDocument*));
  playbackResults = xQueueCreate(1, sizeof(bool));
  if (!playbackRequests || !playbackResults ||
      xTaskCreate(playbackWorker, "playback", 12288, nullptr, 1, nullptr) != pdPASS) {
    if (playbackRequests) vQueueDelete(playbackRequests);
    if (playbackResults) vQueueDelete(playbackResults);
    playbackRequests = nullptr;
    Serial.println("Using synchronous playback polling");
  }
  SPI.begin(
    TFT_SCLK, -1, TFT_MOSI, TFT_CS
  );

  // Allow more signal margin on jumper wires than the default SPI clock.
  tft.begin(20000000);
  tft.setTextWrap(false);
  tft.setRotation(1);

  // Configure controls last, after the display has claimed its SPI pins.
  for (uint8_t pin : BUTTON_PINS) pinMode(pin, INPUT_PULLUP);
  presses = xQueueCreate(8, sizeof(uint8_t));
  if (!presses || xTaskCreate(sampleControls, "controls", 4096, nullptr, 2, nullptr) != pdPASS) {
    Serial.println("Controls unavailable");
  }

  japaneseText.begin(labelStrip);
  japaneseText.setFontMode(1);
  japaneseText.setFontDirection(0);
  japaneseText.setFont(
    u8g2_font_unifont_t_japanese2
  );
  japaneseText.setForegroundColor(WHITE);
  tft.fillScreen(BG);
  drawDashboard();

  TJpgDec.setCallback(jpegOutput);
  TJpgDec.setSwapBytes(false);
  TJpgDec.setJpgScale(1);

  showStatus("Starting WiFi...");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  // Match BacklightTest's Awake mode. Modem sleep made the backlight flicker.
  if (!WiFi.setSleep(false)) {
    Serial.println("Could not disable Wi-Fi power saving");
  }

  uint32_t started = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - started < 15000UL) {
    delay(250);
  }

  if (WiFi.status() == WL_CONNECTED) {

    Serial.println("WiFi connected");

    showStatus("Synchronizing time...");

    if (!synchronizeTime()) {
      showStatus("Waiting for NTP...");
    }

  } else {
    showStatus("WiFi connection pending");
  }

  loadRefreshToken();

  if (spotifyRefreshToken.isEmpty()) {
    authorizationRequired = true;
    showStatus("Spotify setup required");
  }

  nextPollAt = 0;
  nextTokenAttempt = 0;
}

// ========================================
// 22. MAIN LOOP
// ========================================

void loop() {

  uint32_t now = millis();
  uint8_t button = 255;
  if (presses && xQueueReceive(presses, &button, 0) && button == MODE_BUTTON) {
    cycleMode();
  }

  // Keep the dashboard visible even when Spotify or Wi-Fi is unavailable.
  static time_t lastClockTime = 0;
  time_t clockTime = time(nullptr);
  if (clockTime >= 1700000000 && clockTime != lastClockTime) {
    if (clockTime / 60 != lastClockTime / 60) {
      drawClock();
    } else if (displayMode == WEATHER_ONLY) {
      drawSeconds(clockTime % 60);
    }
    lastClockTime = clockTime;
  }

  // Wi-Fi reconnection
  if (!networkReady()) {
    nextLocationAttempt = 0;
    if (now - lastWiFiAttempt >=
        WIFI_RETRY_MS) {

      lastWiFiAttempt = now;
      WiFi.reconnect();
    }

    delay(50);
    return;
  }

  // Ensure time has been synchronized
  // before making verified TLS requests.
  if (time(nullptr) < 1700000000) {

    static uint32_t lastNTPAttempt = 0;

    if (lastNTPAttempt == 0 ||
        now - lastNTPAttempt >= 30000UL) {

      lastNTPAttempt = now;
      synchronizeTime();
    }

    delay(100);
    return;
  }

  if (AUTO_LOCATION && (!nextLocationAttempt || (int32_t)(now - nextLocationAttempt) >= 0)) {
    playbackClient.stop();
    bool hadLocalTime = haveUtcOffset;
    locationFailed = !detectLocation();
    if (hadLocalTime && !haveUtcOffset) drawClock();
    nextLocationAttempt = millis() + (locationFailed ? WEATHER_RETRY_MS : 6UL * 3600000);
    if (locationFailed) {
      Serial.println("Location lookup failed. Retrying in 60 seconds.");
      if (city.isEmpty()) drawWeatherPanel();
    }
  }

  uint32_t weatherInterval = lastWeatherSucceeded
    ? WEATHER_INTERVAL_MS : WEATHER_RETRY_MS;
  struct tm local;
  bool newDay = lastWeatherSucceeded && displayTime(time(nullptr), local) &&
                weatherDay != local.tm_yday;
  if ((!AUTO_LOCATION || !city.isEmpty()) &&
      (!weatherAttempted || newDay || now - lastWeatherAttempt >= weatherInterval)) {
    weatherAttempted = true;
    lastWeatherAttempt = now;
    bool hadOffset = haveUtcOffset;
    int32_t previousOffset = utcOffset;
    playbackClient.stop();
    bool changed = !weatherAvailable;
    lastWeatherSucceeded = fetchWeather(changed);
    if (hadOffset != haveUtcOffset || previousOffset != utcOffset) drawClock();
    if (changed) drawWeatherPanel();
  }

  if (authorizationRequired) {
    showStatus("Reauthorize Spotify");
    delay(100);
    return;
  }

  // Automatic token renewal
  if (accessTokenNeedsRefresh()) {

    if (nextTokenAttempt == 0 ||
        (int32_t)(now - nextTokenAttempt) >= 0) {

      nextTokenAttempt =
        millis() + TOKEN_RETRY_MS;

      playbackClient.stop();
      if (refreshSpotifyToken()) {
        nextPollAt = 0;
      } else if (authorizationRequired) {
        showStatus("Reauthorize Spotify");
      } else if (!tokenValid) {
        showStatus("Retrying Spotify login");
      }
    }
  }

  if (rateLimitUntil && (int32_t)(millis() - rateLimitUntil) >= 0) rateLimitUntil = 0;
  if (button < MODE_BUTTON && tokenValid && !rateLimitUntil) {
    sendPlaybackCommand(button);
  }

  if ((displayMode != WEATHER_ONLY || followPlayback) && tokenValid && !rateLimitUntil &&
      (nextPollAt == 0 ||
       (int32_t)(millis() - nextPollAt) >= 0)) {

    fetchSpotify();
  }

  animatePlayback();

  delay(10);
}
