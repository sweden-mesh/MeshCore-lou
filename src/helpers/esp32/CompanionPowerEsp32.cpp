#ifdef LOU_COMPANION
#include "CompanionPowerEsp32.h"
#include "esp_pm.h"
#include "esp_err.h"
#include "esp_sleep.h"
#include "driver/uart.h"
#if defined(BLE_PIN_CODE) && !CONFIG_IDF_TARGET_ESP32C6
  #include "esp_bt.h"
#endif

// Boards whose USB is the chip's own (Heltec V4, Xiao S3/C3...): Serial knows whether a PC is there.
#if ARDUINO_USB_CDC_ON_BOOT == 1 && ARDUINO_USB_MODE == 1
  #define POWER_HW_USB_CDC 1
#else
  #define POWER_HW_USB_CDC 0
#endif
#define POWER_USB_UNPLUG_MS 5000

bool CompanionPowerEsp32::usbHost() {
#if POWER_HW_USB_CDC
  if (Serial.isPlugged()) { _usb_seen = millis(); _usb_ever = true; }
  return _usb_ever && millis() - _usb_seen < POWER_USB_UNPLUG_MS;
#else
  return false;   // a UART bridge cannot tell
#endif
}

// While held, the idle task never enters automatic light sleep, which would cut the USB link.
void CompanionPowerEsp32::holdLightSleepOff(bool hold) {
  if (_usb_lock == nullptr) {
    esp_pm_lock_handle_t lock = NULL;
    if (esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb_no_ls", &lock) != ESP_OK) return;
    _usb_lock = lock;
  }
  if (hold && !_usb_lock_held) { esp_pm_lock_acquire((esp_pm_lock_handle_t)_usb_lock); _usb_lock_held = true; }
  if (!hold && _usb_lock_held) { esp_pm_lock_release((esp_pm_lock_handle_t)_usb_lock); _usb_lock_held = false; }
}

void CompanionPowerEsp32::apply(const PowerEsp32Plan& plan) {
#if defined(BLE_PIN_CODE) && !CONFIG_IDF_TARGET_ESP32C6
  if (plan.bt_modem_sleep != _applied.bt_modem_sleep) {
    if (plan.bt_modem_sleep) esp_bt_sleep_enable(); else esp_bt_sleep_disable();
  }
#endif
  if (plan.max_mhz != _applied.max_mhz || plan.min_mhz != _applied.min_mhz || plan.light_sleep != _applied.light_sleep) {
#if CONFIG_IDF_TARGET_ESP32C3
    esp_pm_config_esp32c3_t config;
#elif CONFIG_IDF_TARGET_ESP32S3
    esp_pm_config_esp32s3_t config;
#elif CONFIG_IDF_TARGET_ESP32S2
    esp_pm_config_esp32s2_t config;
#elif CONFIG_IDF_TARGET_ESP32
    esp_pm_config_esp32_t config;
#else
    esp_pm_config_t config;
#endif
    config.max_freq_mhz = plan.max_mhz;
    config.min_freq_mhz = plan.min_mhz;
    config.light_sleep_enable = plan.light_sleep;
    if (esp_pm_configure(&config) != ESP_OK) _supported = false;
  }
  // A board with a USB bridge: its serial port is UART 0, and a byte on it must wake the chip.
  if (plan.uart_wakeup != _applied.uart_wakeup) {
    if (plan.uart_wakeup) {
      uart_set_wakeup_threshold(UART_NUM_0, 3);
      esp_sleep_enable_uart_wakeup(UART_NUM_0);
    } else {
      esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_UART);
    }
  }
  _applied = plan;
}

void CompanionPowerEsp32::loop(uint16_t stored, bool wifi_active, bool repeating, bool gps_fixing, bool nobody, bool nothing_waiting) {
  if (!_started) {
    _started = true;
    _base_mhz = (uint16_t)getCpuFrequencyMhz();
    _applied = powerEsp32Plan(0, POWER_HW_USB_CDC, _base_mhz);   // what the board runs as, untouched
  }
  PowerConditions now = { wifi_active, repeating, usbHost(), gps_fixing };
  _in_force = powerInForce(stored, POWER_FAMILY_ESP32, now);
#ifndef P_LORA_DIO_1
  // No known IRQ line to look at after a sleep: a packet's edge could be lost. No light sleep.
  _in_force &= (uint16_t)~(POWER_SW_LIGHT | POWER_SW_IDLE);
#endif
  _idle_now = nobody && (_in_force & POWER_SW_IDLE) != 0;
  if (!_supported) return;
  PowerEsp32Plan plan = powerEsp32Plan(_in_force, POWER_HW_USB_CDC, _base_mhz, nobody);
  if (!powerEsp32PlanSame(plan, _applied)) apply(plan);
  if (_applied.light_sleep || _usb_lock_held) holdLightSleepOff(now.usb_host);
  // Scaling and light sleep happen in the idle task, which runs only while this one blocks.
  if (_supported && plan.yield_when_idle && nothing_waiting) vTaskDelay(pdMS_TO_TICKS(plan.rest_ms));
}
#endif
