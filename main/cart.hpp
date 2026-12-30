#pragma once

#include <sdkconfig.h>
#if CONFIG_ESP_TASK_WDT_EN
#include <esp_task_wdt.h>
#endif

#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "display.hpp"
#include "emu-ui/state_note.hpp"
#include "logger.hpp"

#include "box-emu.hpp"
#include "rom_info.hpp"
#include "menu.hpp"
#include "sdk_settings.hpp"
#include "settings.hpp"

/// This class is the base class for all carts.
/// It provides the following functionality:
/// - menu
/// - save/load
/// - screenshot
/// - video setting
/// - romdata
class Cart {
public:
  using Pixel = BoxEmu::Pixel;
  /// Configuration for the Cart class
  struct Config {
    RomInfo info; ///< rom info
    bool copy_romdata = true; ///< copy the romdata to the cart
    std::shared_ptr<espp::Display<Pixel>> display; ///< display pointer for the menu
    espp::Logger::Verbosity verbosity = espp::Logger::Verbosity::WARN; ///< verbosity level for the logger
  };

  /// Constructor
  /// \param config configuration for the cart
  Cart(const Config& config)
    : info_(config.info),
      savedir_(FS_PREFIX + "/" + SAVE_DIR),
      display_(config.display),
      logger_({.tag = "Cart", .level = config.verbosity}) {
    logger_.info("ctor");
    // clear the screen
    BoxEmu::get().clear_screen();

    auto &box = BoxEmu::get();

    // copy the romdata
    if (config.copy_romdata) {
      logger_.info("Copying romdata...");
      rom_size_bytes_ = BoxEmu::get().copy_file_to_romdata(get_rom_filename());
      romdata_ = box.romdata();
    } else {
      logger_.info("Not copying romdata...");
    }

    // create the menu
    menu_ = std::make_unique<Menu>(Menu::Config{
          .paused_image_path = get_paused_image_path(),
          .action_callback =
          std::bind(&Cart::on_menu_action, this, std::placeholders::_1),
          .slot_image_callback = [this]() -> std::string {
            return get_screenshot_path(false);
          },
          .game_title = info_.name,
          .console_key = console_info(console_of(info_.platform)).key,
          // an emulator-SDK core's own settings (open while its cart is
          // made: carts.hpp)
          .game_settings = sdk_core_setting_rows(),
          .log_level = espp::Logger::Verbosity::WARN
          });
    // create the save directory if it doesn't exist
    std::error_code ec;
    if (!std::filesystem::exists(savedir_, ec)) {
      std::filesystem::create_directory(savedir_, ec);
    }
  }

  virtual ~Cart() {
    logger_.info("Base dtor");
    BoxEmu::get().unlocked(false); // (the next game starts locked)
  }

  /// Where the save states are (the launcher counts them)
  static std::string save_dir() { return FS_PREFIX + "/" + SAVE_DIR; }

  std::string get_rom_filename() const {
    return info_.rom_path;
  }

  virtual void reset() {
    logger_.info("Base reset");
    // the subclass should override this to reset the emulator
  }

  virtual void load() {
    logger_.info("Base loading...");
    state_done_ = true; // (an override that fails does not get here)
    // move the screenshot to the pause image
    auto screenshot_path = get_screenshot_path(true);
    auto paused_image_path = get_paused_image_path();
    logger_.debug("copy {} to {}", screenshot_path, paused_image_path);
    std::error_code ec;
    if (std::filesystem::exists(paused_image_path, ec)) {
      std::filesystem::remove(paused_image_path, ec);
    }
    // copy the screenshot to the paused image
    std::fstream screenshot_file(screenshot_path, std::ios::binary | std::ios::in);
    std::fstream paused_image(paused_image_path, std::ios::binary | std::ios::out);
    paused_image << screenshot_file.rdbuf();
    screenshot_file.close();
    paused_image.close();
  }

  virtual void save() {
    logger_.info("Base saving...");
    state_done_ = true; // (change_state() writes the slot's picture)
  }

  /// Save the current screen to a file
  /// \param filename filename to save the screenshot to
  /// \return true if the screenshot was saved successfully
  virtual bool screenshot(std::string_view filename) {
    logger_.info("Base screenshot: {}", filename);
    // get the screen data from the display, size of the frame buffer is
    // (320*2)*240 formatted as RGB565
    auto size = get_video_size();
    uint16_t width = size.first;
    uint16_t height = size.second;
    logger_.debug("frame buffer size: {}x{}", width, height);
    std::span<uint8_t> frame = get_video_buffer();
    if (frame.empty()) {
      return false;
    }

    uint8_t header[4] = {
      (uint8_t)(width >> 8),
      (uint8_t)(width & 0xFF),
      (uint8_t)(height >> 8),
      (uint8_t)(height & 0xFF)
    };

    // save it to the file
    std::ofstream file(filename.data(), std::ios::binary);
    if (!file.is_open()) {
      logger_.error("Failed to open file: {}", filename);
      return false;
    }
    // write the header
    file.write((char*)header, sizeof(header));
    // write the data
    file.write((char*)frame.data(), frame.size());
    // make sure to close the file
    file.close();

    return true;
  }

  virtual bool is_running() const {
    return running_;
  }

  /// Start from the save state in `slot` (the one this game was last saved
  /// to / loaded from), if the cart supports that and the slot holds a
  /// state. The load is done the way the pause menu does it, on the first
  /// frame for which resume_after_frames() has passed.
  /// A state the core refuses: the pause menu opens and says why, once (the
  /// slot is no longer the resume slot then). Not with `quiet`, for a launch
  /// over USB: nobody may be there to close the menu, and a test must not
  /// change what the player's next launch does.
  void resume_from_slot(int slot, bool quiet = false) {
    if (!supports_resume()) {
      return;
    }
    resume_quiet_ = quiet;
    menu_->set_selected_slot(slot);
    if (get_save_path().empty()) {
      logger_.info("resume: no state in slot {}", slot);
      return;
    }
    resume_pending_ = true;
  }

  /// Save the state to `slot` (with its screenshot) the way the pause menu's
  /// Save does, without showing the menu; for the USB link's test control.
  /// Call from the task that runs the cart (between run() calls).
  bool save_from_host(int slot) {
    menu_->set_selected_slot(slot);
    pre_menu();
    screenshot(get_paused_image_path());
    const bool done = change_state(true);
    if (done)
      remember_slot();
    if (running_)
      post_menu();
    return done;
  }

  /// Load the state in `slot` the way the pause menu's Load does; false if
  /// the slot is empty or the core refused it. Same rules as save_from_host().
  bool load_from_host(int slot) {
    menu_->set_selected_slot(slot);
    if (slot_is_empty()) {
      return false; // (the game is not held for that)
    }
    pre_menu();
    const bool done = change_state(false);
    if (done)
      remember_slot();
    if (running_)
      post_menu();
    return done;
  }

  /// Why the last save or load did not happen, for the player (empty: it did)
  const std::string &state_error() const { return state_error_; }

  /// The game ended by itself (its core stopped it)
  virtual bool game_over() const { return false; }

  const RomInfo &rom_info() const { return info_; }
  /// Frames the game has drawn so far (for the USB link's status: frame-rate
  /// tests); 0 where the cart does not count them.
  virtual uint32_t game_frames() const { return 0; }

  /// The frame a screenshot captures: its size and its RGB565 pixels (for
  /// the USB link's screenshot, which copies it without going through a file)
  std::pair<size_t, size_t> frame_size() const { return get_video_size(); }
  std::span<uint8_t> frame_pixels() const { return get_video_buffer(); }
  /// Hold the game still (true) while the USB link reads a screenshot
  /// straight from its frame buffer, and let it go on (false). The main loop
  /// is held meanwhile, which is enough for a core that runs in run(); a core
  /// with its own tasks pauses them, as for the pause menu.
  virtual void capture_hold(bool hold) {}

  /// The game reads other files from its ROM's folder while it runs (a PC
  /// port's data files): the USB link then leaves that folder alone
  virtual bool uses_rom_folder() const { return false; }

  /// Quit the game at the next run() call, as the pause menu's Quit does
  /// (for the USB link's test control; any task).
  void request_quit() { quit_requested_ = true; }

  virtual bool run() {
    if (quit_requested_) {
      pre_menu();
      running_ = false;
      return false;
    }
    running_ = true;
#if CONFIG_ESP_TASK_WDT_EN
    esp_task_wdt_reset(); // diagnostic: main task alive once per frame
#endif
    if (resume_pending_ && ++frames_run_ > resume_after_frames()) {
      resume_pending_ = false;
      logger_.info("resume: loading slot {}", get_selected_save_slot());
      pre_menu();
      if (change_state(false) || resume_quiet_ || game_over()) {
        try_anyway_ = -1; // (nobody was told)
        post_menu();
      } else {
        forget_slot();
        open_menu(state_error_);
        return running_;
      }
    }
    // handle touchpad so we can know if the user presses the menu
    auto touch = BoxEmu::Bsp::get().touchpad_data();
    bool btn_state = touch.btn_state;
    // also get the gamepad input state so we can know if the user presses the
    // start/select buttons together to bring up the menu
    auto state = BoxEmu::get().gamepad_state();
    // if the user presses the menu button or the start/select buttons, then
    // pause the game and show the menu
    bool show_menu = btn_state || (state.start && state.select);
    if (show_menu) {
      logger_.info("Menu pressed!");
#if CONFIG_ESP_TASK_WDT_EN
      // diagnostic build: say so at a level that is printed, since a launch
      // that lands straight in this loop looks like a hang from outside
      fmt::print("[cart] menu loop entered (touch={} start+select={})\n", btn_state, state.start && state.select);
#endif
      pre_menu();
      open_menu();
    }
    return running_;
  }

protected:
  /// The pause menu over the game (after pre_menu()), until the player closes
  /// it; with a message in it, if there is one
  void open_menu(const std::string &notice = {}) {
    // take a screenshot before we show the menu
    if (!screenshot(get_paused_image_path())) {
      // (no frame yet: not the last game's)
      std::error_code ec;
      std::filesystem::remove(get_paused_image_path(), ec);
    }
    // now resume the menu, once the game's last frame is on the panel (LVGL
    // draws in the same buffers as the video task)
    BoxEmu::get().wait_video_idle();
    menu_->resume();
    if (!notice.empty())
      menu_->show_notice(notice);
    display_->force_refresh();
    // wait here until the menu is no longer shown
    while (!menu_->is_paused()) {
      using namespace std::chrono_literals;
      std::this_thread::sleep_for(100ms);
#if CONFIG_ESP_TASK_WDT_EN
      esp_task_wdt_reset(); // diagnostic watchdog: alive while the menu is up
#endif
    }
    // make sure to clear the screen before we resume the game, once the menu
    // has drawn its last (it closes from inside of LVGL's work)
    {
      std::lock_guard<std::recursive_mutex> lk(BoxEmu::lvgl_mutex());
    }
    BoxEmu::get().clear_screen();
    // only run the post_menu if we are still running
    if (running_)
      post_menu();
  }

  /// No state in the selected slot (state_error() says so, then)
  bool slot_is_empty() {
    if (!get_save_path().empty()) {
      return false;
    }
    state_error_ = fmt::format("Slot {} is empty.", get_selected_save_slot());
    return true;
  }

  /// save() or load() with the selected slot; false, and state_error() says
  /// why, if the slot is empty or the core did not do it
  bool change_state(bool saving) {
    const int slot = get_selected_save_slot();
    state_done_ = false;
    state_error_.clear();
    if (!saving && slot_is_empty()) {
      return false;
    }
    std::string reason;
    if (saving) {
      // (a note beside the state: one that is cut off here is noticed later)
      emu_ui::StateNote note(get_save_path(true), get_screenshot_path(true));
      note.begin();
      save();
      if (!state_done_) {
        note.cancel();
      } else if (!note.finish(get_paused_image_path())) {
        state_done_ = false;
        reason = "The SD card did not take it.";
      }
      try_anyway_ = -1;
    } else if (reason = damage(slot); reason.empty()) {
      load();
    }
    if (!state_done_) {
      if (reason.empty()) reason = state_error_reason();
      state_error_ = saving ? fmt::format("Nothing was saved to slot {}. ", slot)
                            : fmt::format("The save state in slot {} was not loaded. ", slot);
      state_error_ += !reason.empty() ? reason
                      : saving        ? "Some games cannot save at every moment: try again a little later."
                                      : "It may be damaged, or from another version of the emulator.";
      logger_.warn("{}", state_error_);
    }
    return state_done_;
  }

  /// What is wrong with the state in `slot`, before a core gets it: most take
  /// what they are given, and some crash on it. Empty: nothing, or the player
  /// chose Load once more (a file put there by hand is not the one saved).
  std::string damage(int slot) {
    using Check = emu_ui::StateNote::Check;
    if (std::exchange(try_anyway_, -1) == slot) {
      logger_.warn("loading slot {} although it may be damaged", slot);
      return {};
    }
    switch (emu_ui::StateNote(get_save_path(), get_screenshot_path()).check()) {
    case Check::Unfinished:
      try_anyway_ = slot;
      return "It was not saved to its end (did the power go?). Load again to try it anyway.";
    case Check::Changed:
      try_anyway_ = slot;
      return "Its file is not the one that was saved: it may be damaged. Load again to try it anyway.";
    case Check::Unreadable:
      return "The SD card does not give its file.";
    default:
      return {};
    }
  }

  /// The core's own words for the save or load it just refused (empty: none)
  virtual std::string state_error_reason() { return {}; }

  static constexpr size_t SCREEN_WIDTH = BoxEmu::lcd_width();
  static constexpr size_t SCREEN_HEIGHT = BoxEmu::lcd_height();
  static constexpr std::string FS_PREFIX = BoxEmu::mount_point;
  static constexpr std::string SAVE_DIR = "/saves/";

  virtual void on_menu_action(Menu::Action action) {
    switch (action) {
    case Menu::Action::RESUME:
      menu_->pause();
      break;
    case Menu::Action::RESET:
      reset();
      menu_->pause();
      break;
    case Menu::Action::QUIT:
      running_ = false;
      menu_->pause();
      break;
    case Menu::Action::SAVE:
    case Menu::Action::LOAD:
      // (the slot becomes the resume slot only if the core took it)
      if (change_state(action == Menu::Action::SAVE)) {
        remember_slot();
      } else {
        menu_->show_notice(state_error_);
      }
      break;
    default:
      break;
    }
  }

  /// Whether resume_from_slot() may load a state right after the game
  /// started. The emulator cores say yes; the native ports keep their own
  /// saves and are started fresh.
  virtual bool supports_resume() const { return false; }
  /// Frames to run before the resume load (a core that needs its game to
  /// get going first, e.g. a PICO-8 cart's _init, says how long).
  virtual int resume_after_frames() const { return 0; }

  /// The slot just saved to / loaded from becomes the one resume uses.
  void remember_slot() const {
    auto &settings = AppSettings::get();
    settings.set_last_slot(get_rom_filename(), get_selected_save_slot());
    settings.save();
  }

  /// The game starts from its beginning next time (its state is kept).
  void forget_slot() const {
    auto &settings = AppSettings::get();
    settings.clear_last_slot(get_rom_filename());
    settings.save();
  }

  virtual std::string get_save_extension() const {
    return ".sav";
  }

  std::string get_screenshot_extension() const {
    return ".bin";
  }

  virtual void pre_menu() {
    // subclass should override this function if they need to stop their tasks
    // or save screen state before the menu is shown
  }

  virtual void post_menu() {
    // subclass should override this function if they need to resume their tasks
    // or restore screen state before the menu is shown
    handle_video_setting();
  }

  virtual std::pair<size_t, size_t> get_video_size() const {
    // subclass should override this method to return the size of the video
    // in the framebuffer. This will be used when capturing screenshots.
    return std::make_pair(320, 240);
  }

  virtual std::span<uint8_t> get_video_buffer() const {
    // subclass should override this method to return the frame buffer
    // as a vector of uint16_t
    return std::span<uint8_t>();
  }

  // subclass should override these methods
  virtual void set_original_video_setting() = 0;
  virtual void set_fit_video_setting() = 0;
  virtual void set_fill_video_setting() = 0;

  virtual void handle_video_setting() {
    logger_.info("Base handling video setting...");
    switch (BoxEmu::get().video_setting()) {
    case VideoSetting::ORIGINAL:
      set_original_video_setting();
      break;
    case VideoSetting::FIT:
      set_fit_video_setting();
      break;
    case VideoSetting::FILL:
      set_fill_video_setting();
      break;
    default:
      break;
    }
  }

  int get_selected_save_slot() const {
    return menu_->get_selected_slot();
  }

  std::string get_save_path(bool bypass_exist_check=false) const {
    namespace fs = std::filesystem;
    auto save_path =
      savedir_ + "/" +
      fs::path(get_rom_filename()).stem().string() +
      fmt::format("_{}", get_selected_save_slot()) +
      get_save_extension();
    if (bypass_exist_check || fs::exists(save_path)) {
      return save_path;
    }
    return "";
  }

  std::string get_paused_image_path() const {
    namespace fs = std::filesystem;
    auto save_path =
      savedir_ + "/paused" +
      get_screenshot_extension();
    return save_path;
  }

  std::string get_screenshot_path(bool bypass_exist_check=false) const {
    auto save_path = get_save_path(bypass_exist_check);
    if (!save_path.empty()) {
      return save_path + get_screenshot_extension();
    }
    return "";
  }

  // set by the base save() / load(), which a failing override does not call
  bool state_done_{false};
  std::string state_error_;
  int try_anyway_{-1}; ///< the slot whose state was refused as damaged just now
  std::atomic<bool> running_{false};
  bool resume_pending_{false};
  bool resume_quiet_{false};
  std::atomic<bool> quit_requested_{false};
  int frames_run_{0};
  size_t rom_size_bytes_{0};
  uint8_t* romdata_{nullptr};
  RomInfo info_;
  std::string savedir_;
  std::unique_ptr<Menu> menu_;
  std::shared_ptr<espp::Display<Pixel>> display_;
  espp::Logger logger_;
};
