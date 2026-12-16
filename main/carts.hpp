#pragma once

#include <memory>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

#include "esp_app_desc.h"

#include "core_overlay.h"
#include "display.hpp"

#include "darkforces_cart.hpp"
#include "doom_cart.hpp"
#include "gbc_cart.hpp"
#include "genesis_cart.hpp"
#include "msx_cart.hpp"
#include "pico8_cart.hpp"
#include "sdk_cart.hpp"
#include "sdk_settings.hpp"
#include "sms_cart.hpp"

// The code overlay member (components/core_overlay) of a platform's core.
inline const char *overlay_core(Emulator platform) {
  switch (platform) {
  case Emulator::GAMEBOY:
  case Emulator::GAMEBOY_COLOR:
    return "gbc";
  case Emulator::SEGA_MASTER_SYSTEM:
  case Emulator::SEGA_GAME_GEAR:
    return "sms";
  case Emulator::SEGA_GENESIS:
  case Emulator::SEGA_MEGA_DRIVE:
    return "genesis";
  case Emulator::MSX:
    return "msx";
  case Emulator::DOOM:
    return "doom";
  case Emulator::DARK_FORCES:
    return "darkforces";
  case Emulator::PICO8:
    return "pico8";
  default:
    return nullptr;
  }
}

// The sizes of the emulator-SDK core files this firmware ships (absolute
// symbols from the link: emu-sdk's emu_sdk_ship_cores)
extern "C" const char emu_sdk_core_size_nes[];

/// The emulator-SDK core files this firmware ships: {core, file size}. The
/// build puts them in its folder of core files, with the code overlay's
/// (core_overlay.py --sdk-core), which the link's hosts fill.
inline std::vector<std::pair<std::string, uint32_t>> sdk_core_files() {
  return {
#if defined(ENABLE_NES)
      {"nes", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_nes))},
#endif
  };
}

/// This firmware's folder of core files on the card: /sdcard/cores/<the
/// first 8 hex digits of its ELF SHA-256> (as the code overlay's)
inline std::string core_folder() {
  const uint8_t *sha = esp_app_get_description()->app_elf_sha256;
  char dir[40];
  snprintf(dir, sizeof dir, "%s/cores/%02x%02x%02x%02x", BoxEmu::mount_point, sha[0], sha[1], sha[2], sha[3]);
  return dir;
}

/// The cart of the emulator-SDK core file <core>.core in this firmware's core
/// folder (sdk_cart.hpp), or nullptr with `error` set
inline std::unique_ptr<Cart> make_sdk_cart(const char *core, const Cart::Config &config, std::string &error) {
  char path[64], why[200];
  snprintf(path, sizeof path, "%s/%s.core", core_folder().c_str(), core);
  if (struct stat st; stat(path, &st) != 0) {
    // (as the code overlay's files: the hosts copy the build's)
    snprintf(why, sizeof why,
             "Its core file, %s, is not on the SD card. An update with emulink or the web console copies this "
             "firmware's core files there.", path + strlen(BoxEmu::mount_point) + 1);
    error = why;
    return nullptr;
  }
  const emu::sdk::CoreInfo *info = emu::sdk::loader::load(path, why, sizeof why);
  if (!info) {
    error = why;
    return nullptr;
  }
  // its settings (the pause menu's rows: sdk_settings.hpp), before the cart
  // makes its menu
  emu::sdk::core_settings::open(*info, core_settings_path(info->name).c_str());
  auto cart = std::make_unique<SdkCart>(config, *info);
  if (!cart->started()) {
    error = cart->start_error();
    return nullptr; // (its destructor unloads the core)
  }
  return cart;
}

/// The cart that plays `info`'s game, or nullptr with `error` set to why it
/// cannot start (a sentence or two for the player).
std::unique_ptr<Cart> make_cart(const RomInfo& info, std::shared_ptr<espp::Display<lv_color16_t>> display,
                                std::string &error) {
  // an emulator-SDK core: its own file, loaded and unloaded by its cart
  if (info.platform == Emulator::NES) {
    return make_sdk_cart("nes", Cart::Config{
        .info = info,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      }, error);
  }
  // the core's code first (only one core's code is in PSRAM at a time; the
  // caller unloads it when the cart is gone)
  const char *core = overlay_core(info.platform);
  if (!core) {
    error = "This firmware has no emulator for it.";
    return nullptr;
  }
  if (!core_overlay_load(core)) {
    error = core_overlay_error();
    return nullptr;
  }
  switch (info.platform) {
  case Emulator::GAMEBOY:
  case Emulator::GAMEBOY_COLOR:
    return std::make_unique<GbcCart>(Cart::Config{
        .info = info,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      });
    break;
  case Emulator::SEGA_MASTER_SYSTEM:
  case Emulator::SEGA_GAME_GEAR:
    return std::make_unique<SmsCart>(Cart::Config{
        .info = info,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      });
  case Emulator::SEGA_GENESIS:
  case Emulator::SEGA_MEGA_DRIVE:
    return std::make_unique<GenesisCart>(Cart::Config{
        .info = info,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      });
  case Emulator::MSX:
    return std::make_unique<MsxCart>(Cart::Config{
        .info = info,
        .copy_romdata = false,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      });
  case Emulator::DOOM:
    return std::make_unique<DoomCart>(Cart::Config{
        .info = info,
        .copy_romdata = false,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      });
  case Emulator::DARK_FORCES:
    return std::make_unique<DarkForcesCart>(Cart::Config{
        .info = info,
        .copy_romdata = false,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      });
  case Emulator::PICO8:
    return std::make_unique<Pico8Cart>(Cart::Config{
        .info = info,
        .copy_romdata = false,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      });
  default:
    error = "This firmware has no emulator for it.";
    return nullptr;
  }
}
