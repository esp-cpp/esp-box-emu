#pragma once

#include <algorithm>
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
extern "C" const char emu_sdk_core_size_mgs[];
extern "C" const char emu_sdk_core_size_tpm[];

/// The emulator-SDK core files this firmware ships: {file name, size}. They
/// go in the shared folder of core files (shared_core_folder()), where the
/// link's hosts copy a build's where the card's differs.
inline std::vector<std::pair<std::string, uint32_t>> sdk_core_files() {
  return {
#if defined(ENABLE_NES)
      {"nes.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_nes))},
#endif
#if defined(ENABLE_GENESIS)
      {"genesis.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_genesis))},
#endif
#if defined(ENABLE_GBC)
      {"gb.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_gb))},
      {"gbc.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_gbc))},
#endif
#if defined(ENABLE_SMS)
      {"sms.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_sms))},
      {"gg.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_gg))},
#endif
#if defined(ENABLE_MSX)
      {"msx.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_msx))},
#endif
#if defined(ENABLE_DOOM)
      {"doom.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_doom))},
#endif
#if defined(ENABLE_PICO8)
      {"pico8.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_pico8))},
#endif
#if defined(ENABLE_DARKFORCES)
      {"darkforces.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_darkforces))},
#endif
#if defined(ENABLE_MGS)
      {"mgs.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_mgs))},
#endif
#if defined(ENABLE_TPM)
      {"tpm.core", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(emu_sdk_core_size_tpm))},
#endif
  };
}

/// Whether <core>.core is one of them
inline bool ships_core(const char *core) {
  const auto files = sdk_core_files();
  return std::any_of(files.begin(), files.end(), [&](const auto &file) { return file.first == std::string(core) + ".core"; });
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
inline std::unique_ptr<Cart> make_sdk_cart(const char *core, const Cart::Config &config, std::string &error,
                                           const SdkCart::Reasons &reasons = {}) {
  char path[64], why[200];
  snprintf(path, sizeof path, "%s/%s.core", shared_core_folder().c_str(), core);
  if (struct stat st; stat(path, &st) != 0) {
    // (as the code overlay's files: the hosts copy the build's)
    snprintf(why, sizeof why, "Its core file, %s, is not on the SD card.%s", path + strlen(BoxEmu::mount_point) + 1,
             ships_core(core) ? " An update with emulink or the web console copies this firmware's core files there." : "");
    error = why;
    return nullptr;
  }
  // (the buffer for game files is as large as it is)
  const size_t room = BoxEmu::get().romdata_size();
  if (struct stat st; config.copy_romdata && stat(config.info.rom_path.c_str(), &st) == 0 && static_cast<size_t>(st.st_size) > room) {
    snprintf(why, sizeof why, "The game is too large: %.1f MB, and there is room for %u MB.", st.st_size / 1048576.0,
             static_cast<unsigned>(room / 1048576));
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
    error = cart->start_error(reasons);
    return nullptr; // (its destructor unloads the core)
  }
  return cart;
}

/// The cart that plays `info`'s game, or nullptr with `error` set to why it
/// cannot start (a sentence or two for the player).
std::unique_ptr<Cart> make_cart(const RomInfo& info, std::shared_ptr<espp::Display<lv_color16_t>> display,
                                std::string &error) {
  // (what plays it, cores.csv said: rom_info's parse_metadata(). A core that
  // reads its own files gets the 4 MB buffer for game files as its scratch
  // block, LaunchInfo::scratch)
  const std::string &core = info.platform.core();
  if (core.empty()) {
    error = "Nothing on this device plays it.";
    return nullptr;
  }
  SdkCart::Reasons reasons{};
  if (core == "tpm") {
    reasons = {.not_found = "It needs your disc: copy its image (the .bin) to the game's folder on the SD card.",
               .unsupported = "Its disc image is not the one it needs: the USA version, Rev 1, a .bin of 2352-byte sectors."};
  }
  return make_sdk_cart(core.c_str(), Cart::Config{
      .info = info,
      .copy_romdata = info.platform.load(),
      .display = display,
      .verbosity = espp::Logger::Verbosity::WARN
    }, error, reasons);
}
