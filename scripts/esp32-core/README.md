# lou's ESP32 core: the Arduino core's libraries with power management on

The ESP32 Arduino core comes with its ESP-IDF libraries prebuilt, and the stock ones
(`framework-arduinoespressif32` 3.20017: Arduino-ESP32 2.0.17 on ESP-IDF v4.4.7) are built with
`CONFIG_PM_ENABLE` off. On them `esp_pm_configure()` is refused, so the companion's `cpu` and
`light` power switches (docs/companion-power.md) cannot do anything. The owner's ruling of
2026-12-04: build our own, rather than take another project's prebuilt archive.

- `defconfig.lou_pm`: everything that differs from the stock configuration, six lines.
- `build-core.sh <work dir> <target>...`: Espressif's own `esp32-arduino-lib-builder` at a pinned
  commit, ESP-IDF and every component at the commits the stock core was built from, plus the six
  lines. Long: an hour or more a target on two cores, about 10 GB of work directory.
- `package-core.sh <work dir>`: a PlatformIO packages directory with the stock packages linked and
  the framework copied with the new libraries in it.

Building an image against it needs no change to `platformio.ini`:

    PLATFORMIO_PACKAGES_DIR=<work dir>/packages pio run -e heltec_v4_companion_radio_ble

Only ESP32 companion images use it. Repeater images, and every board that is not an ESP32, are
built with the stock packages as before.
