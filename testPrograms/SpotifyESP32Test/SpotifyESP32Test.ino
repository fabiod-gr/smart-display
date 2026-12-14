#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>

#include "secrets.h"

// ======================================
// LCD CONNECTIONS
// ======================================

#define TFT_CS    10
#define TFT_DC     9
#define TFT_RST    8
#define TFT_MOSI  11
#define TFT_SCLK  12

Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);

// ======================================
// DISPLAY COLORS
// ======================================

#define GREEN 0x07E0
#define BG ILI9341_BLACK
#define GRAY 0x8410

// ======================================
// SPOTIFY SETTINGS
// ======================================

const char* SPOTIFY_URL =
  "https://api.spotify.com/v1/me/player/currently-playing";

unsigned long lastSpotifyUpdate = 0;
unsigned long nextSpotifyUpdate = 0;

const unsigned long UPDATE_INTERVAL = 10000;

// ======================================
// PLAYBACK DATA
// ======================================

String songTitle = "";
String artistName = "";
String albumName = "";

long progressMs = 0;
long durationMs = 0;

bool isPlaying = false;

// ======================================
// HELPER: TRUNCATE LONG TEXT
// ======================================

String shortenText(String text, int maxChars) {

  if (text.length() <= maxChars) {
    return text;
  }

  return text.substring(0, maxChars - 3) + "...";
}

// ======================================
// DRAW SPOTIFY SCREEN
// ======================================

void drawSpotify() {

  tft.fillScreen(BG);
  tft.setTextWrap(false);

  // Header
  tft.setTextColor(GREEN);
  tft.setTextSize(2);
  tft.setCursor(10, 10);
  tft.print("SPOTIFY");

  tft.drawFastHLine(10, 38, 300, GRAY);

  // Label
  tft.setTextSize(1);
  tft.setTextColor(ILI9341_LIGHTGREY);
  tft.setCursor(10, 53);
  tft.print("NOW PLAYING");

  // Song title
  tft.setTextSize(2);
  tft.setTextColor(ILI9341_WHITE);
  tft.setCursor(10, 75);
  tft.print(shortenText(songTitle, 25));

  // Artist
  tft.setTextSize(2);
  tft.setTextColor(GREEN);
  tft.setCursor(10, 110);
  tft.print(shortenText(artistName, 25));

  // Album
  tft.setTextSize(1);
  tft.setTextColor(ILI9341_LIGHTGREY);
  tft.setCursor(10, 145);
  tft.print(shortenText(albumName, 45));

  // Progress bar background
  tft.fillRect(10, 180, 300, 8, GRAY);

  if (durationMs > 0) {

    int barWidth =
      (int)((float)progressMs /
      durationMs * 300.0f);

    barWidth = constrain(barWidth, 0, 300);

    tft.fillRect(
      10, 180, barWidth, 8, GREEN
    );
  }

  // Time labels
  tft.setTextColor(ILI9341_WHITE);
  tft.setTextSize(1);

  tft.setCursor(10, 195);
  tft.print(progressMs / 60000);
  tft.print(":");
  if ((progressMs / 1000) % 60 < 10) {
    tft.print("0");
  }
  tft.print((progressMs / 1000) % 60);

  tft.setCursor(275, 195);
  tft.print(durationMs / 60000);
  tft.print(":");
  if ((durationMs / 1000) % 60 < 10) {
    tft.print("0");
  }
  tft.print((durationMs / 1000) % 60);

  // Playback status
  tft.setCursor(10, 220);
  tft.setTextColor(
    isPlaying ? GREEN : ILI9341_YELLOW
  );

  tft.print(
    isPlaying ? "PLAYING" : "PAUSED"
  );
}

// ======================================
// STATUS DISPLAY
// ======================================

void showStatus(String message) {

  tft.fillScreen(BG);

  tft.setTextSize(2);
  tft.setTextColor(GREEN);
  tft.setCursor(10, 15);
  tft.print("SPOTIFY");

  tft.setTextSize(1);
  tft.setTextColor(ILI9341_WHITE);
  tft.setCursor(10, 65);
  tft.print(message);
}

// ======================================
// FETCH CURRENT SPOTIFY TRACK
// ======================================

void fetchSpotify() {

  if (WiFi.status() != WL_CONNECTED) {
    showStatus("WiFi disconnected");
    return;
  }

  WiFiClientSecure client;

  // TEMPORARY PROTOTYPE ONLY:
  // Certificate verification is disabled.
  // Replace with trusted CA validation.
  client.setInsecure();

  HTTPClient http;

  if (!http.begin(client, SPOTIFY_URL)) {
    Serial.println("HTTP initialization failed");
    return;
  }

  http.setTimeout(10000);

  http.addHeader(
    "Authorization",
    String("Bearer ") + SPOTIFY_ACCESS_TOKEN
  );

  int status = http.GET();

  Serial.print("Spotify HTTP status: ");
  Serial.println(status);

  // No current playback
  if (status == 204) {
    http.end();
    showStatus("No active Spotify playback");
    return;
  }

  // Expired token
  if (status == 401) {
    http.end();
    showStatus("Spotify token expired");
    Serial.println(
      "Get a new access token using Python."
    );
    return;
  }

  // Rate limited
  if (status == 429) {
    String retry = http.header("Retry-After");
    unsigned long seconds = retry.toInt();
    if (seconds == 0) seconds = 60;
    nextSpotifyUpdate =
      millis() + seconds * 1000UL;
    http.end();
    showStatus("Spotify rate limited");
    return;
  }

  if (status != 200) {
    http.end();
    showStatus("Spotify API error");
    return;
  }

  String payload = http.getString();
  http.end();

  JsonDocument doc;

  DeserializationError error =
    deserializeJson(doc, payload);

  if (error) {
    Serial.println("JSON parsing error");
    showStatus("JSON parsing error");
    return;
  }

  JsonVariant track = doc["item"];

  if (track.isNull() ||
      !track["name"].is<const char*>()) {

    showStatus("No music track available");
    return;
  }

  songTitle =
    track["name"].as<String>();

  artistName = "";

  JsonArray artists =
    track["artists"].as<JsonArray>();

  for (JsonObject artist : artists) {

    if (artistName.length() > 0) {
      artistName += ", ";
    }

    artistName +=
      artist["name"].as<String>();
  }

  albumName =
    track["album"]["name"].as<String>();

  progressMs = doc["progress_ms"] | 0L;
  durationMs = track["duration_ms"] | 0L;
  isPlaying = doc["is_playing"] | false;

  Serial.println("-------------------------");
  Serial.print("Song: ");
  Serial.println(songTitle);

  Serial.print("Artist: ");
  Serial.println(artistName);

  Serial.print("Album: ");
  Serial.println(albumName);

  Serial.print("Playing: ");
  Serial.println(isPlaying);

  Serial.println("-------------------------");

  drawSpotify();
}

// ======================================
// SETUP
// ======================================

void setup() {

  Serial.begin(115200);

  SPI.begin(
    TFT_SCLK, -1, TFT_MOSI, TFT_CS
  );

  tft.begin();
  tft.setRotation(1);

  showStatus("Connecting to WiFi...");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long start = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - start < 15000) {

    delay(300);
  }

  if (WiFi.status() == WL_CONNECTED) {

    Serial.println("WiFi connected!");

    showStatus("WiFi connected");
    delay(500);

  } else {

    Serial.println("WiFi connection failed");
    showStatus("WiFi connection failed");
  }

  nextSpotifyUpdate = 0;
}

// ======================================
// MAIN LOOP
// ======================================

void loop() {

  unsigned long now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    delay(1000);
    return;
  }

  if (nextSpotifyUpdate == 0 ||
      (long)(now - nextSpotifyUpdate) >= 0) {

    lastSpotifyUpdate = now;
    nextSpotifyUpdate =
      now + UPDATE_INTERVAL;

    fetchSpotify();
  }

  delay(100);
}
