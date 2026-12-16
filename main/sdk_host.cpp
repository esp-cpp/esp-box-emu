// The emulator SDK's firmware services (emu/sdk.hpp: what a core file calls)
// on the ESP-Box, and their export table (emu-sdk's cmake/emu_host.cmake).
// Plain forwarding to the firmware's own APIs: none of their types reach a
// core, so they can change freely.
#include <atomic>
#include <cstdarg>
#include <cstdio>

#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "box-emu.hpp"
#include "emu/sdk.hpp"
#include "shared_memory.h"
#include "statistics.hpp"

// the frames the running core has run: it reports each one's time
// (stats::frame_time), and SdkCart::game_frames() gives the count to the link
std::atomic<uint32_t> g_sdk_core_frames{0};

namespace emu::sdk {
inline namespace v1 {

namespace video {
uint8_t *frame_buffer(uint32_t index) noexcept {
  auto &box = BoxEmu::get();
  return index == 0 ? box.frame_buffer0() : index == 1 ? box.frame_buffer1() : nullptr;
}
void native_size(uint32_t width, uint32_t height, int32_t pitch) noexcept {
  BoxEmu::get().native_size(width, height, pitch);
}
void palette(const uint16_t *rgb565, uint32_t count) noexcept { BoxEmu::get().palette(rgb565, count); }
void push_frame(const void *frame) noexcept { BoxEmu::get().push_frame(frame); }
bool frame_slot_free() noexcept { return BoxEmu::get().frame_slot_free(); }
bool frame_in_use(const void *frame) noexcept { return BoxEmu::get().frame_in_use(frame); }
} // namespace video

namespace audio {
void sample_rate(uint32_t hz) noexcept { BoxEmu::get().audio_sample_rate(static_cast<int>(hz)); }
uint32_t play(const int16_t *stereo, uint32_t frames) noexcept {
  // (what fits in the playback buffer: it never waits)
  constexpr size_t frame_bytes = 2 * sizeof(int16_t);
  return BoxEmu::get().play_audio(reinterpret_cast<const uint8_t *>(stereo), frames * frame_bytes) / frame_bytes;
}
} // namespace audio

namespace input {
Buttons buttons() noexcept {
  const GamepadState s = BoxEmu::get().gamepad_state();
  using B = GamepadState::Button;
  uint32_t b = 0;
  const auto set = [&](B pressed, Button button) {
    if (s.is_pressed(pressed)) {
      b |= static_cast<uint32_t>(button);
    }
  };
  set(B::A, Button::A);
  set(B::B, Button::B);
  set(B::X, Button::X);
  set(B::Y, Button::Y);
  set(B::SELECT, Button::Select);
  set(B::START, Button::Start);
  set(B::UP, Button::Up);
  set(B::DOWN, Button::Down);
  set(B::LEFT, Button::Left);
  set(B::RIGHT, Button::Right);
  return {b};
}
} // namespace input

namespace timer {
int64_t now_us() noexcept { return esp_timer_get_time(); }
void sleep_us(uint32_t us) noexcept { usleep(us); }
} // namespace timer

namespace memory {
void *alloc(size_t bytes, Kind kind, size_t align) noexcept {
  uint32_t caps = MALLOC_CAP_8BIT;
  switch (kind) {
  case Kind::Psram:
    caps |= MALLOC_CAP_SPIRAM;
    break;
  case Kind::Internal:
    caps |= MALLOC_CAP_INTERNAL;
    break;
  case Kind::Dma:
    caps |= MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    break;
  case Kind::Any:
  default:
    break;
  }
  const auto get = [&](uint32_t c) {
    return align > 4 ? heap_caps_aligned_alloc(align, bytes, c) : heap_caps_malloc(bytes, c);
  };
  if (kind == Kind::Any) { // PSRAM first
    void *p = get(caps | MALLOC_CAP_SPIRAM);
    return p ? p : get(caps);
  }
  return get(caps);
}
void free(void *p) noexcept { heap_caps_free(p); }
void *pool_alloc(size_t bytes) noexcept { return shared_malloc(bytes); }
void pool_clear() noexcept { shared_mem_clear(); }
size_t pool_used() noexcept { return shared_num_bytes_allocated(); }
} // namespace memory

namespace stats {
void frame_time(uint64_t us) noexcept {
  update_frame_time(us);
  g_sdk_core_frames.fetch_add(1, std::memory_order_relaxed);
}
void reset() noexcept { reset_frame_time(); }
} // namespace stats

namespace console {
void vprint(Level level, const char *fmt, va_list args) noexcept {
  char line[256];
  vsnprintf(line, sizeof line, fmt, args);
  static constexpr char kLevel[] = "?EWID";
  const auto l = static_cast<uint32_t>(level);
  printf("[core/%c] %s\n", l < sizeof kLevel - 1 ? kLevel[l] : '?', line);
}
void print(Level level, const char *fmt, ...) noexcept {
  va_list args;
  va_start(args, fmt);
  vprint(level, fmt, args);
  va_end(args);
}
} // namespace console

namespace host {
uint32_t version() noexcept { return kVersion; }
void panic(const char *why) noexcept { esp_system_abort(why); }
void *std_stream(int fd) noexcept { return fd == 0 ? stdin : fd == 1 ? stdout : fd == 2 ? stderr : nullptr; }
} // namespace host

} // namespace v1
} // namespace emu::sdk
