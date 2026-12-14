# Spotify and Weather

Open [SpotifyAndWeather.ino](SpotifyAndWeather/SpotifyAndWeather.ino) in Arduino IDE. This is the main sketch for an ESP32-S3 and a 320×240 ILI9341 display in landscape orientation.

While music plays, the left half shows the clock and current weather. The right half shows album art, the song, artist and playback progress. Long labels scroll independently. Pausing or stopping playback expands the weather view until Spotify reports active playback again. The sketch checks Spotify every five seconds and refreshes weather every 15 minutes.

## Set up the display

1. Install the ESP32 board package and select your ESP32-S3 board. The sketch uses the built-in certificate bundle in ESP32 Arduino core 4.0.0. Install ArduinoJson 7, Adafruit GFX, Adafruit ILI9341, TJpg_Decoder and U8g2_for_Adafruit_GFX with their dependencies.
2. Connect the display using the pins below. On a 4 MB ESP32-S3, **Tools → Partition Scheme → No OTA (2MB APP/2MB SPIFFS)** works with USB uploads. Keep your existing scheme if the firmware fits. Album covers are decoded in RAM and require no filesystem setup.
3. Register `http://127.0.0.1:8888/callback` as a redirect URI for your Spotify app. From the repository root, run `python -m pip install requests` and then `python tools/spotify_auth/authorize.py`. Enter the app's client ID and approve access in your browser.
4. If you don't already have `SpotifyAndWeather/secrets.h`, copy [secrets.example.h](SpotifyAndWeather/secrets.example.h) to that name. Fill in Wi-Fi details and copy `client_id` and `refresh_token` from `tools/spotify_auth/tokens.json` into `SPOTIFY_CLIENT_ID` and `INITIAL_REFRESH_TOKEN`. Both local files are ignored by Git.
5. Change the Atlanta coordinates, city and Eastern time zone near the top of the sketch if needed. Upload it and open Serial Monitor at 115200 baud for connection diagnostics.

| Display signal | ESP32 GPIO |
| --- | --- |
| CS | 10 |
| DC | 9 |
| RST | 8 |
| MOSI | 11 |
| SCLK | 12 |

### Missing album art

The display tries the preferred cover and then a smaller version if available. If both fail, check Serial Monitor at 115200 baud for the artwork HTTP status, transfer errors or JPEG decoder result. A JPEG render result of 0 means success.

### Windows build check

If the ESP32 4.0.0 linker stops at a space in your Windows username, run [build.ps1](tools/build.ps1) from PowerShell. It calls the Arduino IDE's bundled CLI with a temporary quoting fix and the 2 MB app setting. It only compiles the sketch.

## Tools and standalone examples

| File | What it does |
| --- | --- |
| [authorize.py](tools/spotify_auth/authorize.py) | Authorizes Spotify, saves a local refresh token and checks playback. |
| [DisplayTest](examples/DisplayTest/DisplayTest.ino) | Draws a sample player to check the screen and wiring. |
| [WiFiDisplayTest](examples/WiFiDisplayTest/WiFiDisplayTest.ino) | Shows network status, IP address and signal strength. |
| [TimeDateWeatherTest](examples/TimeDateWeatherTest/TimeDateWeatherTest.ino) | Tests the clock and Open-Meteo weather without Spotify. |
| [SpotifyESP32Test](examples/SpotifyESP32Test/SpotifyESP32Test.ino) | Earlier playback test using a temporary access token in its own local `secrets.h`. |

The Wi-Fi and weather examples have inline placeholders. Keep actual passwords out of tracked sketches.
