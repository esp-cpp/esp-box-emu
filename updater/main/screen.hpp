#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <driver/gpio.h>
#include <esp_lcd_panel_io.h>

#include "updater_fonts.h"

/// The box's display from the updater, which has no LVGL: what the update is
/// doing, drawn straight to the ST7789 over SPI (the emulator's panel setup,
/// espp's EspBox / St7789), in the emulator's colors and font (Montserrat).
///
/// The backlight does not stay on across the restart into the updater (its
/// pin goes back to an input at the reset), and the panel may keep the
/// emulator's last picture, so the screen is drawn first and lit after.
///
/// Drawing and the flash writes take turns (lock()): a flash write turns the
/// cache off, and the SPI driver's interrupt must not end a transfer then.
/// Every draw waits for its transfers before it lets go of the lock.
class Screen {
public:
  struct View {
    std::string title{};
    std::string status{}; ///< (wraps to two lines)
    std::string detail{}; ///< (wraps to three lines)
    int percent{-1};    ///< the bar; -1: none
    bool failed{false}; ///< the title in red
  };

  /// Find the box (BOX-3 or BOX, by its touch controller) and set up its
  /// panel; false (and nothing is drawn) on anything else.
  bool init();
  /// The whole screen (lit after the first one).
  void show(const View &view);
  /// The status line and the bar only.
  void progress(int percent, const std::string &status);
  /// Whether the screen shows a failure.
  bool failed() {
    std::lock_guard<std::mutex> lk(mutex_);
    return view_.failed;
  }
  /// Held while the flash is written: no drawing meanwhile.
  std::mutex &lock() { return mutex_; }

protected:
  static constexpr int kWidth = 320, kHeight = 240;
  static constexpr int kStripRows = 20;
  static constexpr int kMaxWidth = kWidth - 24; ///< text wraps here

  struct Line {
    const UpdaterFont *font;
    uint32_t color;
    int baseline;
    std::string text;
  };

  void layout();
  void draw_rows(int y0, int y1);
  void render_strip(uint16_t *buf, int y0, int rows) const;
  void send_strip(const uint16_t *buf, int y0, int rows);
  void command(uint8_t cmd, std::initializer_list<uint8_t> params = {});
  static int text_width(const UpdaterFont &font, const std::string &text);
  static std::vector<std::string> wrap(const UpdaterFont &font, const std::string &text, size_t max_lines);

  std::mutex mutex_;
  bool ready_{false};
  bool lit_{false};
  gpio_num_t backlight_{GPIO_NUM_NC};
  esp_lcd_panel_io_handle_t io_{nullptr};
  uint16_t *strip_{nullptr}; ///< DMA-capable, kWidth x kStripRows, big-endian RGB565
  View view_;
  std::vector<Line> lines_;
  int status_y0_{0}, status_y1_{0}; ///< the band progress() redraws
  int bar_y_{0};
};
