#pragma once

#include <string>
#include <utility>
#include <vector>

#include "emu-ui/rows.hpp"
#include "emu/core_settings.hpp"

#include "box-emu.hpp"

/// Where the emulator-SDK core `name` keeps its settings' values on the
/// card (emu/core_settings.hpp): one file per core, kept across firmware
/// updates (outside the firmware's folder of core files)
inline std::string core_settings_path(const char *name) {
  return std::string(BoxEmu::mount_point) + "/core_settings/" + name + ".txt";
}

/// The loaded emulator-SDK core's own settings (CoreInfo::settings) as
/// pause-menu rows; none when no core's settings are open
inline std::vector<emu_ui::Row> sdk_core_setting_rows() {
  namespace cs = emu::sdk::core_settings;
  using K = emu_ui::Row::Kind;
  using Kind = emu::sdk::settings::Kind;
  std::vector<emu_ui::Row> rows;
  for (size_t i = 0; i < cs::count(); i++) {
    const emu::sdk::settings::Setting *s = cs::setting(i);
    emu_ui::Row row{.label = s->label ? s->label : s->key,
                    .get = [i] { return static_cast<int>(cs::value(i)); },
                    .set = [i](int v) { cs::set(i, v); },
                    .symbol = LV_SYMBOL_SETTINGS};
    switch (s->kind) {
    case Kind::Choice:
      row.kind = K::CHOICE;
      for (uint32_t c = 0; c < s->choice_count; c++) {
        row.choices.emplace_back(s->choices && s->choices[c] ? s->choices[c] : "?");
      }
      break;
    case Kind::Toggle:
      row.kind = K::TOGGLE;
      break;
    case Kind::Number:
      row.kind = K::NUMBER;
      row.min = s->min;
      row.max = s->max;
      row.step = s->step > 0 ? s->step : 1;
      break;
    default:
      continue; // (a kind from a newer SDK)
    }
    rows.push_back(std::move(row));
  }
  return rows;
}
