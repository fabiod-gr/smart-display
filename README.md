# Smart Display

This is a desk display powered by an ESP32-S3 that shows the time, date, weather and whatever I’m listening to on Spotify. You can skip songs, go back a track, pause or resume playback and adjust the screen’s brightness. The music plays on your phone, computer or whichever device you have Spotify running on. The way I think of it is like an Apple Carplay type device but for your desk!

**The only sketch you need to upload is [SmartDisplayFirmware.ino](SmartDisplayFirmware/SmartDisplayFirmware.ino).** The `examples` folder contains the programs that were used to test the ESP32 and the display but those are mainly there for documentation and for any curious users.

## Current State of the Project
As of December 22, 2026: PCBs have been ordered from OSH Park and parts have been ordered from DigiKey. Now I just gotta wait.

Read the current documentation [here!](https://docs.google.com/document/d/1wtIMcx2-VqOdVUEEtMYXAoiaFr0ZzUJcKfbepXmt9kk/edit?usp=sharing)

## What you’ll need (Breadboard)

If you want to make this on a breadboard, you'll need the following:

- [ESP32-S3 N16R8](https://a.co/d/0gg5mUrq)
- [ILI9341 Interface SPI 240x320](https://a.co/d/0845P5FW)
- 4x Buttons
- 1x 10 kOhm Linear Potentiometer
- Arduino IDE (to upload the firmware to the ESP32)
- USB-C Cable
- Spotify [Premium for playback controls](https://developer.spotify.com/documentation/web-api/reference/pause-a-users-playback)
- Breadboard(s), obviously
- Jumper Wires

## Wiring

Disconnect power before wiring the display. These are the pins I used for the final firmware.

| LCD pin | ESP32-S3 pin |
| --- | --- |
| VCC | 3V3 |
| GND | GND |
| CS | GPIO 10 |
| RESET | GPIO 8 |
| DC | GPIO 9 |
| SDI (MOSI) | GPIO 11 |
| SCK | GPIO 12 |
| LED (backlight control on my module) | GPIO 13 |

**Check your LCD’s LED pin first.** GPIO 13 outputs a 3.3 V PWM control signal. If your module expects backlight power on that pin, use a suitable driver with current limiting and a common ground. Don’t power the backlight directly from a GPIO or connect GPIO 13 to a pin tied to the supply.

Connect one side of each button to its GPIO and the other side to GND. The firmware enables the internal pull-ups.

| Button | ESP32-S3 pin |
| --- | --- |
| Previous track | GPIO 4 |
| Play/Pause | GPIO 5 |
| Next track | GPIO 6 |
| Mode | GPIO 7 |

For the **brightness knob**, connect the two outer terminals of the potentiometer to 3V3 and GND and the center terminal (wiper) to **GPIO 1**. If turning the knob clockwise makes the screen dimmer, swap the two outer connections.

## What you’ll need (PCB)

If you decided you wanted to use the PCB I designed this is what you'll need:

- My [PCB](KiCadFiles/SmartDisplay.kicad_pcb), obviously
- Everything on the [Bill of Materials](KiCadFiles/SmartDisplayBOM.csv)
- [ILI9341 Interface SPI 240x320](https://a.co/d/0845P5FW)
- Spotify [Premium for playback controls](https://developer.spotify.com/documentation/web-api/reference/pause-a-users-playback)
- Arduino IDE (to upload the firmware to the ESP32)

You'll have to solder everything onto the PCB. Once you do that you'll be ready to move on to the next step.

## Getting the firmware up and running

### 1. Set up the Arduino IDE

Install **esp32 by Espressif Systems** through Boards Manager. I used version **4.0.0** of the board package. The firmware uses its built-in certificate bundle.

Plug the ESP32 into your computer and open the **Tools** menu in the Arduino IDE. Select the board first so the rest of the options show up. These are the settings I used for the ESP32-S3 N16R8.

| Arduino IDE setting | Value |
| --- | --- |
| Board | ESP32S3 Dev Module |
| Flash Size | 16 MB (128Mb) |
| PSRAM | OPI PSRAM |
| Partition Scheme | **Huge APP (3MB No OTA/1MB SPIFFS)** |
| USB Mode | Hardware CDC and JTAG |
| USB CDC On Boot | Enabled |
| Upload Mode | UART0 / Hardware CDC |
| Port | Select the COM port that appears when you plug in the board. |

In Library Manager, install these libraries along with their dependencies.

- ArduinoJson 7
- Adafruit GFX Library
- Adafruit ILI9341
- TJpg_Decoder
- U8g2_for_Adafruit_GFX

### 2. Authorize Spotify

Create an app in the [Spotify Developer Dashboard](https://developer.spotify.com/dashboard). Add the following redirect URI exactly as it appears here, save your changes and copy the app’s **Client ID**.

```text
http://127.0.0.1:8888/callback
```

Open a terminal in the folder containing this README and run these two commands.

```sh
python -m pip install requests
python tools/spotify_auth/authorize.py
```

Paste your Client ID when prompted. The [authorization script](tools/spotify_auth/authorize.py) will open your browser. Sign in with the Spotify account you’ll be listening on and approve access.

Once you see `Spotify authorization successful!`, open `tools/spotify_auth/tokens.json`. If the terminal also says `No current playback found.`, you’re still good to go. The script saves your token before it checks what song you’re playing.

### 3. Add your Wi-Fi and Spotify info

Make a copy of [secrets.example.h](SmartDisplayFirmware/secrets.example.h) in the same folder and name it `secrets.h`. Open the copy and replace the four placeholders inside the quotation marks.

| In `SmartDisplayFirmware/secrets.h` | What to enter |
| --- | --- |
| `WIFI_SSID` | Your Wi-Fi network name |
| `WIFI_PASS` | Your Wi-Fi password |
| `SPOTIFY_CLIENT_ID` | The `client_id` value from `tokens.json` |
| `INITIAL_REFRESH_TOKEN` | The `refresh_token` value from `tokens.json` |

Keep both files private. I’ve added `secrets.h` and `tokens.json` to [.gitignore](.gitignore). The ESP32 renews its own access tokens, so you can close the Python script after setup.

### 4. Upload and test it

1. Connect the ESP32-S3 to your computer and open [SmartDisplayFirmware.ino](SmartDisplayFirmware/SmartDisplayFirmware.ino) in the Arduino IDE.
2. Select the board’s USB port under **Tools → Port** and click **Upload**.
3. Start playing a song on your phone or computer. Once the ESP32 connects to Wi-Fi, you should see the clock and weather on the left and the album cover, song, artist and progress bar on the right.
4. Press **Play/Pause**. The heading should change to **PAUSED**. Press it again to resume, then turn the knob to check the backlight.

## Using the display

Press **Mode** to cycle through the three views in order.

| View | What you’ll see |
| --- | --- |
| **Combined** | Clock and weather on the left, Spotify on the right. This is the default. |
| **Spotify Only** | A larger album cover and song info, with the time and date in the upper right corner. |
| **Clock & Weather** | A clock with seconds, today’s weather and the next three days’ forecasts with highs and lows in °F. |

If you pause or stop playback in the combined view, the display waits 10 seconds before switching to Clock & Weather. Start playing music again and it’ll switch back. If you pick Clock & Weather yourself, it stays there until you press **Mode** again. The music buttons still work.

### Setting your location

You can leave `AUTO_LOCATION` on for the first upload. The ESP32 estimates your city from your network’s public IP using [ipapi.co](https://ipapi.co/api/) or [IPWhois](https://ipwhois.io/documentation). [Open-Meteo](https://open-meteo.com/en/docs) provides the local time offset and weather. The weather updates every 15 minutes and at local midnight.

If the display thinks you live a couple of cities over, set `AUTO_LOCATION` to `false` near the top of the sketch. Update `WEATHER_CITY`, `WEATHER_LATITUDE`, `WEATHER_LONGITUDE` and `LOCAL_TIME_ZONE`, then upload the sketch again. Use the same POSIX time zone format as the Eastern time example in the sketch.

## Troubleshooting

Open **Serial Monitor at 115200 baud**. Here’s what I’d check first.

| Problem | What to check |
| --- | --- |
| `secrets.h` is missing | Make sure it’s in the same folder as `SmartDisplayFirmware.ino` and didn’t get saved as `secrets.h.txt`. |
| The sketch is too large | Check that **Tools → Partition Scheme** is set to **Huge APP (3MB No OTA/1MB SPIFFS)**. |
| The screen says **Reauthorize Spotify** | Run the Python script again, update both Spotify values in `secrets.h` and reupload the firmware. |
| The song shows up but the controls don’t work | Start playback on an active device. If you previously granted read-only access, repeat steps 2–4 to grant playback control. Pressing Play/Pause should print `Play/Pause pressed on GPIO 5`. |
| The clock says **UTC** or the city is missing | Look for `Location resolved by` and `Open-Meteo: weather and local time updated`. If both lookups fail, the ESP32 retries in a minute. You can also [set your location manually](#setting-your-location). |
| The backlight doesn’t respond | Turn the knob and check the GPIO 1 reading and GPIO 13 duty cycle. At full brightness you should see `256/256`. |

If the Windows linker trips over a space in your username, run `.\tools\build.ps1` from the repo root in PowerShell. The [build script](tools/build.ps1) checks that the firmware compiles. You’ll still need to upload it through the Arduino IDE.
