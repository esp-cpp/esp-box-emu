#pragma once

#include <algorithm>
#include <atomic>
#include <string>

#include "cart.hpp"
#include "emu/core_settings.hpp"
#include "emu/loader.hpp"
#include "emu/sdk.hpp"

/// The frames the running core has run (sdk_host.cpp: one per
/// stats::frame_time)
extern std::atomic<uint32_t> g_sdk_core_frames;

/// A game whose core is an emulator-SDK core file (esp-cpp/emu-sdk):
/// <core>.core, built apart from the firmware's link, in the firmware's core
/// folder on the card (carts.hpp). make_sdk_cart() loads it
/// (emu::sdk::loader::load) and hands its CoreInfo here; the cart starts the
/// game, drives it through emu::sdk::Core and, when it ends, stops it and
/// unloads the core.
class SdkCart : public Cart {
public:
  SdkCart(const Cart::Config &config, const emu::sdk::CoreInfo &info)
      : Cart(config)
      , core_info_(info)
      , core_(*info.core) {
    handle_video_setting();
    const std::string rom = get_rom_filename();
    // (the buffer for game files: the game, or the core's scratch block when
    // the firmware did not read the game)
    auto &box = BoxEmu::get();
    reads_own_files_ = !romdata_;
    const emu::sdk::LaunchInfo game{
        .size = sizeof(emu::sdk::LaunchInfo),
        .rom_path = rom.c_str(),
        .rom_data = romdata_,
        .rom_size = static_cast<uint32_t>(rom_size_bytes_),
        .scratch = reads_own_files_ ? box.romdata() : nullptr,
        .scratch_size = reads_own_files_ && box.romdata() ? static_cast<uint32_t>(box.romdata_size()) : 0,
        // (1.9) the folder for a game's own files (a memory card)
        .save_dir = savedir_.c_str(),
    };
    g_sdk_core_frames.store(0, std::memory_order_relaxed);
    status_ = core_.start(game);
    if (status_ != emu::sdk::Status::Ok) {
      logger_.error("the {} core did not start the game ({})", core_info_.name, static_cast<int>(status_));
    }
  }

  virtual ~SdkCart() override {
    // the video task done with the core's last frame (its palette is the
    // core's: stop() frees it, and the core's memory goes with it)
    auto &box = BoxEmu::get();
    box.wait_video_idle();
    if (started()) {
      core_.stop();
    }
    // (one more that a core with tasks of its own has pushed until then, too; and
    // nothing of the game stays on the panel, nor its record of what is there)
    box.clear_screen();
    box.wait_video_idle();
    box.palette(nullptr);
    // (its settings' labels and choices are the core's)
    emu::sdk::core_settings::close();
    emu::sdk::loader::unload();
  }

  bool started() const { return status_ == emu::sdk::Status::Ok; }

  /// A game's own words for why it cannot start, where the usual ones say too
  /// little (null: those)
  struct Reasons {
    const char *not_found{nullptr};
    const char *unsupported{nullptr};
  };

  /// Why start() failed, for the launcher
  std::string start_error(const Reasons &reasons) const {
    switch (status_) {
    case emu::sdk::Status::NoMemory:
      return "Not enough memory to start the game.";
    case emu::sdk::Status::NotFound:
      return reasons.not_found ? reasons.not_found : "A file the game needs is missing.";
    case emu::sdk::Status::Unsupported:
      return reasons.unsupported ? reasons.unsupported : "The emulator cannot run this game.";
    default:
      return "The emulator could not start the game.";
    }
  }

  virtual bool supports_resume() const override { return true; }

  virtual uint32_t game_frames() const override { return g_sdk_core_frames.load(std::memory_order_relaxed); }

  virtual void reset() override {
    Cart::reset();
    core_.reset();
  }

  virtual void load() override {
    // (only a state the core took counts as loaded)
    if (core_.load_state(get_save_path().c_str())) {
      Cart::load();
    }
  }

  virtual void save() override {
    // (the slot gets the picture only with a state the core took)
    if (core_.save_state(get_save_path(true).c_str())) {
      Cart::save();
    }
  }

  virtual bool game_over() const override { return emu::sdk::loader::game_ended(); }

  virtual bool run() override {
    core_.run();
    // (1.4: a game that ended on its own, a PICO-8 cart that ran to its end:
    // back to the game list)
    if (game_over()) {
      running_ = false;
      return false;
    }
    return Cart::run();
  }

protected:
  virtual std::string state_error_reason() override {
    // (a 1.13 core has the call)
    const char *reason = core_info_.sdk_version >= ((1u << 16) | 13) ? core_.state_error() : nullptr;
    return reason ? reason : "";
  }

  virtual void pre_menu() override {
    Cart::pre_menu();
    core_.paused(true);
  }

  // (a core that reads its own files reads them from the game's folder)
  bool uses_rom_folder() const override { return reads_own_files_; }

  // a screenshot reads the frame: a core with its own tasks pauses them, as
  // for the pause menu
  void capture_hold(bool hold) override { core_.paused(hold); }

  virtual void post_menu() override {
    Cart::post_menu();
    // the player changed the core's settings (a 1.1 core has the call)
    if (emu::sdk::core_settings::changed() && core_info_.sdk_version >= ((1u << 16) | 1)) {
      core_.settings_changed();
    }
    core_.paused(false);
  }

  /// The picture's own size (what screenshots and the USB link's capture
  /// store)
  virtual std::pair<size_t, size_t> get_video_size() const override {
    const emu::sdk::Frame f = core_.frame();
    return {f.width, f.height};
  }

  virtual std::span<uint8_t> get_video_buffer() const override {
    const emu::sdk::Frame f = core_.frame();
    if (!f.pixels || f.stride != f.width) {
      return {};
    }
    return {reinterpret_cast<uint8_t *>(const_cast<uint16_t *>(f.pixels)), size_t{f.width} * f.height * 2};
  }

  virtual void set_original_video_setting() override {
    BoxEmu::get().display_size(core_info_.display_width, core_info_.display_height);
  }

  virtual void set_fit_video_setting() override {
    // the largest size that keeps the picture's aspect and fits the panel
    // both ways (a Genesis's 320 x 224 is the panel's width already)
    const float scale = std::min(static_cast<float>(SCREEN_WIDTH) / static_cast<float>(core_info_.display_width),
                                 static_cast<float>(SCREEN_HEIGHT) / static_cast<float>(core_info_.display_height));
    BoxEmu::get().display_size(static_cast<size_t>(core_info_.display_width * scale),
                               static_cast<size_t>(core_info_.display_height * scale));
  }

  virtual void set_fill_video_setting() override { BoxEmu::get().display_size(SCREEN_WIDTH, SCREEN_HEIGHT); }

  virtual std::string get_save_extension() const override { return core_info_.save_extension; }

  const emu::sdk::CoreInfo &core_info_;
  emu::sdk::Core &core_;
  emu::sdk::Status status_{emu::sdk::Status::Error};
  bool reads_own_files_{false};
};
