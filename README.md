# SUPLA firmware based on ESP8266_RTOS/ESP-IDF SDK with esp-libsupla component

## compatibility

- [ESP8266 RTOS-SDK](https://github.com/espressif/ESP8266_RTOS_SDK)
- [ESP-IDF](https://github.com/espressif/ESP-IDF)

## How to start

#### Clone this repo with submodules:
`git clone --recursive https://github.com/QB4-dev/esp-supla-firmware`
#### To compile firmware for selected board go to `boards` directory and run:

`make` for ESP8266-based boards with and ESP8266_RTOS SDK 

`idf.py build` for ESP32-based boards with  and ESP-IDF SDK 

## Device setup

In configuration mode, use the SUPLA Android app's add-device wizard or
connect to the device's `SUPLA-…` Wi-Fi network and open `http://192.168.4.1/`.
Use **Save & restart** to apply the Wi-Fi and SUPLA settings. A blank password
keeps the saved key only when the SSID is unchanged. Use **Board** for
board-specific options or **Firmware** for OTA updates. Select the device
name in the navbar to view connection status. On mobile, tap the menu icon
beside the name to expand or collapse the navigation links.

Keep `GET /` and `POST /` uncompressed. The wizard reads the status block
immediately after the `h1` and the `sid`, `wpw`, `svr`, `eml` inputs without
running JavaScript. It checks `#msg` for `Data saved` before posting again
with `rbt=1`.
