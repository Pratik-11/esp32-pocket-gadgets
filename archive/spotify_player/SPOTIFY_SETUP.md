# Spotify Now Playing — setup (one time, ~5 minutes)

Hardware and wiring are the same as the weather station (1.8" ST7735 TFT + ESP32 DevKit,
touch sensors on GPIO32 and GPIO33).

## 1. Create a Spotify developer app
1. Go to https://developer.spotify.com/dashboard and log in with your Spotify account.
2. **Create app** — any name/description (e.g. "Pixel Display").
3. **Redirect URI**: add exactly `http://127.0.0.1:8888/callback` and click **Add**.
4. Tick **Web API**, accept the terms, **Save**.
5. Open the app → **Settings** → copy the **Client ID**, click "View client secret" and copy the **Client secret**.
6. If Spotify shows **User Management**, add the email of the Spotify account you listen on.

## 2. Log in once from this computer
```bash
cd archive/spotify_player
python3 get_refresh_token.py YOUR_CLIENT_ID YOUR_CLIENT_SECRET
```
Your browser opens Spotify → **Agree**. The script saves everything into `secrets.h`
(it never prints your tokens). Keep `secrets.h` private — don't share or upload it anywhere.

## 3. Upload
```bash
arduino-cli compile --upload -p /dev/ttyUSB0 --fqbn esp32:esp32:esp32:PartitionScheme=huge_app spotify_player
```
Arduino IDE: board **ESP32 Dev Module**, **Partition Scheme → Huge APP**, Upload.

Libraries: Adafruit ST7735 and ST7789, Adafruit GFX, WiFiManager, ArduinoJson, TJpg_Decoder.

## Using it
* Play anything on Spotify (phone, PC, speaker) — the screen shows album art, a spinning record,
  scrolling title / artist / album, animated equaliser and a live progress bar.
* **Touch 1 (GPIO32)**: next track  **Touch 2 (GPIO33)**: play / pause
  (skip/pause are Spotify **Premium** only; showing the song works on Free).
* WiFi: uses the WiFi saved earlier. If none, join `Pixel-Spotify` with your phone and open `http://192.168.4.1`.

## Messages on screen
| Message | Meaning |
|---|---|
| Spotify keys missing | `secrets.h` is empty — do step 2, then upload again |
| Spotify login failed | Wrong client secret or the login was revoked — redo step 2 |
| Nothing playing | Spotify is idle — start a song |
| Needs Premium | Skip / pause need Spotify Premium |
| No active device | Open Spotify on your phone first |
