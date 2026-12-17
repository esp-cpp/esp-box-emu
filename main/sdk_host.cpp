// The emulator SDK's firmware services (emu/sdk.hpp: what a core file calls)
// that are the board's: video, audio, input, stats, the scratch pool,
// host::unlocked (emu-sdk's host/services.cpp has the rest)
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
// (the core's frame: touch() maps fingers into it)
static std::atomic<uint32_t> s_frame_width{320}, s_frame_height{240};
void native_size(uint32_t width, uint32_t height, int32_t pitch) noexcept {
  s_frame_width = width;
  s_frame_height = height;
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
bool muted() noexcept { return BoxEmu::get().is_muted(); }
} // namespace audio

namespace input {
namespace {
Buttons to_buttons(const GamepadState &s) {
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
} // namespace
Buttons buttons() noexcept { return to_buttons(BoxEmu::get().gamepad_state()); }
// (1.4: what was pressed since the last call too, latched where the inputs
// arrive)
Buttons buttons_latched() noexcept { return to_buttons(BoxEmu::get().gamepad_state_latched()); }
// (1.5: a finger as a pointer, in the core's frame; the box has no touch
// gamepad, so nothing to skip or turn off)
Touch touch(bool skip_gamepad) noexcept {
  auto &box = BoxEmu::get();
  const auto finger = box.touch_pointer(skip_gamepad);
  if (finger.fingers == 0) {
    return {};
  }
  const auto [x, y] = box.screen_to_frame(finger.x, finger.y, static_cast<int>(video::s_frame_width.load()),
                                          static_cast<int>(video::s_frame_height.load()));
  return {finger.fingers, 0, static_cast<int16_t>(x), static_cast<int16_t>(y)};
}
Buttons touch_buttons() noexcept { return {0}; }
void touch_pointer_only(bool) noexcept {}
// (1.2: the DRV2605's library effects, as Doom plays them)
void haptic(uint32_t effect) noexcept { BoxEmu::get().play_haptic_effect(static_cast<int>(effect)); }
} // namespace input


namespace memory {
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


namespace host {
void unlocked(bool unlocked) noexcept { BoxEmu::get().unlocked(unlocked); }
} // namespace host

} // namespace v1
} // namespace emu::sdk
