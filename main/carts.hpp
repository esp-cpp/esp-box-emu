#pragma once

#include <cstring>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

#include "esp_app_desc.h"

#include "core_overlay.h"
#include "display.hpp"

#include "sdk_cart.hpp"
#include "sdk_settings.hpp"
#include "settings.hpp"

// The code overlay member (components/core_overlay) of a platform's core.
inline const char *overlay_core(Emulator platform) {
  switch (platform) {
  default:
    return nullptr;
  }
}

// The sizes of the emulator-SDK core files this firmware ships (absolute
// symbols from the link: emu-sdk's emu_sdk_ship_cores)
extern "C" const char emu_sdk_core_size_nes[];
extern "C" const char emu_sdk_core_size_genesis[];
extern "C" const char emu_sdk_core_size_gb[];
extern "C" const char emu_sdk_core_size_gbc[];
extern "C" const char emu_sdk_core_size_sms[];
extern "C" const char emu_sdk_core_size_gg[];
extern "C" const char emu_sdk_core_size_msx[];
extern "C" const char emu_sdk_core_size_doom[];
extern "C" const char emu_sdk_core_size_pico8[];
extern "C" const char emu_sdk_core_size_darkforces[];

/// The emulator-SDK core files this firmware ships: {core, file size}. They
/// go in the shared folder of core files (shared_core_folder()), where the
/// link's hosts copy a build's where the card's differs.
inline std::vector<std::pair<std::string, uint32_t>> sdk_core_files() {
  return {
#if defined(ENABLE_NES)
      {"nes", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_nes))},
#endif
#if defined(ENABLE_GENESIS)
      {"genesis", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_genesis))},
#endif
#if defined(ENABLE_GBC)
      {"gb", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_gb))},
      {"gbc", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_gbc))},
#endif
#if defined(ENABLE_SMS)
      {"sms", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_sms))},
      {"gg", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_gg))},
#endif
#if defined(ENABLE_MSX)
      {"msx", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_msx))},
#endif
#if defined(ENABLE_DOOM)
      {"doom", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_doom))},
#endif
#if defined(ENABLE_PICO8)
      {"pico8", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_pico8))},
#endif
#if defined(ENABLE_DARKFORCES)
      {"darkforces", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_darkforces))},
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

/// A setting this firmware kept itself before a core had it, carried over to
/// the core's the first time (afterwards the core's is the one): the
/// launcher's Genesis 68000 clock (settings.bin), now the Genesis core's
/// "cpu_clock" in its pause menu
inline void carry_over_settings(const emu::sdk::CoreInfo &info) {
  namespace cs = emu::sdk::core_settings;
  if (strcmp(info.name, "genesis") != 0) {
    return;
  }
  for (size_t i = 0; i < cs::count(); i++) {
    if (strcmp(cs::setting(i)->key, "cpu_clock") == 0 && !cs::stored(i)) {
      cs::set(i, Settings::genesis_cpu_choice(AppSettings::get().get_settings().genesis_cpu_percent) > 100 ? 1 : 0);
      cs::changed(); // (the core reads it at start)
    }
  }
}

/// The shared folder of core files on the card: /sdcard/cores, the parent of
/// the builds' own folders. Emulator-SDK core files (<core>.core) run on any
/// firmware with the SDK, so they stay there across updates; the hosts only
/// delete the other builds' folders.
inline std::string shared_core_folder() { return std::string(BoxEmu::mount_point) + "/cores"; }

/// The cart of the emulator-SDK core file <core>.core in the shared core
/// folder (sdk_cart.hpp), or nullptr with `error` set
inline std::unique_ptr<Cart> make_sdk_cart(const char *core, const Cart::Config &config, std::string &error) {
  char path[64], why[200];
  snprintf(path, sizeof path, "%s/%s.core", shared_core_folder().c_str(), core);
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
  // (1.7: a core's per-game settings are the game's, by its ROM file's name)
  const std::string rom_path = config.info.rom_path;
  const std::string game = rom_path.substr(rom_path.rfind('/') + 1);
  emu::sdk::core_settings::open(*info, core_settings_path(info->name).c_str(), game.c_str());
  carry_over_settings(*info);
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
  if (info.platform == Emulator::SEGA_GENESIS || info.platform == Emulator::SEGA_MEGA_DRIVE) {
    return make_sdk_cart("genesis", Cart::Config{
        .info = info,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      }, error);
  }
  // (one emulator each, a core file per console: gb / gbc, sms / gg)
  if (const char *core = info.platform == Emulator::GAMEBOY              ? "gb"
                         : info.platform == Emulator::GAMEBOY_COLOR      ? "gbc"
                         : info.platform == Emulator::SEGA_MASTER_SYSTEM ? "sms"
                         : info.platform == Emulator::SEGA_GAME_GEAR     ? "gg"
                                                                         : nullptr) {
    return make_sdk_cart(core, Cart::Config{
        .info = info,
        .display = display,
        .verbosity = espp::Logger::Verbosity::WARN
      }, error);
  }
  // (they read their own files: the 4 MB buffer for game files is the core's
  // scratch block, LaunchInfo::scratch)
  if (info.platform == Emulator::MSX || info.platform == Emulator::DOOM || info.platform == Emulator::PICO8 ||
      info.platform == Emulator::DARK_FORCES) {
    return make_sdk_cart(info.platform == Emulator::MSX     ? "msx"
                         : info.platform == Emulator::DOOM  ? "doom"
                         : info.platform == Emulator::PICO8 ? "pico8"
                                                            : "darkforces",
                         Cart::Config{
        .info = info,
        .copy_romdata = false,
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
  default:
    error = "This firmware has no emulator for it.";
    return nullptr;
  }
}
