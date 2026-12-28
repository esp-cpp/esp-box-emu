#pragma once

#include <cstdint>

#include <esp_system.h>
#include <hal/rwdt_ll.h>
#include <hal/wdt_hal.h>
#include <soc/rtc.h>

/// The chip's always-on (RTC) watchdog around the two moments nothing else
/// watches: a restart that does not come to its end, and a start that does not
/// come up (a card or an I2C device the last run left in the middle of
/// something). It counts on through both and then resets the chip, which starts
/// over; a new firmware that hangs at its first start is so rolled back by the
/// bootloader. (As tab5-emu's.)
///
/// It must never become a loop. So a start is only watched if the last reset
/// was not by a watchdog itself: a hang gets one try more, and the start after
/// that takes as long as it takes, or stands still with its log. And what is
/// watched is the lack of progress, not the time a start takes: each stage, and
/// every few games read from the card, begins the time anew.
///
/// While the emulator runs it is off: there the interrupt watchdog
/// (CONFIG_ESP_INT_WDT) restarts a CPU that is stuck for good.
namespace boot_guard {

inline constexpr uint32_t kStageMs = 60000;
inline bool s_watched = false;

/// Reset the chip in `ms`, unless this or disarm() is called before
inline void arm(uint32_t ms) {
  wdt_hal_context_t rwdt = RWDT_HAL_CONTEXT_DEFAULT();
  wdt_hal_init(&rwdt, WDT_RWDT, 0, false);
  const auto ticks = static_cast<uint32_t>(static_cast<uint64_t>(ms) * rtc_clk_slow_freq_get_hz() / 1000);
  wdt_hal_write_protect_disable(&rwdt);
  wdt_hal_config_stage(&rwdt, WDT_STAGE0, ticks, WDT_STAGE_ACTION_RESET_RTC);
  wdt_hal_enable(&rwdt);
  wdt_hal_write_protect_enable(&rwdt);
}

inline void disarm() {
  wdt_hal_context_t rwdt = RWDT_HAL_CONTEXT_DEFAULT();
  wdt_hal_write_protect_disable(&rwdt);
  wdt_hal_disable(&rwdt);
  wdt_hal_write_protect_enable(&rwdt);
}

/// First thing in app_main
inline void begin() {
  s_watched = esp_reset_reason() != ESP_RST_WDT;
  if (s_watched) {
    arm(kStageMs);
  }
}

/// The start goes on: `ms` for what comes next
inline void progress(uint32_t ms = kStageMs) {
  if (s_watched) {
    arm(ms);
  }
}

/// Up and running: no reset any more; from here on each restart is watched
/// (the handlers run last registered first: after this one's, 10 s are left)
inline esp_err_t started() {
  s_watched = false;
  disarm();
  return esp_register_shutdown_handler([] { arm(10000); });
}

} // namespace boot_guard
