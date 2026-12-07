# LStech Smart DeskBuddy V2

ESP32-C3 Super Mini firmware based on the existing Smart Mood / Cricket / Alarm / Stopwatch project.

## V2 additions
- Phone-based Wi-Fi provisioning; credentials are stored in ESP32 Preferences/NVS.
- Local firmware upload from the mobile dashboard (`.bin`).
- Online update check and install using `manifest.json` and a GitHub Release asset.
- Existing OLED, touch, alarm, stopwatch, mood and cricket features retained from the supplied base sketch.

## Hardware
- ESP32-C3 Super Mini
- SSD1306 OLED 128x64 I2C, address 0x3C: SDA GPIO0, SCL GPIO1
- TTP223 touch sensor: GPIO3
- Active buzzer: GPIO10

## Arduino IDE libraries
- Adafruit GFX Library
- Adafruit SSD1306
- ArduinoJson 7.x

Select the correct ESP32-C3 board and a partition scheme that supports OTA (two app slots). Compile and upload this first V2 firmware over USB once.

## First Wi-Fi setup
If no saved Wi-Fi credentials exist, the device creates:
- Wi-Fi hotspot: `LStech-DeskBuddy-Setup`
- Password: `DeskBuddy123`
- Dashboard: `http://192.168.4.1`

Connect the phone to that hotspot, open the dashboard, enter a 2.4 GHz Wi-Fi SSID/password and save. The device restarts and joins that network. The dashboard then opens at the IP shown in Serial Monitor (115200 baud).

## Local OTA
Open the dashboard, choose a `.bin` firmware file and submit the upload. Keep the device powered until it restarts. The `.bin` must be built for the same ESP32-C3 board and compatible partition layout.

## Online OTA release process
1. Build the sketch in Arduino IDE for ESP32-C3.
2. Export the compiled binary (`Sketch > Export Compiled Binary`).
3. Rename the matching application binary to `DeskBuddy_V2.bin`.
4. Create a GitHub Release in this repository and upload `DeskBuddy_V2.bin` as a release asset.
5. Keep `manifest.json` in the `main` branch. Its `version` must be newer than `FIRMWARE_VERSION` in the sketch, and its `url` must point to the release asset.
6. For every future firmware release, increment `FIRMWARE_VERSION` in the sketch, update `manifest.json` version, upload the new release asset, and publish the release.

The online updater fetches the manifest from the public `main` branch and downloads the release asset. HTTPS certificate verification is currently disabled in this starter firmware (`setInsecure()`); use this only with the trusted fixed GitHub URLs and consider certificate pinning for a hardened public deployment.

## Important
- Do not publish Wi-Fi passwords or private API keys in this repository.
- The initial V2 installation must be done over USB. After that, OTA can be used.
- OTA was prepared from the supplied source but has not yet been compiled or tested on the user's physical board. Test with USB recovery available before relying on wireless updates.
