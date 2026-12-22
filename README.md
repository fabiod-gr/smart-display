# Spotify and Weather

Open [SmartDisplayFirmware.ino](SmartDisplayFirmware/SmartDisplayFirmware.ino) in Arduino IDE. This is the final sketch for an ESP32-S3 and a 320×240 ILI9341 display in landscape orientation.

While music plays, the left half shows the clock and current weather. The right half shows album art, the song, artist and playback progress. Long labels scroll independently. The sketch checks Spotify about every two seconds during playback, every three seconds while waiting for playback to resume, and shortly after button commands. [Open-Meteo](https://open-meteo.com/en/docs) supplies current conditions and a three-day forecast every 15 minutes and at local midnight.

## Set up the display

1. Install the ESP32 board package and select your ESP32-S3 board. The sketch uses the built-in certificate bundle in ESP32 Arduino core 4.0.0. Install ArduinoJson 7, Adafruit GFX, Adafruit ILI9341, TJpg_Decoder and U8g2_for_Adafruit_GFX with their dependencies.
2. Connect the display using the pins below. On a 4 MB ESP32-S3, **Tools → Partition Scheme → No OTA (2MB APP/2MB SPIFFS)** works with USB uploads. Keep your existing scheme if the firmware fits. Album covers are decoded in RAM and require no filesystem setup.
3. Register `http://127.0.0.1:8888/callback` as a redirect URI for your Spotify app. From the repository root, run `python -m pip install requests` and then `python tools/spotify_auth/authorize.py`. Enter the app's client ID and approve access in your browser.
4. If you don't already have `SmartDisplayFirmware/secrets.h`, copy [secrets.example.h](SmartDisplayFirmware/secrets.example.h) to that name. Fill in Wi-Fi details and copy `client_id` and `refresh_token` from `tools/spotify_auth/tokens.json` into `SPOTIFY_CLIENT_ID` and `INITIAL_REFRESH_TOKEN`. Both local files are ignored by Git.
5. Upload the sketch and open Serial Monitor at 115200 baud for connection diagnostics.

### Location and time

The ESP32 waits for Wi-Fi, an IP address and a synchronized clock before making HTTPS requests. It asks [ipapi.co](https://ipapi.co/api/) for the city and coordinates associated with the network's public IP, then tries [IPWhois](https://ipwhois.io/documentation) if necessary. Neither request sends your Wi-Fi name or password. [Open-Meteo](https://open-meteo.com/en/docs) resolves the time zone from the coordinates and supplies the local UTC offset with each forecast. Daylight saving changes appear on the next successful refresh.

Location is approximate. VPNs, hotspots and ISP routing can place you in a different city. The display checks again after reconnecting and every six hours. If both lookups fail, it retries in one minute and keeps the last location in memory. On a fresh boot it shows **Location unavailable** and labels the clock **UTC** until local time is available. To opt out or correct an inaccurate estimate, set `AUTO_LOCATION` to `false` and edit `WEATHER_LATITUDE`, `WEATHER_LONGITUDE`, `WEATHER_CITY` and `LOCAL_TIME_ZONE` in the sketch.

At 115200 baud, look for `Location resolved by` followed by `Open-Meteo: weather and local time updated`. If a request fails, Serial Monitor identifies the service and reports the connection, HTTP or data error.

| Display signal | ESP32 GPIO |
| --- | --- |
| CS | 10 |
| DC | 9 |
| RST | 8 |
| MOSI | 11 |
| SCLK | 12 |

## Buttons and display modes

Wire each normally open momentary switch between its GPIO and GND. The sketch enables internal pull-ups. Press and release once per command.

| ESP32-S3 pin | Button |
| --- | --- |
| GPIO 4 | Previous track |
| GPIO 5 | Pause or resume |
| GPIO 6 | Next track |
| GPIO 7 | Cycle display mode |

The display starts in combined mode. In both Spotify views, **NOW PLAYING** changes to **PAUSED** as soon as the display detects a pause. GPIO 7 cycles through these views in order.

1. **Spotify and weather** keeps the song visible for 10 seconds after detecting a pause or stop. If playback stays idle, the display switches to **Clock & Weather** and returns when playback resumes. Manually choosing the combined view while idle keeps both panels visible.
2. **Spotify only** shows a larger cover, larger scrolling song and artist labels and a full-width progress bar. The upper-right corner shows playback status, local time and date. A paused track stays visible if Spotify still reports it. The display waits 10 seconds before showing **No active playback**.
3. **Clock & Weather** shows the clock with seconds and the date above current conditions on the left and the next three days' weather icons, highs and lows in °F on the right. Selecting this view manually suspends Spotify polling until you change modes. The music buttons still work. From this view, GPIO 7 always returns to the combined view.

### Enable playback controls

Spotify [playback control](https://developer.spotify.com/documentation/web-api/reference/pause-a-users-playback) requires Premium and an active Spotify device. Start playback on your phone or computer first. The ESP32 controls that device over Wi-Fi.

If you previously set up the read-only display, run `python tools/spotify_auth/authorize.py` again and approve `user-modify-playback-state`. Copy the new `refresh_token` from `tools/spotify_auth/tokens.json` into `INITIAL_REFRESH_TOKEN` in `SmartDisplayFirmware/secrets.h`. Check that the client IDs match and upload the sketch again. A read-only token can still display songs even when button commands fail.

Serial Monitor at 115200 baud reports each command. HTTP 204 means accepted. For 403 check the account, authorization and playback restrictions. For 404 start playback on a Spotify device. For 429 wait for Spotify's retry interval.

Pressing GPIO 5 should print `Play/Pause pressed on GPIO 5`. If it doesn't, check that pressing the switch connects GPIO 5 to GND. The ESP32 checks Spotify's current state before sending the play or pause request. Look for `Spotify play HTTP` or `Spotify pause HTTP` after the state check.

### Brightness knob

Use a 10 kΩ linear potentiometer. Connect one outer terminal to **3V3**, the center wiper to **GPIO 1** and the other outer terminal to **GND**. Swap the outer terminals if you want to reverse the direction.

**GPIO 13** outputs a 20 kHz active-high PWM signal. Connect it to a 3.3 V compatible backlight control input on the display or an external backlight driver with a shared ground. Check the module's pinout first. A raw LED supply pin needs a suitable driver and current limiting. Do not power the backlight directly from a GPIO or connect the GPIO to a pin tied to the supply. A backlight wired permanently to power stays at full brightness.

The knob keeps a small minimum brightness so the screen remains visible. Change `BACKLIGHT_PIN` in the sketch if your driver uses a different pin.

Serial Monitor reports the filtered GPIO 1 reading and GPIO 13 duty after a brightness change settles. The sketch ignores small movements to prevent noise from changing brightness. Set `BACKLIGHT_ACTIVE_LOW` to `true` only if your driver expects an inverted signal.

If the light flickers while the image stays intact, select **Clock & Weather** and turn the knob to maximum. With the default settings and ESP32 core 4.0, look for `256/256` at 115200 baud. This holds the output continuously high. If it still flickers at a steady maximum, check the display supply, common ground, LED jumper and driver connections with power disconnected. If the reported duty changes with the knob stationary, check the potentiometer wiper and its ground connection.

### Test the backlight

The dashboard uses **Awake** mode (`WiFi.setSleep(false)`). In testing, the backlight flickered with Wi-Fi power saving enabled and stayed steady in Awake mode. Keeping the radio awake can increase power use.

Upload [BacklightTest](examples/BacklightTest/BacklightTest.ino) with the same board and partition settings as the dashboard. Keep the ESP32's saved network settings intact. The test starts with Wi-Fi off and never samples the knob. The gray screen stays static between button presses and connection status changes.

1. Watch **100% steady GPIO** for 30 seconds. GPIO 13 stays high with PWM disabled.
2. Tap **Mode** (GPIO 7) and watch **50% fixed PWM** for 30 seconds. Tap again to compare.
3. Keep brightness fixed. Tap **Next** (GPIO 6) to connect using the ESP32's saved Wi-Fi network. Wait for **Save power** before comparing. If you see **Not connected**, the connection test is inconclusive.
4. Tap **Next** again for **Awake** (Wi-Fi power saving disabled), then again for **Wi-Fi off**. Compare each state for 30 seconds. Repeat the cycle to check whether the effect follows the radio mode.
5. While connected, tap **Play/Pause** (GPIO 5) to start or stop one ping per second to the local router. Watch for matching flashes. This test does not contact Spotify.
6. Upload [SmartDisplayFirmware](SmartDisplayFirmware/SmartDisplayFirmware.ino) again to restore the dashboard. Reset alone restarts the test.

If both settings flicker, check the display power, ground and backlight connections. If only half brightness flickers, check the backlight driver's PWM response.

### Missing album art

The display tries the preferred cover and then a smaller version if available. If both fail, check Serial Monitor at 115200 baud for the artwork HTTP status, transfer errors or JPEG decoder result. A JPEG render result of 0 means success.

### Windows build check

If the ESP32 4.0.0 linker stops at a space in your Windows username, run [build.ps1](tools/build.ps1) from PowerShell. It calls the Arduino IDE's bundled CLI with a temporary quoting fix and the 2 MB app setting. It only compiles the sketch.

## Tools and standalone examples

| File | What it does |
| --- | --- |
| [authorize.py](tools/spotify_auth/authorize.py) | Authorizes Spotify, saves a local refresh token and checks playback. |
| [DisplayTest](examples/DisplayTest/DisplayTest.ino) | Draws a sample player to check the screen and wiring. |
| [BacklightTest](examples/BacklightTest/BacklightTest.ino) | Tests backlight brightness, Wi-Fi power saving and local network activity independently. |
| [WiFiDisplayTest](examples/WiFiDisplayTest/WiFiDisplayTest.ino) | Shows network status, IP address and signal strength. |
| [TimeDateWeatherTest](examples/TimeDateWeatherTest/TimeDateWeatherTest.ino) | Tests the clock and Open-Meteo weather without Spotify. |
| [SpotifyESP32Test](examples/SpotifyESP32Test/SpotifyESP32Test.ino) | Earlier playback test using a temporary access token in its own local `secrets.h`. |

The Wi-Fi and weather examples have inline placeholders. Keep actual passwords out of tracked sketches.
