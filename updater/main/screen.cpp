#include "screen.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

#include <driver/i2c_master.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <esp_lcd_io_spi.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

using namespace std::chrono_literals;

namespace {

const char *TAG = "screen";

// the boxes' wiring (espp's EspBox): the same panel and SPI pins on both,
// the backlight and the panel's reset level differ
constexpr auto kSpiHost = SPI2_HOST;
constexpr gpio_num_t kSclk = GPIO_NUM_7, kMosi = GPIO_NUM_6, kCs = GPIO_NUM_5, kDc = GPIO_NUM_4;
constexpr gpio_num_t kReset = GPIO_NUM_48;
constexpr gpio_num_t kI2cSda = GPIO_NUM_8, kI2cScl = GPIO_NUM_18;
constexpr int kPixelClockHz = 40 * 1000 * 1000;

// the emulator's colors (emu-ui's theme), 0xRRGGBB
constexpr uint32_t kBackground = 0x101418;
constexpr uint32_t kText = 0xF2F4F7;
constexpr uint32_t kTextDim = 0x9AA3B0;
constexpr uint32_t kDanger = 0xE5484D;
constexpr uint32_t kBarTrack = 0x2A313B;
constexpr uint32_t kBarFill = 0x4C9AFF;

// the layout (320 x 240)
constexpr int kTitleBaseline = 68;
constexpr int kStatusBaseline = 98, kStatusLines = 2;
constexpr int kBarY = 128, kBarH = 10, kBarX = 40, kBarW = 240;
constexpr int kDetailBaseline = 166, kDetailLines = 3;

// RGB565 as the panel takes it (big-endian)
uint16_t panel_color(uint32_t rgb) {
  const uint16_t c = ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F);
  return static_cast<uint16_t>((c >> 8) | (c << 8));
}

uint32_t blend(uint32_t bg, uint32_t fg, int alpha15) {
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    const int b = (bg >> shift) & 0xFF, f = (fg >> shift) & 0xFF;
    out |= static_cast<uint32_t>(b + (f - b) * alpha15 / 15) << shift;
  }
  return out;
}

SemaphoreHandle_t s_done; // a strip's transfer ended

bool IRAM_ATTR on_color_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(s_done, &woken);
  return woken == pdTRUE;
}

enum class Box { UNKNOWN, BOX, BOX3 };

// which box: the BOX-3's touch controller is a GT911, the BOX's a TT21100
// (on the internal I2C bus), as espp's EspBox tells them apart
Box detect_box() {
  i2c_master_bus_config_t cfg = {};
  cfg.i2c_port = I2C_NUM_0;
  cfg.sda_io_num = kI2cSda;
  cfg.scl_io_num = kI2cScl;
  cfg.clk_source = I2C_CLK_SRC_DEFAULT;
  cfg.glitch_ignore_cnt = 7;
  cfg.flags.enable_internal_pullup = true;
  i2c_master_bus_handle_t bus = nullptr;
  if (i2c_new_master_bus(&cfg, &bus) != ESP_OK) return Box::UNKNOWN;
  Box box = Box::UNKNOWN;
  if (i2c_master_probe(bus, 0x5D, 50) == ESP_OK || i2c_master_probe(bus, 0x14, 50) == ESP_OK) {
    box = Box::BOX3;
  } else if (i2c_master_probe(bus, 0x24, 50) == ESP_OK) {
    box = Box::BOX;
  }
  i2c_del_master_bus(bus);
  return box;
}

} // namespace

bool Screen::init() {
  const Box box = detect_box();
  if (box == Box::UNKNOWN) {
    ESP_LOGW(TAG, "not a known box (no GT911 / TT21100 touch controller): no screen");
    return false;
  }
  ESP_LOGI(TAG, "%s", box == Box::BOX3 ? "ESP32-S3-BOX-3" : "ESP32-S3-BOX");
  backlight_ = box == Box::BOX3 ? GPIO_NUM_47 : GPIO_NUM_45;
  const int reset_level = box == Box::BOX3 ? 1 : 0;

  // dark until the first picture is in
  gpio_config_t out = {};
  out.pin_bit_mask = (1ULL << backlight_) | (1ULL << kReset);
  out.mode = GPIO_MODE_OUTPUT;
  gpio_config(&out);
  gpio_set_level(backlight_, 0);

  s_done = xSemaphoreCreateBinary();
  strip_ = static_cast<uint16_t *>(heap_caps_malloc(kWidth * kStripRows * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  spi_bus_config_t bus = {};
  bus.mosi_io_num = kMosi;
  bus.miso_io_num = GPIO_NUM_NC;
  bus.sclk_io_num = kSclk;
  bus.quadwp_io_num = GPIO_NUM_NC;
  bus.quadhd_io_num = GPIO_NUM_NC;
  bus.max_transfer_sz = kWidth * kStripRows * 2 + 16;
  esp_lcd_panel_io_spi_config_t io = {};
  io.cs_gpio_num = kCs;
  io.dc_gpio_num = kDc;
  io.spi_mode = 0;
  io.pclk_hz = kPixelClockHz;
  io.trans_queue_depth = 4;
  io.on_color_trans_done = on_color_done;
  io.lcd_cmd_bits = 8;
  io.lcd_param_bits = 8;
  if (!s_done || !strip_ || spi_bus_initialize(kSpiHost, &bus, SPI_DMA_CH_AUTO) != ESP_OK ||
      esp_lcd_new_panel_io_spi(static_cast<esp_lcd_spi_bus_handle_t>(kSpiHost), &io, &io_) != ESP_OK) {
    ESP_LOGE(TAG, "the panel's SPI bus could not be set up: no screen");
    return false;
  }

  // reset, then espp's St7789 setup as EspBox configures it (landscape,
  // mirrored in x and y, BGR, colors not inverted)
  gpio_set_level(kReset, reset_level);
  std::this_thread::sleep_for(100ms);
  gpio_set_level(kReset, !reset_level);
  std::this_thread::sleep_for(100ms);
  command(0xCF, {0x00, 0x83, 0x30});
  command(0xED, {0x64, 0x03, 0x12, 0x81});
  command(0xE8, {0x85, 0x01, 0x79});
  command(0xCB, {0x39, 0x2C, 0x00, 0x34, 0x02});
  command(0xF7, {0x20});
  command(0xEA, {0x00, 0x00});
  command(0xC0, {0x26});
  command(0xC1, {0x11});
  command(0xC5, {0x35, 0x3E});
  command(0xC7, {0xBE});
  command(0x36, {0xC8}); // MADCTL: MY | MX | BGR
  command(0x3A, {0x55}); // 16 bits per pixel
  command(0x20);         // INVOFF
  command(0xB1, {0x00, 0x1B});
  command(0xF2, {0x08});
  command(0x26, {0x01});
  command(0xB7, {0x07});
  command(0xB6, {0x0A, 0x82, 0x27, 0x00});
  command(0x11, {0x00}); // SLPOUT
  std::this_thread::sleep_for(100ms);
  command(0x29, {0x00}); // DISPON
  std::this_thread::sleep_for(100ms);
  ready_ = true;
  return true;
}

void Screen::command(uint8_t cmd, std::initializer_list<uint8_t> params) {
  esp_lcd_panel_io_tx_param(io_, cmd, params.size() ? params.begin() : nullptr, params.size());
}

void Screen::show(const View &view) {
  if (!ready_) return;
  std::lock_guard<std::mutex> lk(mutex_);
  view_ = view;
  layout();
  draw_rows(0, kHeight);
  if (!lit_) {
    gpio_set_level(backlight_, 1);
    lit_ = true;
  }
}

void Screen::progress(int percent, const std::string &status) {
  if (!ready_) return;
  std::lock_guard<std::mutex> lk(mutex_);
  view_.percent = percent;
  view_.status = status;
  layout();
  draw_rows(status_y0_, status_y1_);
}

void Screen::layout() {
  lines_.clear();
  const uint32_t title_color = view_.failed ? kDanger : kText;
  lines_.push_back({&montserrat_20, title_color, kTitleBaseline, view_.title});
  const auto status = wrap(montserrat_14, view_.status, kStatusLines);
  for (size_t i = 0; i < status.size(); i++) {
    lines_.push_back({&montserrat_14, kText, kStatusBaseline + int(i) * montserrat_14.line_height, status[i]});
  }
  const auto detail = wrap(montserrat_14, view_.detail, kDetailLines);
  for (size_t i = 0; i < detail.size(); i++) {
    lines_.push_back({&montserrat_14, kTextDim, kDetailBaseline + int(i) * montserrat_14.line_height, detail[i]});
  }
  // (the status lines' tops down to the bar's bottom)
  status_y0_ = kStatusBaseline - (montserrat_14.line_height - montserrat_14.base_line);
  status_y1_ = kBarY + kBarH;
}

int Screen::text_width(const UpdaterFont &font, const std::string &text) {
  int w = 0;
  for (unsigned char c : text) {
    if (c < 0x20 || c > 0x7E) c = '?';
    w += font.glyphs[c - 0x20].adv_w;
  }
  return (w + 8) >> 4;
}

std::vector<std::string> Screen::wrap(const UpdaterFont &font, const std::string &text, size_t max_lines) {
  std::vector<std::string> lines;
  std::string line, word;
  auto flush_word = [&] {
    if (word.empty()) return;
    const std::string joined = line.empty() ? word : line + " " + word;
    if (!line.empty() && text_width(font, joined) > kMaxWidth) {
      lines.push_back(line);
      line = word;
    } else {
      line = joined;
    }
    word.clear();
  };
  for (char c : text) {
    if (c == ' ' || c == '\n') {
      flush_word();
      if (c == '\n' && !line.empty()) {
        lines.push_back(line);
        line.clear();
      }
    } else {
      word += c;
    }
  }
  flush_word();
  if (!line.empty()) lines.push_back(line);
  if (lines.size() > max_lines) {
    lines.resize(max_lines);
    lines.back() += "...";
  }
  return lines;
}

void Screen::draw_rows(int y0, int y1) {
  for (int y = y0; y < y1; y += kStripRows) {
    const int rows = std::min(kStripRows, y1 - y);
    render_strip(strip_, y, rows);
    send_strip(strip_, y, rows);
  }
}

void Screen::render_strip(uint16_t *buf, int y0, int rows) const {
  std::fill(buf, buf + kWidth * rows, panel_color(kBackground));
  // the bar, its ends rounded off
  if (view_.percent >= 0) {
    const uint16_t track = panel_color(kBarTrack), fill = panel_color(kBarFill), bg = panel_color(kBackground);
    const int filled = kBarW * std::clamp(view_.percent, 0, 100) / 100;
    for (int y = std::max(y0, kBarY); y < std::min(y0 + rows, kBarY + kBarH); y++) {
      const int r = y - kBarY;
      const int inset = (r == 0 || r == kBarH - 1) ? 2 : (r == 1 || r == kBarH - 2) ? 1 : 0;
      uint16_t *row = buf + (y - y0) * kWidth;
      for (int x = 0; x < kBarW; x++) {
        row[kBarX + x] = (x < inset || x >= kBarW - inset) ? bg : x < filled ? fill : track;
      }
    }
  }
  // the text, centered
  for (const auto &line : lines_) {
    const UpdaterFont &font = *line.font;
    if (line.baseline + font.base_line <= y0 || line.baseline - font.line_height >= y0 + rows) continue;
    uint16_t palette[16];
    for (int a = 0; a < 16; a++) palette[a] = panel_color(blend(kBackground, line.color, a));
    int pen = ((kWidth - text_width(font, line.text)) / 2) << 4;
    for (unsigned char c : line.text) {
      if (c < 0x20 || c > 0x7E) c = '?';
      const UpdaterGlyph &g = font.glyphs[c - 0x20];
      const int gx = (pen >> 4) + g.ofs_x;
      const int top = line.baseline - g.ofs_y - g.box_h;
      for (int r = 0; r < g.box_h; r++) {
        const int y = top + r;
        if (y < y0 || y >= y0 + rows) continue;
        uint16_t *row = buf + (y - y0) * kWidth;
        for (int col = 0; col < g.box_w; col++) {
          const int x = gx + col;
          if (x < 0 || x >= kWidth) continue;
          const int i = r * g.box_w + col;
          const uint8_t byte = font.bitmap[g.bitmap_index + i / 2];
          const int alpha = (i & 1) ? (byte & 0x0F) : (byte >> 4);
          if (alpha) row[x] = palette[alpha];
        }
      }
      pen += g.adv_w;
    }
  }
}

void Screen::send_strip(const uint16_t *buf, int y0, int rows) {
  const int y1 = y0 + rows - 1;
  command(0x2A, {0, 0, (kWidth - 1) >> 8, (kWidth - 1) & 0xFF});              // CASET
  command(0x2B, {uint8_t(y0 >> 8), uint8_t(y0 & 0xFF), uint8_t(y1 >> 8), uint8_t(y1 & 0xFF)}); // RASET
  xSemaphoreTake(s_done, 0); // (none pending)
  esp_lcd_panel_io_tx_color(io_, 0x2C, buf, kWidth * rows * 2); // RAMWR
  // (the strip is drawn into again next: wait for this transfer)
  xSemaphoreTake(s_done, pdMS_TO_TICKS(500));
}
