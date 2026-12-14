#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <SPIFFS.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <TJpg_Decoder.h>
#include <U8g2_for_Adafruit_GFX.h>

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
// 2. DISPLAY COLORS AND LAYOUT
// ========================================

constexpr uint16_t BG = ILI9341_BLACK;
constexpr uint16_t WHITE = ILI9341_WHITE;
constexpr uint16_t GREEN = 0x07E0;
constexpr uint16_t GRAY = 0x8410;
constexpr uint16_t DIM = 0xBDF7;
constexpr uint16_t YELLOW = ILI9341_YELLOW;

constexpr int ART_X = 8;
constexpr int ART_Y = 43;
constexpr int ART_SIZE = 160;

constexpr int TEXT_X = 178;
constexpr int TEXT_W = 134;

constexpr int BAR_X = 10;
constexpr int BAR_Y = 209;
constexpr int BAR_W = 300;

// ========================================
// 3. SPOTIFY SETTINGS
// ========================================

constexpr uint32_t POLL_MS = 10000;
constexpr uint32_t WIFI_RETRY_MS = 10000;
constexpr uint32_t ART_RETRY_MS = 60000;

constexpr size_t MAX_JPEG_BYTES = 160000;

const char* SPOTIFY_URL =
  "https://api.spotify.com/v1/me/player/currently-playing";

const char* COVER_FILE = "/cover.jpg";

unsigned long nextPollAt = 0;
unsigned long lastWiFiAttempt = 0;
unsigned long lastProgressDraw = 0;
unsigned long lastArtAttempt = 0;

// ========================================
// 4. PLAYBACK VARIABLES
// ========================================

String trackId;
String songTitle;
String artistName;
String albumName;
String artworkURL;

String renderedArtURL;
String lastStatus;

uint32_t progressAtSync = 0;
uint32_t durationMs = 0;

unsigned long progressSyncMillis = 0;

bool isPlaying = false;
bool hasTrack = false;
bool artworkReady = false;
bool storageReady = false;

int prevBarWidth = -1;
int prevElapsedSeconds = -1;

// ========================================
// 5. UTF-8 TEXT HELPERS
// ========================================

// Determine how many bytes the next
// UTF-8 character occupies.

size_t utf8Bytes(uint8_t b) {

  if ((b & 0x80) == 0) return 1;
  if ((b & 0xE0) == 0xC0) return 2;
  if ((b & 0xF0) == 0xE0) return 3;
  if ((b & 0xF8) == 0xF0) return 4;

  return 1;
}

// Find the largest complete UTF-8 prefix
// that fits within the available width.

size_t fittingEnd(
  const String& str,
  size_t start,
  int maxWidth
) {

  size_t pos = start;
  size_t good = start;

  while (pos < str.length()) {

    size_t n = utf8Bytes(
      (uint8_t)str[pos]
    );

    if (pos + n > str.length()) {
      break;
    }

    size_t candidateEnd = pos + n;

    String candidate =
      str.substring(start, candidateEnd);

    if (japaneseText.getUTF8Width(
          candidate.c_str()
        ) > maxWidth) {
      break;
    }

    good = candidateEnd;
    pos = candidateEnd;
  }

  return good;
}

// Draw one UTF-8 line without splitting
// multibyte characters.
//
// Returns the byte position at which
// the next line should continue.

size_t drawUnicodeLine(
  const String& str,
  size_t start,
  int x,
  int baseline,
  int maxWidth,
  bool ellipsis
) {

  if (start >= str.length()) {
    return str.length();
  }

  size_t end = fittingEnd(
    str, start, maxWidth
  );

  String output = str.substring(
    start, end
  );

  if (ellipsis && end < str.length()) {

    while (
      output.length() &&
      japaneseText.getUTF8Width(
        (output + "...").c_str()
      ) > maxWidth
    ) {

      size_t pos = 0;
      size_t last = 0;

      while (pos < output.length()) {

        last = pos;

        pos += utf8Bytes(
          (uint8_t)output[pos]
        );
      }

      output.remove(last);
    }

    output += "...";
  }

  japaneseText.drawUTF8(
    x,
    baseline,
    output.c_str()
  );

  // Prevent a character wider than
  // the available area from stalling.

  if (end == start) {

    return min(
      str.length(),
      start + utf8Bytes(
        (uint8_t)str[start]
      )
    );
  }

  return end;
}

// ========================================
// 6. DRAW MAIN SCREEN
// ========================================

void drawBaseScreen() {

  tft.fillScreen(BG);
  tft.setTextWrap(false);

  // Header
  tft.setTextSize(2);
  tft.setTextColor(GREEN);
  tft.setCursor(10, 9);
  tft.print("NOW PLAYING");

  // Divider
  tft.drawFastHLine(
    10, 34, 300, GRAY
  );

  // Album artwork border
  tft.drawRect(
    ART_X - 1,
    ART_Y - 1,
    ART_SIZE + 2,
    ART_SIZE + 2,
    GRAY
  );

  // Artwork background
  tft.fillRect(
    ART_X,
    ART_Y,
    ART_SIZE,
    ART_SIZE,
    BG
  );

  // Progress bar background
  tft.fillRect(
    BAR_X,
    BAR_Y,
    BAR_W,
    7,
    GRAY
  );

  prevBarWidth = -1;
  prevElapsedSeconds = -1;

  lastStatus = "";
}

// ========================================
// 7. STATUS SCREEN
// ========================================

void showStatus(const String& message) {

  if (!hasTrack && lastStatus == message) {
    return;
  }

  hasTrack = false;
  lastStatus = message;

  tft.fillScreen(BG);

  tft.setTextSize(2);
  tft.setTextColor(GREEN);
  tft.setCursor(10, 15);
  tft.print("SPOTIFY");

  tft.setTextSize(1);
  tft.setTextColor(WHITE);
  tft.setCursor(10, 70);
  tft.print(message);
}

// ========================================
// 8. DRAW SONG INFORMATION
// ========================================

void drawSongText() {

  // Clear only the text region.
  tft.fillRect(
    TEXT_X,
    42,
    TEXT_W,
    159,
    BG
  );

  // SONG LABEL
  tft.setTextSize(1);
  tft.setTextColor(DIM);
  tft.setCursor(TEXT_X, 46);
  tft.print("SONG");

  // Japanese-compatible song title
  japaneseText.setFont(
    u8g2_font_unifont_t_japanese2
  );

  japaneseText.setForegroundColor(WHITE);

  size_t next = drawUnicodeLine(
    songTitle,
    0,
    TEXT_X,
    76,
    TEXT_W,
    false
  );

  // Second title line if necessary
  if (next < songTitle.length()) {

    drawUnicodeLine(
      songTitle,
      next,
      TEXT_X,
      94,
      TEXT_W,
      true
    );
  }

  // ARTIST LABEL
  tft.setTextColor(DIM);
  tft.setCursor(TEXT_X, 109);
  tft.print("ARTIST");

  // Japanese-compatible artist name
  japaneseText.setForegroundColor(GREEN);

  drawUnicodeLine(
    artistName,
    0,
    TEXT_X,
    133,
    TEXT_W,
    true
  );

  // ALBUM LABEL
  tft.setTextColor(DIM);
  tft.setCursor(TEXT_X, 145);
  tft.print("ALBUM");

  // Japanese-compatible album name
  japaneseText.setForegroundColor(WHITE);

  drawUnicodeLine(
    albumName,
    0,
    TEXT_X,
    169,
    TEXT_W,
    true
  );

  // PLAYBACK STATUS
  tft.setTextColor(
    isPlaying ? GREEN : DIM
  );

  tft.setCursor(TEXT_X, 186);

  tft.print(
    isPlaying ? "PLAYING" : "PAUSED"
  );
}

// ========================================
// 9. PLAYBACK PROGRESS
// ========================================

uint32_t currentProgress() {

  uint64_t position = progressAtSync;

  if (isPlaying) {

    position += (uint32_t)(
      millis() - progressSyncMillis
    );
  }

  return (uint32_t)min(
    position,
    (uint64_t)durationMs
  );
}

void drawProgress(bool force = false) {

  if (!hasTrack) {
    return;
  }

  uint32_t progress = currentProgress();

  int barWidth = 0;

  if (durationMs > 0) {

    barWidth = (int)(
      (uint64_t)progress * BAR_W /
      durationMs
    );
  }

  barWidth = constrain(
    barWidth, 0, BAR_W
  );

  // Update only the part of the progress
  // bar that has changed.

  if (
    force ||
    prevBarWidth < 0 ||
    barWidth < prevBarWidth
  ) {

    tft.fillRect(
      BAR_X,
      BAR_Y,
      BAR_W,
      7,
      GRAY
    );

    if (barWidth > 0) {

      tft.fillRect(
        BAR_X,
        BAR_Y,
        barWidth,
        7,
        GREEN
      );
    }

  } else if (barWidth > prevBarWidth) {

    tft.fillRect(
      BAR_X + prevBarWidth,
      BAR_Y,
      barWidth - prevBarWidth,
      7,
      GREEN
    );
  }

  prevBarWidth = barWidth;

  // Update the elapsed time only
  // when the second changes.

  int seconds = progress / 1000;

  if (
    force ||
    seconds != prevElapsedSeconds
  ) {

    prevElapsedSeconds = seconds;

    tft.fillRect(
      10, 220, 300, 19, BG
    );

    char elapsed[16];
    char total[16];

    snprintf(
      elapsed,
      sizeof(elapsed),
      "%lu:%02lu",
      (unsigned long)(
        progress / 60000UL
      ),
      (unsigned long)(
        (progress / 1000UL) % 60
      )
    );

    snprintf(
      total,
      sizeof(total),
      "%lu:%02lu",
      (unsigned long)(
        durationMs / 60000UL
      ),
      (unsigned long)(
        (durationMs / 1000UL) % 60
      )
    );

    tft.setTextSize(1);
    tft.setTextColor(WHITE);

    tft.setCursor(10, 224);
    tft.print(elapsed);

    tft.setCursor(275, 224);
    tft.print(total);
  }
}

// ========================================
// 10. JPEG DECODER CALLBACK
// ========================================

bool jpegOutput(
  int16_t x,
  int16_t y,
  uint16_t w,
  uint16_t h,
  uint16_t* bitmap
) {

  // The image must fit within
  // the designated artwork area.

  if (
    x < ART_X ||
    y < ART_Y ||
    x + w > ART_X + ART_SIZE ||
    y + h > ART_Y + ART_SIZE
  ) {
    return false;
  }

  // Draw the RGB565 image block.
  tft.drawRGBBitmap(
    x, y, bitmap, w, h
  );

  return true;
}

// ========================================
// 11. SELECT ALBUM ARTWORK
// ========================================

String chooseArtwork(JsonArray images) {

  String selected;

  int smallestSuitable = INT_MAX;
  int largestFallback = -1;

  String fallback;

  for (JsonObject image : images) {

    int width = image["width"] | 0;
    String url = image["url"] | "";

    if (url.isEmpty()) {
      continue;
    }

    // Prefer the smallest image at
    // least as wide as our artwork area.

    if (
      width >= ART_SIZE &&
      width < smallestSuitable
    ) {

      selected = url;
      smallestSuitable = width;
    }

    // Keep the largest image as fallback.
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
// 12. DOWNLOAD ALBUM ARTWORK
// ========================================

bool downloadArtwork(const String& url) {

  if (!storageReady || url.isEmpty()) {
    return false;
  }

  WiFiClientSecure client;

  // Temporary development setting only.
  client.setInsecure();

  HTTPClient http;

  http.setFollowRedirects(
    HTTPC_STRICT_FOLLOW_REDIRECTS
  );

  if (!http.begin(client, url)) {
    return false;
  }

  http.setTimeout(15000);

  int status = http.GET();

  Serial.printf(
    "Artwork HTTP: %d\n",
    status
  );

  if (status != HTTP_CODE_OK) {

    http.end();
    return false;
  }

  int contentLength = http.getSize();

  // Reject unexpectedly large files.
  if (contentLength > (int)MAX_JPEG_BYTES) {

    Serial.println(
      "Artwork exceeds download limit"
    );

    http.end();
    return false;
  }

  File output = SPIFFS.open(
    COVER_FILE, "w"
  );

  if (!output) {

    http.end();
    return false;
  }

  int bytes = http.writeToStream(&output);

  output.close();
  http.end();

  if (
    bytes <= 0 ||
    bytes > (int)MAX_JPEG_BYTES ||
    (
      contentLength >= 0 &&
      bytes != contentLength
    )
  ) {

    SPIFFS.remove(COVER_FILE);

    Serial.println(
      "Artwork incomplete or oversized"
    );

    return false;
  }

  Serial.printf(
    "Artwork downloaded: %d bytes\n",
    bytes
  );

  return true;
}

// ========================================
// 13. DRAW ALBUM ARTWORK
// ========================================

void drawArtwork() {

  tft.fillRect(
    ART_X,
    ART_Y,
    ART_SIZE,
    ART_SIZE,
    BG
  );

  if (!artworkReady) {

    tft.setTextSize(1);
    tft.setTextColor(DIM);

    tft.setCursor(
      ART_X + 15,
      ART_Y + 75
    );

    tft.print("Artwork unavailable");
    return;
  }

  uint16_t width = 0;
  uint16_t height = 0;

  JRESULT result = TJpgDec.getFsJpgSize(
    &width,
    &height,
    COVER_FILE
  );

  if (result != JDR_OK) {

    Serial.printf(
      "JPEG size error: %d\n",
      result
    );

    artworkReady = false;
    return;
  }

  // Supported decoder scale factors:
  // 1, 2, 4, and 8.

  int scale = 1;

  while (
    scale < 8 &&
    (
      (width + scale - 1) / scale > ART_SIZE ||
      (height + scale - 1) / scale > ART_SIZE
    )
  ) {

    scale *= 2;
  }

  int displayW =
    (width + scale - 1) / scale;

  int displayH =
    (height + scale - 1) / scale;

  if (
    displayW > ART_SIZE ||
    displayH > ART_SIZE
  ) {

    Serial.println(
      "Image dimensions too large"
    );

    artworkReady = false;
    return;
  }

  // Center the image inside its region.
  int drawX = ART_X +
    (ART_SIZE - displayW) / 2;

  int drawY = ART_Y +
    (ART_SIZE - displayH) / 2;

  TJpgDec.setJpgScale(scale);

  result = TJpgDec.drawFsJpg(
    drawX,
    drawY,
    COVER_FILE
  );

  Serial.printf(
    "JPEG render: %d (%ux%u scaled 1/%d)\n",
    result,
    width,
    height,
    scale
  );

  if (result != JDR_OK) {
    artworkReady = false;
  }
}

// ========================================
// 14. FETCH SPOTIFY PLAYBACK
// ========================================

void fetchSpotify() {

  WiFiClientSecure client;

  // Temporary prototype setting.
  client.setInsecure();

  HTTPClient http;

  if (!http.begin(client, SPOTIFY_URL)) {

    Serial.println(
      "Spotify HTTP setup failed"
    );

    return;
  }

  const char* responseHeaders[] = {
    "Retry-After"
  };

  http.collectHeaders(
    responseHeaders, 1
  );

  http.setTimeout(10000);

  http.addHeader(
    "Authorization",
    String("Bearer ") +
    SPOTIFY_ACCESS_TOKEN
  );

  int status = http.GET();

  Serial.printf(
    "Spotify HTTP: %d\n",
    status
  );

  // No current playback
  if (status == 204) {

    http.end();

    showStatus(
      "No current Spotify playback"
    );

    return;
  }

  // Expired access token
  if (status == 401) {

    http.end();

    showStatus(
      "Access token expired"
    );

    nextPollAt =
      millis() + 60000UL;

    return;
  }

  // API rate limit
  if (status == 429) {

    unsigned long retrySeconds =
      http.header("Retry-After").toInt();

    if (!retrySeconds) {
      retrySeconds = 60;
    }

    http.end();

    nextPollAt =
      millis() + retrySeconds * 1000UL;

    Serial.printf(
      "Rate limited; retry after %lu s\n",
      retrySeconds
    );

    return;
  }

  if (status != 200) {

    http.end();

    Serial.println(
      "Spotify request failed"
    );

    return;
  }

  // Read JSON response
  String response = http.getString();
  http.end();

  JsonDocument doc;

  DeserializationError error =
    deserializeJson(doc, response);

  if (error) {

    Serial.printf(
      "JSON error: %s\n",
      error.c_str()
    );

    return;
  }

  JsonVariant track = doc["item"];

  if (
    track.isNull() ||
    !track["name"].is<const char*>()
  ) {

    showStatus(
      "No music track available"
    );

    return;
  }

  // Retrieve song information
  String newId =
    track["id"] | "";

  String newTitle =
    track["name"] | "";

  String newAlbum =
    track["album"]["name"] | "";

  String newArtist;

  for (
    JsonObject artist :
    track["artists"].as<JsonArray>()
  ) {

    if (newArtist.length()) {
      newArtist += ", ";
    }

    newArtist +=
      artist["name"].as<String>();
  }

  // Get album artwork URL
  String newArtworkURL = chooseArtwork(
    track["album"]["images"].as<JsonArray>()
  );

  bool newPlaying =
    doc["is_playing"] | false;

  uint32_t newProgress =
    doc["progress_ms"] | 0UL;

  uint32_t newDuration =
    track["duration_ms"] | 0UL;

  // Determine which regions need updating.
  bool redrawText =
    !hasTrack ||
    newId != trackId ||
    newTitle != songTitle ||
    newArtist != artistName ||
    newAlbum != albumName ||
    newPlaying != isPlaying;

  bool newArtwork =
    !hasTrack ||
    newArtworkURL != renderedArtURL;

  // Store current playback information.
  trackId = newId;
  songTitle = newTitle;
  artistName = newArtist;
  albumName = newAlbum;
  artworkURL = newArtworkURL;

  isPlaying = newPlaying;

  progressAtSync = min(
    newProgress,
    newDuration
  );

  durationMs = newDuration;

  progressSyncMillis = millis();

  // Draw interface if this is a new track.
  if (!hasTrack) {

    drawBaseScreen();
    hasTrack = true;
  }

  // Redraw text only when necessary.
  if (redrawText) {
    drawSongText();
  }

  // Retry artwork after failure.
  bool retryArtwork =
    !artworkReady &&
    millis() - lastArtAttempt >= ART_RETRY_MS;

  if (newArtwork || retryArtwork) {

    lastArtAttempt = millis();
    renderedArtURL = newArtworkURL;

    artworkReady = downloadArtwork(
      newArtworkURL
    );

    drawArtwork();
  }

  // Synchronize playback progress.
  drawProgress(true);

  Serial.print("Song: ");
  Serial.println(songTitle);

  Serial.print("Artist: ");
  Serial.println(artistName);
}

// ========================================
// 15. SETUP
// ========================================

void setup() {

  Serial.begin(115200);

  // Initialize SPI
  SPI.begin(
    TFT_SCLK,
    -1,
    TFT_MOSI,
    TFT_CS
  );

  // Initialize display
  tft.begin();
  tft.setRotation(1);

  // Initialize Japanese Unicode rendering
  japaneseText.begin(tft);

  japaneseText.setFontMode(1);
  japaneseText.setFontDirection(0);

  japaneseText.setFont(
    u8g2_font_unifont_t_japanese2
  );

  japaneseText.setForegroundColor(WHITE);

  // Initialize JPEG decoder
  TJpgDec.setCallback(jpegOutput);
  TJpgDec.setSwapBytes(false);
  TJpgDec.setJpgScale(1);

  // Initialize flash storage
  storageReady = SPIFFS.begin(true);

  if (!storageReady) {

    Serial.println(
      "SPIFFS unavailable"
    );
  }

  // Connect to Wi-Fi
  showStatus("Connecting to WiFi...");

  WiFi.mode(WIFI_STA);

  WiFi.begin(
    WIFI_SSID,
    WIFI_PASS
  );

  unsigned long started = millis();

  while (
    WiFi.status() != WL_CONNECTED &&
    millis() - started < 15000UL
  ) {

    delay(250);
  }

  if (WiFi.status() == WL_CONNECTED) {

    Serial.println("WiFi connected!");

    showStatus(
      "Connecting to Spotify..."
    );

  } else {

    showStatus(
      "WiFi connection pending"
    );
  }

  nextPollAt = 0;
}

// ========================================
// 16. MAIN LOOP
// ========================================

void loop() {

  unsigned long now = millis();

  // Reconnect Wi-Fi when necessary.
  if (WiFi.status() != WL_CONNECTED) {

    if (
      now - lastWiFiAttempt >= WIFI_RETRY_MS
    ) {

      lastWiFiAttempt = now;
      WiFi.reconnect();
    }

    delay(50);
    return;
  }

  // Retrieve playback information
  // approximately every 10 seconds.
  if (
    nextPollAt == 0 ||
    (int32_t)(now - nextPollAt) >= 0
  ) {

    nextPollAt = now + POLL_MS;

    fetchSpotify();
  }

  // Update playback progress every second.
  if (
    hasTrack &&
    millis() - lastProgressDraw >= 1000UL
  ) {

    lastProgressDraw = millis();

    drawProgress();
  }

  delay(10);
}
