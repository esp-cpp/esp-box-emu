#pragma once

#include <sdkconfig.h>

#include <array>
#include <functional>
#include <mutex>
#include <span>

#include <esp_err.h>
#include <esp_partition.h>
#include <sdmmc_cmd.h>

#include <esp_private/usb_phy.h>

#include "esp-box.hpp"
#include "event_manager.hpp"

#include "aw9523.hpp"
#include "base_component.hpp"
#include "button.hpp"
#include "dirty_regions.hpp"
#include "drv2605.hpp"
#include "events.hpp"
#include "high_resolution_timer.hpp"
#include "keypad_input.hpp"
#include "max1704x.hpp"
#include "mcp23x17.hpp"
#include "oneshot_adc.hpp"
#include "sdcard.hpp"
#include "serialization.hpp"
#include "task.hpp"
#include "timer.hpp"
#include "usb_device.hpp"

#include "battery_info.hpp"
#include "gamepad_state.hpp"
#include "video_setting.hpp"

#include "make_color.h"
#include "pool_allocator.h"

class BoxEmu : public espp::BaseComponent {
public:
  /// LVGL is not thread safe and the GUI and the emulator menu share one LVGL
  /// instance (and are both updated from other tasks, e.g. battery events), so
  /// every LVGL call must hold this one mutex.
  static std::recursive_mutex &lvgl_mutex() {
    static std::recursive_mutex mutex;
    return mutex;
  }

  // Define the BSP class for easier access, and potential ability to change the
  // BSP if we want to support other targets.
  using Bsp = espp::EspBox;

  // Wrap some of the EspBox defines / methods for easier access and to remove
  // dependency on EspBox from other components
  using button_callback_t = Bsp::button_callback_t;
  using Pixel = Bsp::Pixel;
  using DisplayDriver = Bsp::DisplayDriver;
  using TouchpadData = Bsp::TouchpadData;
  using touch_callback_t = Bsp::touch_callback_t;

  // Wrap some of the EspBox defines / methods for easier access and to remove
  // dependency on EspBox from other components
  static constexpr size_t lcd_width() { return Bsp::lcd_width(); }
  static constexpr size_t lcd_height() { return Bsp::lcd_height(); }
  Bsp::Pixel *vram0() const { return Bsp::get().vram0(); }
  Bsp::Pixel *vram1() const { return Bsp::get().vram1(); }
  uint8_t *frame_buffer0() const { return Bsp::get().frame_buffer0(); }
  uint8_t *frame_buffer1() const { return Bsp::get().frame_buffer1(); }
  void brightness(float v){ Bsp::get().brightness(v); }
  float brightness() const { return Bsp::get().brightness(); }
  bool is_muted() const { return Bsp::get().is_muted(); }
  /// The game runs unlocked (as fast as it can: X in the emulators). The
  /// box never waits for audio, so nothing paces a game; kept for those
  /// that ask. The cart sets it back to false when the game ends.
  void unlocked(bool unlocked) { unlocked_ = unlocked; }
  bool unlocked() const { return unlocked_; }
  void mute(bool v) { Bsp::get().mute(v); }
  void volume(float volume) { Bsp::get().volume(volume); }
  float volume() const { return Bsp::get().volume(); }
  /// Switch the audio output to \p rate (no-op at the current rate). The
  /// speaker amplifier is held off across the switch, see the definition.
  void audio_sample_rate(int rate);
  uint32_t audio_sample_rate() const { return Bsp::get().audio_sample_rate(); }
  /// Queues what fits of `data` for playback (whole frames; it never waits):
  /// returns the bytes taken
  size_t play_audio(const uint8_t *data, size_t size) { return Bsp::get().play_audio(data, size); }
  void play_audio(const std::vector<uint8_t> &data) { Bsp::get().play_audio(std::span<const uint8_t>(data)); }

  /// The Version of the BoxEmu
  enum class Version {
    UNKNOWN, ///< unknown box
    V0,      ///< first version of the box
    V1,      ///< second version of the box
  };

  /// @brief Access the singleton instance of the BoxEmu class
  /// @return Reference to the singleton instance of the BoxEmu class
  static BoxEmu &get() {
    static BoxEmu instance;
    return instance;
  }

  BoxEmu(const BoxEmu &) = delete;
  BoxEmu &operator=(const BoxEmu &) = delete;
  BoxEmu(BoxEmu &&) = delete;
  BoxEmu &operator=(BoxEmu &&) = delete;

  static constexpr char mount_point[] = "/sdcard";

  /// Get the version of the BoxEmu that was detected
  /// \return The version of the BoxEmu that was detected
  /// \see Version
  Version version() const;

  /// Get a reference to the internal I2C bus
  /// \return A reference to the internal I2C bus
  /// \note The internal I2C bus is used for the touchscreen and audio codec
  espp::I2c &internal_i2c();

  /// Get a reference to the external I2C bus
  /// \return A reference to the external I2C bus
  /// \note The external I2C bus is used for the gamepad functionality
  espp::I2c &external_i2c();

  /// Initialize the EspBox hardware
  /// \return True if the initialization was successful, false otherwise
  /// \note This initializes the touch, display, and sound subsystems which are
  ///       internal to the EspBox
  /// \see EspBox
  bool initialize_box();

  /////////////////////////////////////////////////////////////////////////////
  // uSD Card
  /////////////////////////////////////////////////////////////////////////////

  /// Initialize the uSD card (native SDMMC) and mount its FAT volume at mount_point.
  /// \return True if the card was initialized and mounted.
  bool initialize_sdcard();
  /// The initialized card, or nullptr if there is none.
  /// \note While USB mass storage is enabled the card belongs to the USB host
  ///       and its volume is not mounted for the application.
  sdmmc_card_t *sdcard() const;
  /// The SD card component (nullptr if the card was not initialized).
  espp::SdCard *sdcard_component() const;

  /////////////////////////////////////////////////////////////////////////////
  // Memory
  /////////////////////////////////////////////////////////////////////////////

  bool initialize_memory();
  void deinitialize_memory();
  size_t copy_file_to_romdata(const std::string& filename);
  uint8_t *romdata() const;
  /// romdata()'s bytes: the buffer for game files (a core's scratch block
  /// when the firmware does not read its game)
  static size_t romdata_size();

  /////////////////////////////////////////////////////////////////////////////
  // Gamepad
  /////////////////////////////////////////////////////////////////////////////

  bool initialize_gamepad();
  bool update_gamepad_state();
  GamepadState gamepad_state();
  /// The current gamepad state with every button that was pressed since the
  /// previous call to this function OR'd in, even if it has been released
  /// again. The pad is polled every 30 ms; an emulator that samples input only
  /// once per frame and runs slowly (a 10 fps PICO-8 cart) would otherwise
  /// miss a tap that fell entirely between two of its own samples, so its
  /// "button pressed" (btnp) edge never fires. Each press is reported once.
  GamepadState gamepad_state_latched();
  void keypad_read(bool *up, bool *down, bool *left, bool *right, bool *enter, bool *escape);
  std::shared_ptr<espp::KeypadInput> keypad() const;

  /////////////////////////////////////////////////////////////////////////////
  // Battery
  /////////////////////////////////////////////////////////////////////////////

  bool initialize_battery();
  std::shared_ptr<espp::Max1704x> battery() const;

  /////////////////////////////////////////////////////////////////////////////
  // Video
  /////////////////////////////////////////////////////////////////////////////

  bool initialize_video();
  void clear_screen();
  void display_size(size_t width, size_t height);
  void native_size(size_t width, size_t height, int pitch = -1);
  const uint16_t *palette() const;
  void palette(const uint16_t *palette, size_t size = 256);
  void push_frame(const void* frame);
  /// True when the (single-slot) video queue is empty, i.e. a frame pushed now
  /// will be taken by the video task rather than discarded. The LCD path needs
  /// up to ~31 ms per frame (all of it has changed), so an emulator running
  /// faster than that can poll this at frame start and skip rendering pixels for
  /// frames the panel can never show.
  bool frame_slot_free() const;
  /// Whether the video task still reads `frame`: queued, or being drawn. Its
  /// owner may write it again once this says no.
  bool frame_in_use(const void *frame) const;
  /// Waits (up to `timeout_ms`) until the video task is done: no frame queued,
  /// none being drawn, nor the panel being cleared (e.g. before the memory of the last frame, or of
  /// the palette it is drawn with, goes away).
  void wait_video_idle(uint32_t timeout_ms = 100);
  /// Number of frames push_frame() has discarded because the video task was
  /// still busy with the previous one (the queue holds a single frame). Counts
  /// since boot; callers diff it over a window. A rising count means the
  /// display path, not the emulator, is the frame-rate limit.
  uint32_t frames_dropped() const { return frames_dropped_.load(std::memory_order_relaxed); }
  /// Number of frames the video task has finished blitting since boot, and
  /// the CPU cycles it spent on them (core 1; convert with
  /// esp_rom_get_cpu_ticks_per_us()). Diff both over a window for the display
  /// path's time per frame.
  uint32_t frames_blitted() const { return frames_blitted_.load(std::memory_order_relaxed); }
  uint32_t blit_cycles() const { return blit_cycles_.load(std::memory_order_relaxed); }
  VideoSetting video_setting() const;
  void video_setting(const VideoSetting setting);

  /////////////////////////////////////////////////////////////////////////////
  // Haptic Motor (DRV2605)
  /////////////////////////////////////////////////////////////////////////////

  bool initialize_haptics();
  std::shared_ptr<espp::Drv2605> haptics() const;
  void play_haptic_effect();
  void play_haptic_effect(int effect);
  void set_haptic_effect(int effect);

  /////////////////////////////////////////////////////////////////////////////
  // USB
  /////////////////////////////////////////////////////////////////////////////

  // The composite USB device on the USB-C port (started at boot):
  // - CDC: the console (stdout is routed there, teed to UART0); the
  //   USB-Serial-JTAG console is gone while it runs (it shares the PHY).
  // - vendor (WebUSB): a framed byte stream for the link services (OTA, core
  //   dump, system, test control): set_vendor_rx() / vendor_write().
  // - MSC: the uSD card as a USB drive, ours (mounted at mount_point) until
  //   handed to the PC with initialize_usb().

  /// Start the composite device (after initialize_sdcard()).
  bool initialize_usb_device();
  bool is_usb_device_enabled() const { return usb_device_ != nullptr; }
  /// Bytes received on the vendor interface (TinyUSB task context: do not
  /// block; hand them to a DispatcherWorker). Set before the host talks.
  void set_vendor_rx(std::function<void(std::span<const uint8_t>)> fn) { vendor_rx_ = std::move(fn); }
  /// Send one frame on the vendor interface (all or nothing; serialized).
  bool vendor_write(std::span<const uint8_t> frame);
  /// Before a reboot into the ROM download mode.
  void usb_prepare_for_rom_download();
  /// Hand the uSD card to the USB host as a mass storage device (its volume
  /// is unmounted here until deinitialize_usb()).
  bool initialize_usb();
  /// Take the uSD card back from the USB host (mounted at mount_point again).
  bool deinitialize_usb();
  /// True while the USB host has the uSD card.
  bool is_usb_enabled() const;
  // the names the shared link code uses (tab5-emu's)
  bool initialize_usb_msc() { return initialize_usb(); }
  void deinitialize_usb_msc() { deinitialize_usb(); }
  bool usb_msc_host_has_card() const { return is_usb_enabled(); }
  /// Called (under lvgl_mutex()) just before the card goes to the PC, from
  /// whichever task hands it over: the USB link closes a file it is writing.
  void set_before_sd_handover(std::function<void()> fn) { before_sd_handover_ = std::move(fn); }

  /// Buttons held by the USB link's test control (scripted input), merged
  /// into gamepad_state() like any other input (GamepadState::buttons bits).
  void set_remote_buttons(uint16_t buttons);
  /// A finger held by the USB link's test control (emulink tap / touch /
  /// drag), in LCD pixels; fingers = 0 lifts it. It counts as a touch for
  /// touch_pointer() and the LVGL menus.
  void set_remote_touch(uint8_t fingers, uint16_t x, uint16_t y);
  /// A finger used as a pointer (LCD pixels); fingers = 0: none
  struct TouchPoint {
    uint8_t fingers{0}; ///< fingers on the screen
    int x{0};
    int y{0};
  };
  /// The finger on the touch screen (or held by the link's test control).
  /// `skip_gamepad` is for boards with a touch virtual gamepad (tab5-emu);
  /// the box has none.
  TouchPoint touch_pointer(bool skip_gamepad = false) const;
  /// The touch virtual gamepad's buttons: none on the box (tab5-emu has one)
  GamepadState touch_gamepad_state() const { return {}; }
  /// A point on the screen in the running game's frame (width x height),
  /// which is drawn at display_size, centered; clamped to the frame
  std::pair<int, int> screen_to_frame(int x, int y, int width, int height) const;
  /// And back: a point of the running game's frame (width x height) on the
  /// screen (the middle of its pixel)
  std::pair<int, int> frame_to_screen(int x, int y, int width, int height) const;

protected:
  BoxEmu();
  void detect();

  bool has_palette() const;
  int x_offset() const;
  int y_offset() const;
  bool video_task_callback(std::mutex &m, std::condition_variable &cv, bool &task_notified);

  class InputBase {
  public:
    virtual uint16_t get_pins(std::error_code& ec) = 0;
    virtual GamepadState pins_to_gamepad_state(uint16_t pins) = 0;
    virtual void handle_volume_pins(uint16_t pins) = 0;
  };

  template <typename T, typename InputDriver>
  class Input : public InputBase {
  public:
    explicit Input(std::shared_ptr<InputDriver> input_driver) : input_driver(input_driver) {}
    virtual uint16_t get_pins(std::error_code& ec) override {
      auto val = input_driver->get_pins(ec);
      if (ec) {
        return 0;
      }
      return val ^ T::INVERT_MASK;
    }
    virtual GamepadState pins_to_gamepad_state(uint16_t pins) override {
      GamepadState state;
      state.a = (bool)(pins & T::A_PIN);
      state.b = (bool)(pins & T::B_PIN);
      state.x = (bool)(pins & T::X_PIN);
      state.y = (bool)(pins & T::Y_PIN);
      state.start = (bool)(pins & T::START_PIN);
      state.select = (bool)(pins & T::SELECT_PIN);
      state.up = (bool)(pins & T::UP_PIN);
      state.down = (bool)(pins & T::DOWN_PIN);
      state.left = (bool)(pins & T::LEFT_PIN);
      state.right = (bool)(pins & T::RIGHT_PIN);
      return state;
    }
    virtual void handle_volume_pins(uint16_t pins) override {
      // check the volume pins and send out events if they're pressed / released
      bool volume_up = (bool)(pins & T::VOL_UP_PIN);
      bool volume_down = (bool)(pins & T::VOL_DOWN_PIN);
      int volume_change = (volume_up * 10) + (volume_down * -10);
      if (volume_change != 0) {
        // change the volume
        auto &box = Bsp::get();
        float current_volume = box.volume();
        float new_volume = std::clamp<float>(current_volume + volume_change, 0, 100);
        box.volume(new_volume);
        // send out a volume change event
        espp::EventManager::get().publish(volume_changed_topic, {});
      }
    }
  protected:
    std::shared_ptr<InputDriver> input_driver;
  };

  struct version0 {
    using InputDriver = espp::Mcp23x17;
    typedef Input<version0, InputDriver> InputType;
    static constexpr auto input_address = InputDriver::DEFAULT_ADDRESS;
    static constexpr uint16_t START_PIN =  (1<<0) << 0; // start pin is on port a of the MCP23x17
    static constexpr uint16_t SELECT_PIN = (1<<1) << 0; // select pin is on port a of the MCP23x17
    static constexpr uint16_t UP_PIN =    (1<<0) << 8; // up pin is on port b of the MCP23x17
    static constexpr uint16_t DOWN_PIN =  (1<<1) << 8; // down pin is on port b of the MCP23x17
    static constexpr uint16_t LEFT_PIN =  (1<<2) << 8; // left pin is on port b of the MCP23x17
    static constexpr uint16_t RIGHT_PIN = (1<<3) << 8; // right pin is on port b of the MCP23x17
    static constexpr uint16_t A_PIN =     (1<<4) << 8; // a pin is on port b of the MCP23x17
    static constexpr uint16_t B_PIN =     (1<<5) << 8; // b pin is on port b of the MCP23x17
    static constexpr uint16_t X_PIN =     (1<<6) << 8; // x pin is on port b of the MCP23x17
    static constexpr uint16_t Y_PIN =     (1<<7) << 8; // y pin is on port b of the MCP23x17
    static constexpr uint16_t BAT_ALERT_PIN = 0; // battery alert pin doesn't exist on the MCP23x17
    static constexpr uint16_t VOL_UP_PIN =    0; // volume up pin doesn't exist on the MCP23x17
    static constexpr uint16_t VOL_DOWN_PIN =  0; // volume down pin doesn't exist on the MCP23x17
    static constexpr uint16_t DIRECTION_MASK = (UP_PIN | DOWN_PIN | LEFT_PIN | RIGHT_PIN | A_PIN | B_PIN | X_PIN | Y_PIN | START_PIN | SELECT_PIN);
    static constexpr uint16_t INTERRUPT_MASK = (START_PIN | SELECT_PIN);
    static constexpr uint16_t INVERT_MASK = (UP_PIN | DOWN_PIN | LEFT_PIN | RIGHT_PIN | A_PIN | B_PIN | X_PIN | Y_PIN | START_PIN | SELECT_PIN ); // pins are active low so invert them
    static constexpr uint8_t PORT_0_DIRECTION_MASK = DIRECTION_MASK & 0xFF;
    static constexpr uint8_t PORT_1_DIRECTION_MASK = (DIRECTION_MASK >> 8) & 0xFF;
    static constexpr uint8_t PORT_0_INTERRUPT_MASK = INTERRUPT_MASK & 0xFF;
    static constexpr uint8_t PORT_1_INTERRUPT_MASK = (INTERRUPT_MASK >> 8) & 0xFF;
  };

  struct version1 {
    using InputDriver = espp::Aw9523;
    typedef Input<version1, InputDriver> InputType;
    static constexpr auto input_address = InputDriver::DEFAULT_ADDRESS;
    static constexpr gpio_num_t VBAT_SENSE_PIN = GPIO_NUM_14; // battery sense pin is on GPIO 14
    static constexpr gpio_num_t AW9523_INT_PIN = GPIO_NUM_21; // interrupt pin is on GPIO 21
    static constexpr uint16_t UP_PIN =    (1<<0) << 0; // up pin is on port 0 of the AW9523
    static constexpr uint16_t DOWN_PIN =  (1<<1) << 0; // down pin is on port 0 of the AW9523
    static constexpr uint16_t LEFT_PIN =  (1<<2) << 0; // left pin is on port 0 of the AW9523
    static constexpr uint16_t RIGHT_PIN = (1<<3) << 0; // right pin is on port 0 of the AW9523
    static constexpr uint16_t A_PIN =     (1<<4) << 0; // a pin is on port 0 of the AW9523
    static constexpr uint16_t B_PIN =     (1<<5) << 0; // b pin is on port 0 of the AW9523
    static constexpr uint16_t X_PIN =     (1<<6) << 0; // x pin is on port 0 of the AW9523
    static constexpr uint16_t Y_PIN =     (1<<7) << 0; // y pin is on port 0 of the AW9523
    static constexpr uint16_t START_PIN =     (1<<0) << 8; // start pin is on port 1 of the AW9523
    static constexpr uint16_t SELECT_PIN =    (1<<1) << 8; // select pin is on port 1 of the AW9523
    static constexpr uint16_t BAT_ALERT_PIN = (1<<3) << 8; // battery alert pin is on port 1 of the AW9523
    static constexpr uint16_t VOL_UP_PIN =    (1<<4) << 8; // volume up pin is on port 1 of the AW9523
    static constexpr uint16_t VOL_DOWN_PIN =  (1<<5) << 8; // volume down pin is on port 1 of the AW9523
    static constexpr uint16_t DIRECTION_MASK = (UP_PIN | DOWN_PIN | LEFT_PIN | RIGHT_PIN | A_PIN | B_PIN | X_PIN | Y_PIN | START_PIN | SELECT_PIN | BAT_ALERT_PIN | VOL_UP_PIN | VOL_DOWN_PIN);
    static constexpr uint16_t INTERRUPT_MASK = (BAT_ALERT_PIN);
    static constexpr uint16_t INVERT_MASK = (UP_PIN | DOWN_PIN | LEFT_PIN | RIGHT_PIN | A_PIN | B_PIN | X_PIN | Y_PIN | START_PIN | SELECT_PIN | BAT_ALERT_PIN | VOL_UP_PIN | VOL_DOWN_PIN); // pins are active low so invert them
    static constexpr uint8_t PORT_0_DIRECTION_MASK = DIRECTION_MASK & 0xFF;
    static constexpr uint8_t PORT_1_DIRECTION_MASK = (DIRECTION_MASK >> 8) & 0xFF;
    static constexpr uint8_t PORT_0_INTERRUPT_MASK = INTERRUPT_MASK & 0xFF;
    static constexpr uint8_t PORT_1_INTERRUPT_MASK = (INTERRUPT_MASK >> 8) & 0xFF;

    // ADC for the battery voltage, it's on ADC2_CH3, which is IO14
    static constexpr adc_unit_t BATTERY_ADC_UNIT = ADC_UNIT_2;
    static constexpr adc_channel_t BATTERY_ADC_CHANNEL = ADC_CHANNEL_3;
  };

  // external I2c (peripherals)
  static constexpr auto external_i2c_port = I2C_NUM_1;
  static constexpr auto external_i2c_clock_speed = 400 * 1000;
  static constexpr gpio_num_t external_i2c_sda = GPIO_NUM_41;
  static constexpr gpio_num_t external_i2c_scl = GPIO_NUM_40;

  // uSD card, native SD (SDMMC) mode through the ESP32-S3 GPIO matrix.
  // The same lines carried SPI mode on older firmware: CLK=SCK, CMD=MOSI,
  // DAT0=MISO, DAT3=CS. DAT1/DAT2/DAT3 are held high by on-board pullups
  // (DAT3 high also keeps the card from entering SPI mode).
  static constexpr gpio_num_t sdcard_clk = GPIO_NUM_12;
  static constexpr gpio_num_t sdcard_cmd = GPIO_NUM_11;
  static constexpr gpio_num_t sdcard_d0 = GPIO_NUM_13;
  // DAT1/DAT2 only reach their pullups on carriers up through the 2026
  // rev. The following rev wires them on the BOX carrier only (io9/io44;
  // io44=U0RXD is an input at boot so it is safe as an SD line, but note
  // the default UART0 console then sees DAT2 traffic on its RX -- console
  // output on io43 is unaffected) -- flip sdcard_bus_width to 4 on that
  // hardware. The BOX-3 carrier stays 1-bit: its dock-connector tab bus
  // has no room for two more lanes.
  static constexpr gpio_num_t sdcard_d1 = GPIO_NUM_9;
  static constexpr gpio_num_t sdcard_d2 = GPIO_NUM_44;
  static constexpr gpio_num_t sdcard_d3 = GPIO_NUM_10;
  static constexpr int sdcard_bus_width = 1;
  // Dark Forces (TFE) keeps its GOB and LFD archives open while running.
  static constexpr int sdcard_max_files = 16;

  // Rows per LCD line buffer (two of them, DMA-capable internal RAM, so
  // 2 * 320 * rows * 2 bytes = 38.4KB): 8 SPI transactions per 240-row frame.
  // 20 rows (12 transactions, 25.6KB) was tried to free internal RAM and
  // measured as a regression: the video task shares core 1 with the Genesis
  // sound unit, and the extra transactions cost that core ~2 ms per frame
  // (sound-unit compute 8.7 -> 10.8 ms, Sonic 2 ~57 -> ~54 fps) while the
  // full-frame blit time stayed ~31 ms either way (the panel's SPI rate is the
  // ceiling, not the strip count). Keep 30.
  static constexpr int num_rows_in_framebuffer = 30;

  Version version_{Version::UNKNOWN};

  espp::I2c external_i2c_{{.port = external_i2c_port,
        .sda_io_num = external_i2c_sda,
        .scl_io_num = external_i2c_scl,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE}};

  // sdcard
  std::unique_ptr<espp::SdCard> sdcard_{nullptr};

  // memory
  uint8_t *romdata_{nullptr};

  // audio
  std::shared_ptr<espp::Button> mute_button_;

  // gamepad
  std::atomic<bool> can_read_gamepad_{true};
  std::recursive_mutex gamepad_state_mutex_;
  GamepadState gamepad_state_;
  uint16_t gamepad_press_latch_{0}; // buttons pressed since gamepad_state_latched() (same mutex)
  std::shared_ptr<InputBase> input_;
  std::shared_ptr<espp::KeypadInput> keypad_;
  std::shared_ptr<espp::HighResolutionTimer> input_timer_;

  // battery
  std::atomic<bool> battery_comms_good_{true};
  std::shared_ptr<espp::Max1704x> battery_{nullptr};
  std::shared_ptr<espp::OneshotAdc> adc_{nullptr};
  std::shared_ptr<espp::HighResolutionTimer> battery_task_;
  std::vector<espp::AdcConfig> channels;

  // video
  std::atomic<VideoSetting> video_setting_{VideoSetting::FIT};
  std::unique_ptr<espp::Task> video_task_{nullptr};
  QueueHandle_t video_queue_{nullptr};
  // the frame the video task is drawing (taken from the queue under the
  // mutex, so frame_in_use() sees a frame in one place or the other)
  mutable std::mutex video_frame_mutex_;
  std::atomic<const void *> drawing_frame_{nullptr};
  std::atomic<bool> video_busy_{false}; ///< it draws a frame, or clears the panel
  std::atomic<uint32_t> frames_dropped_{0};
  std::atomic<bool> unlocked_{false};
  std::atomic<uint32_t> frames_blitted_{0};
  std::atomic<uint32_t> blit_cycles_{0};

  /// where the last frame was drawn: x, y, width, height (the video task's;
  /// another one clears the panel first)
  using PictureBox = std::array<int, 4>;
  PictureBox drawn_box_{};
  /// What of a frame is not on the panel yet: only that is sent, as all of it
  /// takes 31 ms (the video task's)
  std::unique_ptr<espp::DirtyRegions> changes_{nullptr};
  static constexpr int kFramesToAStripSent = 50; ///< changed or not, as one strip takes 4 ms
  /// something else was drawn on the panel (the menu): cleared before the next frame
  std::atomic<bool> panel_unknown_{false};

  size_t display_width_{Bsp::lcd_width()};
  size_t display_height_{Bsp::lcd_height()};

  size_t native_width_{Bsp::lcd_width()};
  size_t native_height_{Bsp::lcd_height()};
  int native_pitch_{Bsp::lcd_width()};

  const uint16_t* palette_{nullptr};
  size_t palette_size_{256};

  // haptics
  std::shared_ptr<espp::Drv2605> haptic_motor_{nullptr};

  // usb
  std::unique_ptr<espp::UsbDevice> usb_device_{nullptr};
  std::function<void()> before_sd_handover_;
  std::function<void(std::span<const uint8_t>)> vendor_rx_;
  std::mutex vendor_tx_mutex_;
  uint16_t remote_buttons_{0}; // guarded by gamepad_state_mutex_
  static void remote_pointer_read(lv_indev_t *indev, lv_indev_data_t *data);
  mutable std::mutex remote_touch_mutex_;
  TouchPoint remote_touch_{};
  lv_indev_t *remote_pointer_indev_{nullptr};
  // The USB-Serial-JTAG console PHY, re-created after USB mass storage is stopped
  // so the console comes back (the OTG stack owns the PHY while it runs).
  usb_phy_handle_t jtag_phy_{nullptr};
};

// for libfmt printing of the BoxEmu::Version enum
template <>
struct fmt::formatter<BoxEmu::Version> : fmt::formatter<std::string> {
  template <typename FormatContext>
  auto format(BoxEmu::Version v, FormatContext &ctx) const {
    std::string_view name;
    switch (v) {
      case BoxEmu::Version::UNKNOWN:
        name = "UNKNOWN";
        break;
      case BoxEmu::Version::V0:
        name = "V0";
        break;
      case BoxEmu::Version::V1:
        name = "V1";
        break;
    }
    return fmt::formatter<std::string>::format(name, ctx);
  }
};
