#include "box-emu.hpp"

#include <hal/usb_serial_jtag_ll.h>
#include <soc/rtc_cntl_struct.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>
#include <esp_cpu.h>
#include <soc/spi_struct.h>

BoxEmu::BoxEmu() : espp::BaseComponent("BoxEmu") {
  detect();
}

BoxEmu::Version BoxEmu::version() const {
  return version_;
}

void BoxEmu::detect() {
  bool version0_found = external_i2c_.probe_device(version0::input_address);
  bool version1_found = external_i2c_.probe_device(version1::input_address);
  if (version1_found) {
    // Version 1
    version_ = BoxEmu::Version::V1;
  } else if (version0_found) {
    // Version 0
    version_ = BoxEmu::Version::V0;
  } else {
    logger_.warn("No box-emu hardware detected");
    logger_.warn("\tProbed for MCP23x17 (version0) at 0x{:02x}", version0::input_address);
    logger_.warn("\tProbed for AW9523 (version1) at 0x{:02x}", version1::input_address);
    // No box detected
    version_ = BoxEmu::Version::UNKNOWN;
    return;
  }
  logger_.info("version {}", version_);
}

espp::I2c &BoxEmu::internal_i2c() {
  return Bsp::get().internal_i2c();
}

espp::I2c &BoxEmu::external_i2c() {
  return external_i2c_;
}

bool BoxEmu::initialize_box() {
  logger_.info("Initializing underlying BSP");
  auto &box = Bsp::get();
  // initialize the sound
  // The I2S feed task does almost no work (hand one block to the DMA) but it
  // must never be starved: it shares core 1 with the emulators' sound and
  // video tasks (priority 20), and at the BSP's default priority 19 it only
  // ran in the gaps between frames -- when core 1 was saturated (Sonic 3's
  // special stages) the DMA underran and the audio queue overflowed, dropping
  // ~7% of the audio. Above both emulator tasks it always runs promptly.
  if (!box.initialize_sound(48000, {.name = "audio", .stack_size_bytes = 4096, .priority = 21, .core_id = 1})) {
    logger_.error("Failed to initialize sound!");
    return false;
  }
  // initialize the LCD
  if (!box.initialize_lcd()) {
    logger_.error("Failed to initialize LCD!");
    return false;
  }
  {
    // Report the clock the LCD SPI device actually got. The SPI master can only
    // divide its 80MHz source by integers (80, 40, 26.7, ...), so a request like
    // 60MHz silently becomes 40MHz -- and that wire rate is the display's frame
    // rate ceiling (320x240x16bpp = 30.7ms at 40MHz).
    // (The device's clock register is only loaded on the first transaction, so
    // this is read after the panel init sequence has run.)
    const uint32_t pre = GPSPI2.clock.clkdiv_pre;
    const uint32_t n = GPSPI2.clock.clkcnt_n;
    const uint32_t equ = GPSPI2.clock.clk_equ_sysclk;
    const uint32_t src_hz = 80 * 1000 * 1000;
    const uint32_t spi_hz = equ ? src_hz : src_hz / ((pre + 1) * (n + 1));
    fmt::print("[display] lcd spi clock: {} Hz (pre={} n={} equ_sysclk={})\n", spi_hz, pre, n, equ);
  }
  static constexpr size_t pixel_buffer_size = Bsp::lcd_width() * num_rows_in_framebuffer;
  // initialize the LVGL display for the esp-box
  if (!box.initialize_display(pixel_buffer_size)) {
    logger_.error("Failed to initialize display!");
    return false;
  }
  // initialize the touchpad
  if (!box.initialize_touch()) {
    logger_.error("Failed to initialize touchpad!");
    return false;
  }

  // initialize the mute button to broadcast the mute state
  logger_.info("Initializing mute button");
  mute_button_ = std::make_shared<espp::Button>(espp::Button::Config{
      .name = "mute button",
      .interrupt_config =
          {
              .gpio_num = Bsp::get_mute_pin(),
              .callback =
                  [](const espp::Interrupt::Event &event) {
                    Bsp::get().mute(event.active);
                    // simply publish that the mute button was presssed
                    espp::EventManager::get().publish(mute_button_topic, {});
                  },
              .active_level = espp::Interrupt::ActiveLevel::LOW,
              .interrupt_type = espp::Interrupt::Type::ANY_EDGE,
              .pullup_enabled = true,
              .pulldown_enabled = false,
          },
      .task_config =
          {
              .name = "mute button task",
              .stack_size_bytes = 4 * 1024,
              .priority = 5,
          },
      .log_level = espp::Logger::Verbosity::WARN,
  });

  // update the mute state (since it's a flip-flop and may have been set if we
  // restarted without power loss)
  Bsp::get().mute(mute_button_->is_pressed());
  return true;
}

/////////////////////////////////////////////////////////////////////////////
// uSD Card
/////////////////////////////////////////////////////////////////////////////

bool BoxEmu::initialize_sdcard() {
  if (sdcard_) {
    logger_.error("SD card already initialized!");
    return false;
  }

  logger_.info("Initializing SD card");

  // Native SD (SDMMC) mode on the same lines older firmware drove in SPI
  // mode: CLK=SCK, CMD=MOSI, DAT0=MISO, DAT3=CS. The ESP32-S3 routes the
  // SDMMC host through the GPIO matrix, so it runs on these pins and roughly
  // triples throughput versus the 20MHz SPI ceiling. DAT3/DAT1/DAT2 are held
  // high by on-board pullups (DAT3 high also keeps the card out of SPI mode).
  espp::SdCard::SdmmcConfig sdmmc;
  sdmmc.bus_width = sdcard_bus_width;
  sdmmc.clk = sdcard_clk;
  sdmmc.cmd = sdcard_cmd;
  sdmmc.d0 = sdcard_d0;
  if constexpr (sdcard_bus_width == 4) {
    sdmmc.d1 = sdcard_d1;
    sdmmc.d2 = sdcard_d2;
    sdmmc.d3 = sdcard_d3;
  }
  sdmmc.frequency_khz = SDMMC_FREQ_HIGHSPEED;

  espp::SdCard::Config config;
  config.interface = sdmmc;
  config.mount_point = mount_point;
  config.mount_on_initialize = true;
  config.format_if_mount_failed = false;
  // Dark Forces (TFE) keeps its GOB and LFD archives open while running; allow enough handles.
  config.max_files = sdcard_max_files;
  config.allocation_unit_size = 2 * 1024;
  config.log_level = espp::Logger::Verbosity::INFO;

  auto sdcard = std::make_unique<espp::SdCard>(config);
  std::error_code ec;
  if (!sdcard->initialize(ec)) {
    logger_.error("Failed to initialize / mount the SD card: {}. "
                  "Make sure a FAT formatted card is inserted.", ec.message());
    return false;
  }
  sdcard_ = std::move(sdcard);

  logger_.info("Filesystem mounted");

  // Card has been initialized, print its properties
  sdcard_->print_info(stdout);

  return true;
}

sdmmc_card_t *BoxEmu::sdcard() const {
  return sdcard_ ? sdcard_->card() : nullptr;
}

espp::SdCard *BoxEmu::sdcard_component() const {
  return sdcard_.get();
}

/////////////////////////////////////////////////////////////////////////////
// Memory
/////////////////////////////////////////////////////////////////////////////

static constexpr size_t memory_size = 4*1024*1024;

size_t BoxEmu::romdata_size() { return memory_size; }

extern "C" uint8_t *osd_getromdata() {
  auto &emu = BoxEmu::get();
  return emu.romdata();
}

bool BoxEmu::initialize_memory() {
  if (romdata_) {
    logger_.error("ROM already initialized!");
    return false;
  }

  logger_.info("Initializing memory (romdata)");
  // allocate memory for the ROM and make sure it's on the SPIRAM. At a full MB:
  // a core may keep its game's memory there (Metal Gear Solid), and its save
  // states only load with that where it was, whatever this firmware's own size.
  // And the room that leaves before it is the one that small blocks get first:
  // those that stay after a game don't cut up the large one after it
  static constexpr size_t alignment = 1024 * 1024;
  romdata_ = (uint8_t*)heap_caps_aligned_alloc(alignment, memory_size, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
  if (romdata_ == nullptr) {
    romdata_ = (uint8_t*)heap_caps_malloc(memory_size, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
  }
  if (romdata_ == nullptr) {
    logger_.error("Couldn't allocate memory for ROM!");
    return false;
  }

  return true;
}

void BoxEmu::deinitialize_memory() {
  if (romdata_) {
    logger_.info("Deinitializing memory (romdata)");
    free(romdata_);
    romdata_ = nullptr;
  }
}

size_t BoxEmu::copy_file_to_romdata(const std::string& filename) {
  // load the file data and iteratively copy it over
  std::ifstream romfile(filename, std::ios::binary | std::ios::ate); //open file at end
  if (!romfile.is_open()) {
    logger_.error("ROM file does not exist");
    return 0;
  }
  size_t filesize = romfile.tellg(); // get size from current file pointer location;
  if (!romdata_ || filesize > memory_size) {
    logger_.error("{} ({} bytes) does not fit the {} bytes for game files", filename, filesize, memory_size);
    return 0;
  }
  romfile.seekg(0, std::ios::beg); //reset file pointer to beginning;
  romfile.read((char*)(romdata_), filesize);
  romfile.close();

  return filesize;
}

uint8_t *BoxEmu::romdata() const {
  return romdata_;
}

/////////////////////////////////////////////////////////////////////////////
// Gamepad
/////////////////////////////////////////////////////////////////////////////

bool BoxEmu::initialize_gamepad() {
  logger_.info("Initializing gamepad");
  if (version_ == BoxEmu::Version::V0) {
    auto raw_input = new version0::InputType(
                                             std::make_shared<version0::InputDriver>(version0::InputDriver::Config{
                                                 .device_address = version0::input_address,
                                                 .port_0_direction_mask = version0::PORT_0_DIRECTION_MASK,
                                                 .port_0_interrupt_mask = version0::PORT_0_INTERRUPT_MASK,
                                                 .port_1_direction_mask = version0::PORT_1_DIRECTION_MASK,
                                                 .port_1_interrupt_mask = version0::PORT_1_INTERRUPT_MASK,
                                                 .write = std::bind(&espp::I2c::write, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3),
                                                 .read_register = std::bind(&espp::I2c::read_at_register, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4),
                                                 .log_level = espp::Logger::Verbosity::WARN
                                               })
                                             );
    input_.reset(raw_input);
  } else if (version_ == BoxEmu::Version::V1) {
    auto raw_input = new version1::InputType(
                                             std::make_shared<version1::InputDriver>(version1::InputDriver::Config{
                                                 .device_address = version1::input_address,
                                                 .port_0_direction_mask = version1::PORT_0_DIRECTION_MASK,
                                                 .port_0_interrupt_mask = version1::PORT_0_INTERRUPT_MASK,
                                                 .port_1_direction_mask = version1::PORT_1_DIRECTION_MASK,
                                                 .port_1_interrupt_mask = version1::PORT_1_INTERRUPT_MASK,
                                                 .write = std::bind(&espp::I2c::write, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3),
                                                 .write_then_read = std::bind(&espp::I2c::write_read, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4, std::placeholders::_5),
                                                 .log_level = espp::Logger::Verbosity::WARN
                                               })
                                             );
    input_.reset(raw_input);
  } else {
    return false;
  }

  // now initialize the keypad driver
  keypad_ = std::make_shared<espp::KeypadInput>(espp::KeypadInput::Config{
      .read = std::bind(&BoxEmu::keypad_read, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4, std::placeholders::_5, std::placeholders::_6),
      .log_level = espp::Logger::Verbosity::WARN
    });

  // the USB link's test control's finger (emulink tap / touch / drag)
  remote_pointer_indev_ = lv_indev_create();
  if (remote_pointer_indev_) {
    lv_indev_set_type(remote_pointer_indev_, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(remote_pointer_indev_, &BoxEmu::remote_pointer_read);
    lv_indev_set_user_data(remote_pointer_indev_, this);
  }

  // now initialize the input timer
  input_timer_ = std::make_shared<espp::HighResolutionTimer>(espp::HighResolutionTimer::Config{
      .name = "Input timer",
      .callback = [this]() {
        update_gamepad_state();
      }});
  uint64_t period_us = 30 * 1000;
  input_timer_->periodic(period_us);

  return true;
}

GamepadState BoxEmu::gamepad_state() {
  std::lock_guard<std::recursive_mutex> lock(gamepad_state_mutex_);
  GamepadState state = gamepad_state_;
  // buttons held by the USB link's test control (scripted input)
  state.buttons |= remote_buttons_;
  return state;
}

void BoxEmu::set_remote_buttons(uint16_t buttons) {
  std::lock_guard<std::recursive_mutex> lock(gamepad_state_mutex_);
  gamepad_press_latch_ |= (uint16_t)(buttons & ~remote_buttons_);
  remote_buttons_ = buttons;
}

void BoxEmu::set_remote_touch(uint8_t fingers, uint16_t x, uint16_t y) {
  std::lock_guard<std::mutex> lock(remote_touch_mutex_);
  remote_touch_ = {fingers, std::min<int>(x, lcd_width() - 1), std::min<int>(y, lcd_height() - 1)};
}

BoxEmu::TouchPoint BoxEmu::touch_pointer(bool) const {
  {
    std::lock_guard<std::mutex> lock(remote_touch_mutex_);
    if (remote_touch_.fingers > 0) {
      return remote_touch_;
    }
  }
  auto &bsp = Bsp::get();
  const auto data = bsp.touchpad_convert(bsp.touchpad_data());
  if (data.num_touch_points == 0) {
    return {};
  }
  return {data.num_touch_points, data.x, data.y};
}

std::pair<int, int> BoxEmu::screen_to_frame(int x, int y, int width, int height) const {
  const int dw = std::max<int>(1, display_width_), dh = std::max<int>(1, display_height_);
  const int ox = (static_cast<int>(lcd_width()) - dw) / 2, oy = (static_cast<int>(lcd_height()) - dh) / 2;
  return {std::clamp((x - ox) * width / dw, 0, width - 1), std::clamp((y - oy) * height / dh, 0, height - 1)};
}

std::pair<int, int> BoxEmu::frame_to_screen(int x, int y, int width, int height) const {
  const int dw = std::max<int>(1, display_width_), dh = std::max<int>(1, display_height_);
  const int ox = (static_cast<int>(lcd_width()) - dw) / 2, oy = (static_cast<int>(lcd_height()) - dh) / 2;
  width = std::max(1, width);
  height = std::max(1, height);
  return {ox + (2 * x + 1) * dw / (2 * width), oy + (2 * y + 1) * dh / (2 * height)};
}

void BoxEmu::remote_pointer_read(lv_indev_t *indev, lv_indev_data_t *data) {
  // the link's test control's finger, for the LVGL menus (the touch screen
  // has its own input device, from the BSP)
  auto *self = static_cast<BoxEmu *>(lv_indev_get_user_data(indev));
  std::lock_guard<std::mutex> lock(self->remote_touch_mutex_);
  const auto &r = self->remote_touch_;
  if (r.fingers > 0) {
    data->point.x = r.x;
    data->point.y = r.y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

bool BoxEmu::update_gamepad_state() {
  if (!input_) {
    return false;
  }
  if (!can_read_gamepad_) {
    return false;
  }
  std::error_code ec;
  auto pins = input_->get_pins(ec);
  if (ec) {
    logger_.error("Error reading input pins: {}", ec.message());
    can_read_gamepad_ = false;
    return false;
  }

  auto new_gamepad_state = input_->pins_to_gamepad_state(pins);
  bool changed = false;
  {
    std::lock_guard<std::recursive_mutex> lock(gamepad_state_mutex_);
    changed = gamepad_state_ != new_gamepad_state;
    // remember rising edges for gamepad_state_latched()
    gamepad_press_latch_ |= (uint16_t)(new_gamepad_state.buttons & ~gamepad_state_.buttons);
    gamepad_state_ = new_gamepad_state;
  }
  input_->handle_volume_pins(pins);

  return changed;
}

GamepadState BoxEmu::gamepad_state_latched() {
  std::lock_guard<std::recursive_mutex> lock(gamepad_state_mutex_);
  GamepadState state = gamepad_state_;
  state.buttons |= gamepad_press_latch_ | remote_buttons_;
  gamepad_press_latch_ = 0;
  return state;
}

void BoxEmu::keypad_read(bool *up, bool *down, bool *left, bool *right, bool *enter, bool *escape) {
  const GamepadState state = gamepad_state();
  *up = state.up;
  *down = state.down;
  *left = state.left;
  *right = state.right;

  *enter = state.a || state.start;
  *escape = state.b || state.select;
}

std::shared_ptr<espp::KeypadInput> BoxEmu::keypad() const {
  return keypad_;
}

/////////////////////////////////////////////////////////////////////////////
// Battery
/////////////////////////////////////////////////////////////////////////////

bool BoxEmu::initialize_battery() {
  if (version_ == BoxEmu::Version::V0) {
    logger_.warn("Battery not supported on version 0");
    return false;
  }

  if (battery_) {
    logger_.error("Battery already initialized!");
    return false;
  }

  logger_.info("Initializing battery");

  battery_comms_good_ = external_i2c_.probe_device(espp::Max1704x::DEFAULT_ADDRESS);
  if (!battery_comms_good_) {
    logger_.error("Could not communicate with battery!");
    return false;
  }

  // now make the Max17048 that we'll use to get good state of charge, charge
  // rate, etc.
  battery_ = std::make_shared<espp::Max1704x>(espp::Max1704x::Config{
      .device_address = espp::Max1704x::DEFAULT_ADDRESS,
      .write = std::bind(&espp::I2c::write, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3),
      .read = std::bind(&espp::I2c::read, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3)
    });

  // // NOTE: we could also make an ADC for measuring battery voltage
  // // make the adc channels
  // channels.clear();
  // channels.push_back({
  //     .unit = BATTERY_ADC_UNIT,
  //     .channel = BATTERY_ADC_CHANNEL,
  //     .attenuation = ADC_ATTEN_DB_12});
  // adc_ = std::make_shared<espp::OneshotAdc>(espp::OneshotAdc::Config{
  //     .unit = BATTERY_ADC_UNIT,
  //     .channels = channels
  //   });

  // NOTE: the MAX17048 is tied to the VBAT for its power supply (as you would
  // imagine), this means that we cannnot communicate with it if the battery is
  // not connected. Therefore, if we are unable to communicate with the battery
  // we will just return and not start the battery task.
  battery_task_ = std::make_shared<espp::HighResolutionTimer>(espp::HighResolutionTimer::Config{
      .name = "battery",
        .callback = [this]() {
          std::error_code ec;
          // get the voltage (V)
          auto voltage = battery_->get_battery_voltage(ec);
          if (ec) {
            fmt::print("Error getting battery voltage: {}\n", ec.message());
            fmt::print("Battery is probably not connected!\n");
            fmt::print("Stopping battery task...\n");
            battery_task_->stop();
            return;
          }
          // get the state of charge (%)
          auto soc = battery_->get_battery_percentage(ec);
          if (ec) {
            fmt::print("Error getting battery percentage: {}\n", ec.message());
            fmt::print("Battery is probably not connected!\n");
            fmt::print("Stopping battery task...\n");
            battery_task_->stop();
            return;
          }
          // get the charge rate (+/- % per hour)
          auto charge_rate = battery_->get_battery_charge_rate(ec);
          if (ec) {
            fmt::print("Error getting battery charge rate: {}\n", ec.message());
            fmt::print("Battery is probably not connected!\n");
            fmt::print("Stopping battery task...\n");
            battery_task_->stop();
            return;
          }

          // NOTE: we could also get voltage from the adc for the battery if we
          //       wanted, but the MAX17048 gives us the same voltage anyway
          // auto maybe_mv = adc_->read_mv(channels[0]);
          // if (maybe_mv.has_value()) {
          //   // convert mv -> V and from the voltage divider (R1=R2) to real
          //   // battery volts
          //   voltage = maybe_mv.value() / 1000.0f * 2.0f;
          // }

          // now publish a BatteryInfo struct to the battery_topic
          auto battery_info = BatteryInfo{
            .voltage = voltage,
            .level = soc,
            .charge_rate = charge_rate,
          };
          std::vector<uint8_t> battery_info_data;
          // fmt::print("Publishing battery info: {}\n", battery_info);
          auto bytes_serialized = espp::serialize(battery_info, battery_info_data);
          if (bytes_serialized == 0) {
            return;
          }
          espp::EventManager::get().publish(battery_topic, battery_info_data);
          return;
        }});
  uint64_t battery_period_us = 500 * 1000; // 500ms
  battery_task_->periodic(battery_period_us);

  return true;
}

std::shared_ptr<espp::Max1704x> BoxEmu::battery() const {
  return battery_;
}

/////////////////////////////////////////////////////////////////////////////
// Video
/////////////////////////////////////////////////////////////////////////////

bool BoxEmu::initialize_video() {
  if (video_task_) {
    logger_.error("Video task already initialized!");
    return false;
  }

  logger_.info("initializing video task");

  video_queue_ = xQueueCreate(1, sizeof(uint16_t*));
  using namespace std::placeholders;
  video_task_ = espp::Task::make_unique({
      .callback = std::bind(&BoxEmu::video_task_callback, this, _1, _2, _3),
      .task_config = {
        .name = "video task",
        .stack_size_bytes = 4*1024,
        .priority = 20,
        .core_id = 1
      },
    });
  video_task_->start();

  return true;
}

void BoxEmu::clear_screen() {
  // (whatever is on the panel is not the last frame any more, even if the queue
  // is full now: the next frame clears it then)
  panel_unknown_ = true;
  static int buffer = 0;
  xQueueSend(video_queue_, &buffer, 10);
}

void BoxEmu::display_size(size_t width, size_t height) {
  // (never larger than the panel: the offsets that center the picture are
  // (panel - size) / 2, which would wrap around)
  display_width_ = std::min<size_t>(width, Bsp::lcd_width());
  display_height_ = std::min<size_t>(height, Bsp::lcd_height());
}

void BoxEmu::native_size(size_t width, size_t height, int pitch) {
  native_width_ = width;
  native_height_ = height;
  native_pitch_ = pitch == -1 ? width : pitch;
}

void BoxEmu::palette(const uint16_t *palette, size_t size) {
  palette_ = palette;
  palette_size_ = size;
}

void BoxEmu::push_frame(const void* frame) {
  if (video_queue_ == nullptr) {
    logger_.error("video queue is null, make sure to call initialize_video() first!");
    return;
  }
  if (xQueueSend(video_queue_, &frame, 0) != pdTRUE) {
    frames_dropped_.fetch_add(1, std::memory_order_relaxed);
  }
}

bool BoxEmu::frame_slot_free() const {
  return video_queue_ == nullptr || uxQueueMessagesWaiting(video_queue_) == 0;
}

bool BoxEmu::frame_in_use(const void *frame) const {
  if (video_queue_ == nullptr || frame == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lk(video_frame_mutex_);
  if (drawing_frame_.load(std::memory_order_acquire) == frame) {
    return true;
  }
  const void *queued = nullptr;
  return xQueuePeek(video_queue_, &queued, 0) == pdTRUE && queued == frame;
}

void BoxEmu::wait_video_idle(uint32_t timeout_ms) {
  const int64_t end = esp_timer_get_time() + int64_t{timeout_ms} * 1000;
  while (!(frame_slot_free() && !video_busy_.load(std::memory_order_acquire)) &&
         esp_timer_get_time() < end) {
    vTaskDelay(1);
  }
}

VideoSetting BoxEmu::video_setting() const {
  return video_setting_;
}

void BoxEmu::video_setting(const VideoSetting setting) {
  video_setting_ = setting;
}

/////////////////////////////////////////////////////////////////////////////
// Haptic Motor
/////////////////////////////////////////////////////////////////////////////

bool BoxEmu::initialize_haptics() {
  if (haptic_motor_) {
    logger_.error("Haptics already initialized!");
    return false;
  }
  logger_.info("Initializing haptics");
  haptic_motor_ = std::make_shared<espp::Drv2605>(espp::Drv2605::Config{
      .device_address = espp::Drv2605::DEFAULT_ADDRESS,
      .write = std::bind(&espp::I2c::write, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3),
      .read_register = std::bind(&espp::I2c::read_at_register, &external_i2c_, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3, std::placeholders::_4),
      .motor_type = espp::Drv2605::MotorType::LRA
    });
  // we're using an LRA motor, so select th LRA library.
  std::error_code ec;
  haptic_motor_->select_library(espp::Drv2605::Library::LRA, ec);
  if (ec) {
    logger_.error("Error selecting LRA library: {}", ec.message());
    return false;
  }
  return true;
}

std::shared_ptr<espp::Drv2605> BoxEmu::haptics() const {
  return haptic_motor_;
}

void BoxEmu::audio_sample_rate(int rate) {
  auto &bsp = Bsp::get();
  if (rate <= 0 || bsp.audio_sample_rate() == static_cast<uint32_t>(rate)) {
    return;
  }
  // Changing the rate stops the I2S clocks and reprograms the ES8311's clock
  // dividers under a live DAC, which the speaker played as a pop each time a
  // game started or exited (every core sets its own rate, then 48 kHz again).
  // Hold the speaker amplifier off across the switch and until the DAC has
  // settled on silence at the new rate.
  static constexpr auto settle_time = std::chrono::milliseconds(50);
  bsp.enable_audio(false);
  bsp.clear_audio();
  bsp.audio_sample_rate(rate);
  std::this_thread::sleep_for(settle_time);
  bsp.enable_audio(true);
}

void BoxEmu::play_haptic_effect() {
  if (haptic_motor_ == nullptr) {
    logger_.error("Haptic motor not initialized!");
    return;
  }
    std::error_code ec;
    haptic_motor_->start(ec);
    if (ec) {
      logger_.error("Error starting haptic motor: {}", ec.message());
    }
}

void BoxEmu::play_haptic_effect(int effect) {
  if (haptic_motor_ == nullptr) {
    logger_.error("Haptic motor not initialized!");
    return;
  }
  set_haptic_effect(effect);
  play_haptic_effect();
}

void BoxEmu::set_haptic_effect(int effect) {
  if (haptic_motor_ == nullptr) {
    logger_.error("Haptic motor not initialized!");
    return;
  }
  std::error_code ec;
  haptic_motor_->set_waveform(0, (espp::Drv2605::Waveform)(effect), ec);
  haptic_motor_->set_waveform(1, espp::Drv2605::Waveform::END, ec);
}

/////////////////////////////////////////////////////////////////////////////
// USB
/////////////////////////////////////////////////////////////////////////////

bool BoxEmu::initialize_usb_device() {
  if (usb_device_) {
    return true;
  }
  logger_.info("USB composite device initialization");
  auto card = sdcard();
  std::error_code ec;
  // the MSC function mounts the card for us while we own it: release our mount
  if (card && !sdcard_->unmount(ec)) {
    logger_.error("Could not unmount the SD card for the drive function: {}", ec.message());
    return false;
  }
  // The USB-Serial-JTAG console and USB-OTG share the PHY; release it so the
  // USB device stack can take it.
  if (jtag_phy_) {
    usb_del_phy(jtag_phy_);
    jtag_phy_ = nullptr;
  }

  espp::UsbDevice::Config config;
  // espp::UsbDevice's default (pid.codes) identity, so the stock espp tools
  // (espp_ota, espp_coredump, the web consoles) and tools/emulink find it
  config.manufacturer = "esp-cpp";
  config.product = "ESP-Box-Emu";
  config.serial_number = "esp-box-emu";
  config.max_power_ma = 500;
  config.log_level = espp::Logger::Verbosity::WARN;
  // TinyUSB's task above the games' work on core 1 (the video task at 20, the
  // audio task at 21): at its default 5 a core kept busy can leave the host's
  // requests unanswered until it resets and drops the device (the Tab5 did,
  // with the game still running). It runs for USB events: the console's and
  // the link's transfers are short (devlink's task handles the requests, at
  // 5), and the SD card drive's reads and writes happen only while no game
  // runs (the card is not handed over during one).
  config.task_config.priority = 21;
  // the console: logs on this CDC port (teed to UART0)
  espp::UsbDevice::CdcFunction cdc;
  cdc.interface_name = "ESP-Box-Emu console";
  cdc.route_console = true;
  config.cdc = cdc;
  // the framed services (OTA, core dump, system, test control)
  espp::UsbDevice::VendorFunction vendor;
  vendor.interface_name = "ESP-Box-Emu link";
  vendor.webusb = true;
  vendor.landing_page_url = "esp-cpp.github.io/esp-box-emu/";
  vendor.on_receive = [this](std::span<const uint8_t> data) {
    if (vendor_rx_) vendor_rx_(data);
  };
  config.vendor = vendor;
  // the uSD card as a USB drive: ours until handed over (initialize_usb())
  if (card) {
    espp::UsbDevice::MscMedium medium;
    medium.type = espp::UsbDevice::MscMedium::Type::SdCard;
    medium.sd_card = card;
    medium.base_path = mount_point;
    medium.max_files = sdcard_max_files;
    medium.initial_owner = espp::UsbDevice::MscOwner::App;
    espp::UsbDevice::MscFunction msc;
    msc.interface_name = "ESP-Box-Emu uSD Card";
    msc.media = {medium};
    msc.auto_handover = false; // only when asked (settings screen / host request)
    msc.on_event = [this](size_t lun, espp::UsbDevice::MscEvent event, espp::UsbDevice::MscOwner owner) {
      if (event == espp::UsbDevice::MscEvent::OwnerChanged) {
        logger_.info("uSD card now owned by the {}",
                     owner == espp::UsbDevice::MscOwner::App ? "application" : "USB host");
      } else if (event == espp::UsbDevice::MscEvent::FormatRequired) {
        logger_.warn("uSD card has no filesystem; format it from the host");
      }
    };
    config.msc = msc;
  }

  auto usb = std::make_unique<espp::UsbDevice>(config);
  if (!usb->initialize(ec)) {
    logger_.error("Failed to initialize the USB device: {}", ec.message());
    usb.reset();
    if (card) sdcard_->mount();
    return false;
  }
  usb_device_ = std::move(usb);
  logger_.info("USB composite device up (console, link{})", card ? ", uSD drive" : "");
  // espp routes only stdout to the CDC console; send stderr (the cores' error
  // messages) there too. /dev/usbcons is the console device espp registers.
  if (usb_device_->is_console_routed_to_cdc() && freopen("/dev/usbcons", "w", stderr)) {
    setvbuf(stderr, nullptr, _IONBF, 0);
  }
  return true;
}

bool BoxEmu::vendor_write(std::span<const uint8_t> frame) {
  std::lock_guard<std::mutex> lk(vendor_tx_mutex_);
  return usb_device_ && usb_device_->write_vendor(frame);
}

void BoxEmu::usb_prepare_for_rom_download() {
  // The S3 has one internal USB PHY; the RTC-domain mux that hands it to the
  // OTG controller (TinyUSB) survives the reset, so the ROM's download mode
  // would come up on USB-Serial-JTAG with no PHY: detach, then give the PHY
  // back to USB-Serial-JTAG (and the mux to the eFuse default).
  if (usb_device_) {
    usb_device_->disconnect();
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  usb_serial_jtag_ll_phy_enable_external(false);
  RTCCNTL.usb_conf.sw_usb_phy_sel = 0;
  RTCCNTL.usb_conf.sw_hw_usb_phy_sel = 0;
}

bool BoxEmu::initialize_usb() {
  if (!usb_device_ || usb_device_->msc_lun_count() == 0) {
    logger_.error("No uSD drive function");
    return false;
  }
  // the launcher reads the card (metadata, boxart) under the LVGL lock: hold
  // it so the volume is not unmounted under one of its reads
  std::lock_guard<std::recursive_mutex> lk(lvgl_mutex());
  if (before_sd_handover_) before_sd_handover_();
  std::error_code ec;
  if (!usb_device_->set_msc_owner(0, espp::UsbDevice::MscOwner::Host, ec)) {
    logger_.error("Could not hand the uSD card to the USB host: {}", ec.message());
    return false;
  }
  return true;
}

bool BoxEmu::deinitialize_usb() {
  if (!usb_device_ || usb_device_->msc_lun_count() == 0) {
    return false;
  }
  std::lock_guard<std::recursive_mutex> lk(lvgl_mutex()); // see initialize_usb()
  std::error_code ec;
  // The PC stays attached (console, link), so this is taken on trust that it
  // ejected the drive first (the settings screen says so; emulink drive off
  // ejects it): one that did not may lose writes it had cached, as on an unplug.
  if (!usb_device_->take_msc_from_ejected_host(0, ec)) {
    logger_.error("Could not take the uSD card back: {}", ec.message());
    return false;
  }
  return true;
}

bool BoxEmu::is_usb_enabled() const {
  if (!usb_device_ || usb_device_->msc_lun_count() == 0) {
    return false;
  }
  const auto owner = usb_device_->msc_owner(0);
  return owner.has_value() && *owner == espp::UsbDevice::MscOwner::Host;
}

/////////////////////////////////////////////////////////////////////////////
// Static Video Task:
/////////////////////////////////////////////////////////////////////////////

bool BoxEmu::has_palette() const {
  return palette_ != nullptr;
}

int BoxEmu::x_offset() const {
  return (Bsp::lcd_width()-display_width_)/2;
}

int BoxEmu::y_offset() const {
  return (Bsp::lcd_height()-display_height_)/2;
}

const uint16_t* BoxEmu::palette() const {
  return palette_;
}

bool BoxEmu::video_task_callback(std::mutex &m, std::condition_variable& cv, bool &task_notified) {
  const void *_frame_ptr;
  // the next frame: peeked, then taken under the mutex together with noting
  // it as the one being drawn (frame_in_use() never misses it)
  if (xQueuePeek(video_queue_, &_frame_ptr, portMAX_DELAY) != pdTRUE) {
    return false;
  }
  {
    std::lock_guard<std::mutex> lk(video_frame_mutex_);
    video_busy_.store(true, std::memory_order_release); // (before the slot is free)
    if (xQueueReceive(video_queue_, &_frame_ptr, 0) != pdTRUE) {
      video_busy_.store(false, std::memory_order_release);
      return false;
    }
    drawing_frame_.store(_frame_ptr, std::memory_order_release);
  }
  // Account the blit (everything after the dequeue, whichever path returns)
  // for the per-frame display-time report; then the frame is free again.
  struct BlitTimer {
    BoxEmu &box;
    uint32_t t0;
    ~BlitTimer() {
      box.blit_cycles_.fetch_add(esp_cpu_get_cycle_count() - t0, std::memory_order_relaxed);
      box.frames_blitted_.fetch_add(1, std::memory_order_relaxed);
      box.drawing_frame_.store(nullptr, std::memory_order_release);
      box.video_busy_.store(false, std::memory_order_release);
    }
  } blit_timer{*this, esp_cpu_get_cycle_count()};
  static constexpr int num_lines_to_write = num_rows_in_framebuffer;
  static auto &box = Bsp::get();
  static const uint16_t *vram0 = (uint16_t*)box.vram0();
  static const uint16_t *vram1 = (uint16_t*)box.vram1();
  // The strip that is made next. It is the other one only once something of it
  // was sent: that is still on its way to the panel then.
  static uint16_t vram_index = 0; // has to be static so that it persists between calls
  auto strip_buffer = [&]() { return const_cast<uint16_t *>(vram_index ? vram0 : vram1); };
  // (the size once: a game can set another one meanwhile, for its next frame)
  const int width = display_width_, height = display_height_;
  const int _x_offset = (static_cast<int>(lcd_width()) - width) / 2;
  const int _y_offset = (static_cast<int>(lcd_height()) - height) / 2;
  const uint16_t* _palette = palette();
  // the whole panel to 0, wherever the picture is
  auto clear_panel = [&]() {
    for (int y=0; y<lcd_height(); y+= num_lines_to_write) {
      Pixel* _buf = reinterpret_cast<Pixel*>(strip_buffer());
      vram_index ^= 0x01;
      int num_lines = std::min<int>(num_lines_to_write, lcd_height()-y);
      // memset the buffer to 0
      memset(_buf, 0, lcd_width() * num_lines * sizeof(Pixel));
      box.write_lcd_frame(0, y, lcd_width(), num_lines, reinterpret_cast<uint8_t*>(&_buf[0]));
    }
    if (changes_) {
      changes_->forget();
    }
  };
  // special case: if _frame_ptr is null, then we ignore all palette, scaling,
  // etc. and simply fill the screen with 0
  if (_frame_ptr == nullptr) {
    panel_unknown_ = false;
    clear_panel();
    changes_.reset(); // (between two games it holds no memory)
    return false;
  }
  // a picture of another size or place than the last one's: what that one drew
  // around it goes (here, not where the size is set: a frame of the old size
  // may still be on its way then)
  const PictureBox picture{_x_offset, _y_offset, width, height};
  if (panel_unknown_.exchange(false) || picture != drawn_box_) {
    if (picture[2] != drawn_box_[2] || picture[3] != drawn_box_[3]) {
      changes_.reset(); // (another size)
    }
    clear_panel();
    drawn_box_ = picture;
  }
  if (!changes_) {
    changes_ = std::make_unique<espp::DirtyRegions>(
        espp::DirtyRegions::Config{.width = width, .height = height, .strip_height = num_lines_to_write});
  }
  // Now and then one strip is sent as it is, all of them in some ten seconds: if
  // ever something is on the panel that should not be, it does not stay
  if (const int strips = changes_->strips(); strips > 0 && frames_blitted_ % kFramesToAStripSent == 0) {
    const int strip = (frames_blitted_ / kFramesToAStripSent) % strips;
    changes_->forget(0, strip * num_lines_to_write, width, num_lines_to_write);
  }
  // Of a strip (lines y and on of the picture), what is not on the panel yet
  auto send_strip = [&](int y, int num_lines, uint16_t *pixels) {
    const auto regions = changes_->take(y / num_lines_to_write, {pixels, static_cast<size_t>(width * num_lines)});
    if (regions.empty()) {
      return;
    }
    auto send = [&](const espp::DirtyRegions::Region &region) {
      box.write_lcd_frame(_x_offset + region.x, _y_offset + region.y, region.width, region.height,
                          const_cast<uint8_t *>(region.bytes()));
    };
    // (the largest last: each waits for the one before to be on the panel, and
    // the next strip is made while the last one is on its way)
    const auto *largest = std::max_element(regions.begin(), regions.end(),
                                           [](const auto &a, const auto &b) { return a.count() < b.count(); });
    for (const auto &region : regions) {
      if (&region != largest) {
        send(region);
      }
    }
    send(*largest);
    vram_index ^= 0x01;
  };

  if (static_cast<int>(native_width_) == width && static_cast<int>(native_height_) == height) {
    if (has_palette()) {
      const bool palette_is_power_of_two = palette_size_ && ((palette_size_ & (palette_size_ - 1)) == 0);
      const size_t palette_mask = palette_size_ - 1;
      for (int y=0; y<height; y+= num_lines_to_write) {
        uint16_t* _buf = strip_buffer();
        int num_lines = std::min<int>(num_lines_to_write, height-y);
        const uint8_t* _frame = (const uint8_t*)_frame_ptr;
        for (int i=0; i<num_lines; i++) {
          const uint8_t* src = _frame + (y + i) * native_pitch_;
          uint16_t* dst = _buf + i * width;
          if (palette_is_power_of_two) {
            int j = 0;
            for (; j + 7 < width; j += 8) {
              dst[j + 0] = _palette[src[j + 0] & palette_mask];
              dst[j + 1] = _palette[src[j + 1] & palette_mask];
              dst[j + 2] = _palette[src[j + 2] & palette_mask];
              dst[j + 3] = _palette[src[j + 3] & palette_mask];
              dst[j + 4] = _palette[src[j + 4] & palette_mask];
              dst[j + 5] = _palette[src[j + 5] & palette_mask];
              dst[j + 6] = _palette[src[j + 6] & palette_mask];
              dst[j + 7] = _palette[src[j + 7] & palette_mask];
            }
            for (; j < width; j++) {
              dst[j] = _palette[src[j] & palette_mask];
            }
          } else {
            for (int j = 0; j < width; j++) {
              dst[j] = _palette[src[j] % palette_size_];
            }
          }
        }
        send_strip(y, num_lines, _buf);
      }
    } else {
      // no palette
      for (int y=0; y<height; y+= num_lines_to_write) {
        uint16_t* _buf = strip_buffer();
        int num_lines = std::min<int>(num_lines_to_write, height-y);
        const uint16_t* _frame = (const uint16_t*)_frame_ptr;
        for (int i=0; i<num_lines; i++) {
          const uint16_t* src = _frame + (y + i) * native_pitch_;
          uint16_t* dst = _buf + i * width;
          std::memcpy(dst, src, width * sizeof(uint16_t));
        }
        send_strip(y, num_lines, _buf);
      }
    }
  } else {
    // we are scaling the screen (and possibly using a custom palette)
    // if we don't have a custom palette, we just need to scale/fill the frame
    float inv_x_scale = (float)native_width_/width;
    float inv_y_scale = (float)native_height_/height;
    // (the picture's rows only, below its top bar: past them are no more of the
    // frame's)
    const int max_y = height;
    const int max_x = width;
    if (has_palette()) {
      for (int y=0; y<max_y; y+=num_lines_to_write) {
        // (one buffer is written while the other one is being transmitted)
        int i = 0;
        uint16_t* _buf = strip_buffer();
        for (; i<num_lines_to_write; i++) {
          int _y = y+i;
          if (_y >= max_y) {
            break;
          }
          int source_y = (float)_y * inv_y_scale;
          const uint8_t* _frame = (const uint8_t*)_frame_ptr;
          // write two pixels (32 bits) at a time because it's faster
          for (int x=0; x<max_x/2; x++) {
            int source_x = (float)x * 2 * inv_x_scale;
            int src_index = source_y*native_pitch_ + source_x;
            int dst_index = i*max_x + x * 2;
            _buf[dst_index] = _palette[_frame[src_index] % palette_size_];
            _buf[dst_index + 1] = _palette[_frame[src_index + 1] % palette_size_];
          }
          if (max_x & 1) { // (an odd width's last pixel)
            _buf[i*max_x + max_x - 1] = _palette[_frame[source_y*native_pitch_ + native_width_ - 1] % palette_size_];
          }
        }
        send_strip(y, i, _buf);
      }
    } else {
      // no palette
      for (int y=0; y<max_y; y+=num_lines_to_write) {
        // (one buffer is written while the other one is being transmitted)
        int i = 0;
        uint16_t* _buf = strip_buffer();
        for (; i<num_lines_to_write; i++) {
          int _y = y+i;
          if (_y >= max_y) {
            break;
          }
          int source_y = (float)_y * inv_y_scale;
          const uint16_t* _frame = (const uint16_t*)_frame_ptr;
          // write two pixels (32 bits) at a time because it's faster
          for (int x=0; x<max_x/2; x++) {
            int source_x = (float)x * 2 * inv_x_scale;
            int src_index = source_y*native_pitch_ + source_x;
            int dst_index = i*max_x + x * 2;
            _buf[dst_index] = _frame[src_index];
            _buf[dst_index + 1] = _frame[src_index + 1];
          }
          if (max_x & 1) { // (an odd width's last pixel)
            _buf[i*max_x + max_x - 1] = _frame[source_y*native_pitch_ + native_width_ - 1];
          }
        }
        send_strip(y, i, _buf);
      }
    }
  }
  return false;
}
