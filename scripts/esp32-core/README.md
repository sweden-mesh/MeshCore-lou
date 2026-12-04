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

- `fetch-core.sh <work dir>`: the libraries as they were built once, fetched from a pre-release of
  sweden-mesh/MeshCore-lou (`esp32-core-2.0.17-pm1`, 91 MB), checked against the checksum in the
  script, and packaged. This is what a release build and CI use; `build-core.sh` is how that file
  was made and how the next one is.

What `build-core.sh` needs on the machine: git, curl, jq, and a Python 3.8 to 3.11 with virtualenv
that is not itself a virtual environment (the script's comment says how with uv). cmake, ninja and
the compilers are ESP-IDF's own. On two cores a chip takes 8 to 12 minutes once ESP-IDF is there.

The first build (2026-12-04): against the stock libraries the configuration differs by the six
lines, by what those switch on by themselves (`CONFIG_PM_SLP_DISABLE_GPIO` on the C3,
`CONFIG_PM_UPDATE_CCOMPARE_HLI_WORKAROUND` on the classic ESP32, the Bluetooth sleep mode on S3 and
C3), and by `CONFIG_ESP_SECURE_CERT_DS_PERIPHERAL`, which the stock S3 and C3 have and ours do not
(a component of the builder that has moved on; nothing in MeshCore uses it). The same library files
come out. A companion built against it holds `esp_pm_impl_switch_mode` and `vApplicationSleep`,
which the stock build does not.

Building an image against it needs no change to `platformio.ini`:

    PLATFORMIO_PACKAGES_DIR=<work dir>/packages pio run -e heltec_v4_companion_radio_ble
    LOU_ESP32_CORE=<work dir>/packages scripts/build-matrix.sh -k companion   # ESP32 companions only

Only ESP32 companion images use it. Repeater images, and every board that is not an ESP32, are
built with the stock packages as before.
