# SUPLA firmware based on ESP8266_RTOS/ESP-IDF SDK with esp-libsupla component

## compatibility

- [ESP8266 RTOS-SDK](https://github.com/espressif/ESP8266_RTOS_SDK)
- [ESP-IDF](https://github.com/espressif/ESP-IDF)

## How to start

#### Clone this repo with submodules:
`git clone --recursive https://github.com/QB4-dev/esp-supla-firmware`

For an existing checkout, run `git submodule update --init --recursive` and
start with a fresh board build directory after migrating from the monolithic
driver library.

From the selected board directory, run `make` with ESP8266 RTOS SDK or
`idf.py build` with ESP-IDF for ESP32.

### Hardware drivers

The [esp-idf-lib](https://github.com/esp-idf-lib) drivers are individual
submodules under `components`. Use the pinned commits rather than tracking
upstream branches: both `component.mk` (ESP8266 RTOS SDK) and `CMakeLists.txt`
(ESP-IDF) are required. The I2C driver is pinned before the I2C master API
migration. Check both SDKs before advancing driver pins.

Each chip driver lives inside its adapter component, for example
`components/thermometer-dht/dht`. The adapter compiles the nested source
privately. Only shared I2C, helper and board button dependencies remain
standalone. Boards own backend storage and initialize the I2C bus once.

SUPLA channels take logical devices from `basic`, not bus handles or pin maps:

- `input_t` represents one digital signal. `input-gpio` and `input-pca9557`
  can drive the same click, switch or binary sensor channel. Bind one instance
  per pin, sharing the expander descriptor between its inputs.
- `rgbw_t` represents one fixture or dimmer. `rgbw-pca9632` handles output
  routing for one RGBW/CCT fixture or four independent dimmers. `rgbw-ledc`
  uses native fades; select software fading for devices without native fades.
- `thermometer_t` is shared by the DHT and DS3231 adapters. The board still
  controls RTC initialization and time synchronization.

## Device setup

In configuration mode, use the SUPLA Android app's add-device wizard or
connect to the device's `SUPLA-…` Wi-Fi network and open `http://192.168.4.1/`.
Use **Save & restart** to apply the Wi-Fi and SUPLA settings. A blank password
keeps the saved key only when the SSID is unchanged. Use **Config** for
board-specific options or **Firmware** for OTA updates. Select the device
name in the navbar to return to Setup. On mobile, tap the menu icon
beside the name to expand or collapse the navigation links.
