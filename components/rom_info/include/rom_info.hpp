#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "format.hpp"
#include "emu/core_types.hpp"

/// Name, art and look of a console: its name is in the list's header, the short
/// one in a badge, its key names the art on the SD card
/// (boxart/consoles/<key>.jpg) and the launcher's look (emu_ui::console_style)
using ConsoleInfo = emu::sdk::ConsoleInfo;

/// The console a game is played as, in the order the game list shows them
/// (several cores can share one: the PC ports count as PC).
class Console {
public:
  Console(); ///< "Other"
  explicit Console(const ConsoleInfo &info); ///< (keeps a copy, for good)
  const ConsoleInfo *info() const { return info_; } ///< (never null, valid for good)
  bool operator==(const Console &o) const { return info_->key == o.info_->key; }
  bool operator<(const Console &o) const { return info_->order < o.info_->order; }

private:
  const ConsoleInfo *info_; // (one of each there was: rom_info.cpp)
};

/// What plays a game: a line of cores.csv, the table in this folder that is
/// built into the firmware, or of the one on the SD card, /sdcard/cores.csv.
/// The table is described in emu-sdk's emu/core_types.hpp.
class Platform {
public:
  Platform() = default; ///< nothing plays it
  explicit Platform(std::shared_ptr<const emu::sdk::CoreType> type) : type_(std::move(type)) {
    if (type_) console_ = Console(*type_->console);
  }
  /// The core's name (nes: cores/nes.core on the card), "" if nothing plays it
  const std::string &core() const;
  /// Whether the firmware reads the game's file for the core
  bool load() const { return type_ && type_->load; }
  Console console() const { return console_; }
  bool operator==(const Platform &o) const { return core() == o.core() && console() == o.console() && load() == o.load(); }

private:
  std::shared_ptr<const emu::sdk::CoreType> type_;
  Console console_;
};

struct RomInfo {
  std::string name;
  std::string boxart_path;
  std::string rom_path;
  Platform platform;
  bool operator==(const RomInfo &) const = default;
};

/// The console `platform` games are grouped under.
inline Console console_of(const Platform &platform) { return platform.console(); }
/// Name and key of `console`.
inline const ConsoleInfo &console_info(Console console) { return *console.info(); }

/// Parse the metadata csv (rom_path, boxart_path, name) relative to the SD
/// card's mount point. What plays a game is found by its file name, in the
/// two cores.csv. A game is left out if no line fits, or if its core is neither
/// one this firmware ships (rom_info_ships()) nor on the card.
std::vector<RomInfo> parse_metadata(const std::string &metadata_path);

/// A number that changes when parse_metadata() may give something else: when
/// one of its files changed, or the core files on the card. 0: there is no
/// metadata file.
uint32_t metadata_stamp(const std::string &metadata_path);

/// The application's: whether this firmware ships <core>.core (without it: no
/// core). Its games are listed even if the file is missing: starting one says
/// how to get it.
extern "C" bool rom_info_ships(const char *core);

template <> struct fmt::formatter<Platform> {
  constexpr auto parse(format_parse_context &ctx) const { return ctx.begin(); }
  template <typename FormatContext> auto format(const Platform &platform, FormatContext &ctx) const {
    return fmt::format_to(ctx.out(), "{}", platform.core());
  }
};

template <> struct fmt::formatter<RomInfo> {
  constexpr auto parse(format_parse_context &ctx) const { return ctx.begin(); }
  template <typename FormatContext> auto format(const RomInfo &info, FormatContext &ctx) const {
    return fmt::format_to(ctx.out(), "RomInfo {{ name: {}, boxart_path: {}, rom_path: {}, platform: {} }}\n",
                          info.name, info.boxart_path, info.rom_path, info.platform);
  }
};
