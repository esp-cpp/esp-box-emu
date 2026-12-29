#include "rom_info.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <list>
#include <map>
#include <mutex>
#include <string_view>
#include <sys/stat.h>

#include "box-emu.hpp"

// (what the application does not have: no progress to report, no core shipped)
extern "C" __attribute__((weak)) void rom_info_progress(void) {}
extern "C" __attribute__((weak)) bool rom_info_ships(const char *) { return false; }

// cores.csv, built in (this component's CMakeLists.txt)
extern "C" const char cores_csv[] asm("_binary_cores_csv_start");

namespace {

const std::string kCard = std::string(BoxEmu::mount_point) + "/";
const std::string kCardTable = kCard + "cores.csv"; // (next to metadata.csv)
const std::string kCores = kCard + "cores";         // (main/carts.hpp's shared_core_folder())
constexpr size_t kLongestTable = 32 * 1024;

std::string trim(const std::string &s) {
  const auto b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return "";
  return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

// some bytes of a file (CoreTypes::Read)
size_t read_at(const std::string &path, uint32_t offset, char *to, size_t size) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return 0;
  const size_t n = fseek(f, static_cast<long>(offset), SEEK_SET) == 0 ? fread(to, 1, size, f) : 0;
  fclose(f);
  return n;
}

// both tables
emu::sdk::CoreTypes core_types() {
  std::string card;
  if (struct stat st; stat(kCardTable.c_str(), &st) == 0) {
    card.resize(std::min<size_t>(st.st_size, kLongestTable));
    card.resize(read_at(kCardTable, 0, card.data(), card.size()));
    fmt::print("{}: {} bytes{}\n", kCardTable, card.size(),
               static_cast<size_t>(st.st_size) > kLongestTable ? ", the rest is too long" : "");
  }
  std::vector<std::string> notes;
  emu::sdk::CoreTypes types(cores_csv, card, &notes);
  for (const auto &note : notes) fmt::print("{}\n", note);
  return types;
}

// FNV-1a
void add_to(uint32_t &hash, const void *data, size_t size) {
  for (size_t i = 0; i < size; i++) hash = (hash ^ static_cast<const uint8_t *>(data)[i]) * 16777619u;
}

} // namespace

Console::Console() {
  static const ConsoleInfo other{"other", "Other", "Other", INT32_MAX};
  info_ = &other;
}

Console::Console(const ConsoleInfo &info) {
  // (the few there are, and what they were called before the card's table
  // changed: whoever has one can go on using it)
  static std::mutex mutex;
  static std::list<ConsoleInfo> consoles;
  std::lock_guard<std::mutex> lk(mutex);
  const auto it = std::find_if(consoles.begin(), consoles.end(), [&](const ConsoleInfo &c) {
    return c.key == info.key && c.name == info.name && c.short_name == info.short_name && c.order == info.order;
  });
  info_ = it != consoles.end() ? &*it : &consoles.emplace_back(info);
}

const std::string &Platform::core() const {
  static const std::string none;
  return type_ ? type_->core : none;
}

std::vector<RomInfo> parse_metadata(const std::string &metadata_path) {
  std::vector<RomInfo> infos;
  std::ifstream metadata(kCard + metadata_path, std::ios::in);
  if (!metadata.is_open()) {
    fmt::print("Couldn't load metadata file {}!\n", metadata_path);
    return infos;
  }
  const auto types = core_types();
  std::map<std::string, bool> cores; // (each looked for once)
  const auto there = [&](const std::string &core) {
    const auto [it, first] = cores.try_emplace(core, false);
    struct stat st;
    if (first) {
      const std::string file = kCores + "/" + core + ".core";
      it->second = rom_info_ships(core.c_str()) || stat(file.c_str(), &st) == 0;
      if (!it->second) fmt::print("There is no {}: its games are left out\n", file);
    }
    return it->second;
  };
  // csv: rom_path, boxart_path, name (name last since it may contain commas)
  std::string line;
  int rows = 0;
  while (std::getline(metadata, line)) {
    // (the list goes on: every few games, some of which are opened to see what
    // they are)
    if (++rows % 8 == 0) rom_info_progress();
    if (line.empty() || line[0] == '#') continue;
    const auto first = line.find(',');
    if (first == std::string::npos) continue;
    const auto second = std::min(line.find(',', first + 1), line.size()); // (no name: its line ends)
    std::string rom_path = kCard + trim(line.substr(0, first));
    Platform platform(types.find(rom_path, read_at, there));
    if (platform.core().empty()) continue;
    infos.push_back({.name = second < line.size() ? trim(line.substr(second + 1)) : "",
                     .boxart_path = kCard + trim(line.substr(first + 1, second - first - 1)),
                     .rom_path = std::move(rom_path),
                     .platform = std::move(platform)});
    fmt::print("{}", infos.back());
  }
  fmt::print("Loaded {} roms from metadata file {}\n", infos.size(), metadata_path);
  return infos;
}

uint32_t metadata_stamp(const std::string &metadata_path) {
  uint32_t hash = 2166136261u;
  struct stat st;
  if (stat((kCard + metadata_path).c_str(), &st) != 0) return 0;
  const auto file = [&] {
    const int64_t what[2] = {static_cast<int64_t>(st.st_mtime), static_cast<int64_t>(st.st_size)};
    add_to(hash, what, sizeof what);
  };
  file();
  if (stat(kCardTable.c_str(), &st) == 0) file();
  // (which cores there are: their names)
  if (DIR *dir = opendir(kCores.c_str())) {
    while (const dirent *e = readdir(dir)) add_to(hash, e->d_name, strlen(e->d_name) + 1);
    closedir(dir);
  }
  return hash ? hash : 1;
}
