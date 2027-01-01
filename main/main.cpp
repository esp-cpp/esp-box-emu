#include <sdkconfig.h>
#if CONFIG_ESP_TASK_WDT_EN
#include <esp_task_wdt.h>
#endif

#include <chrono>
#include <memory>
#include <thread>
#include <vector>
#include <stdio.h>

#include "logger.hpp"
#include "task_monitor.hpp"
#include "timer.hpp"

#include "boot_guard.hpp"
#include "box-emu.hpp"
#include "carts.hpp"
#include "devlink.hpp"
#include "gui.hpp"
#include "remote_control.hpp"
#include "settings.hpp"
#include "memory_census.hpp"
#include "rom_info.hpp"
#include "statistics.hpp"
#include "system_info.hpp"

#if CONFIG_HEAP_TRACING_STANDALONE
// Leak hunting (a local sdkconfig with CONFIG_HEAP_TRACING_STANDALONE=y): every
// allocation a cart's lifetime leaves behind, with its callers, is dumped after
// the quit census. The records live in PSRAM, allocated once at boot.
#include <esp_heap_trace.h>
static constexpr size_t kHeapTraceRecords = 1000;
#endif

using namespace std::chrono_literals;

// A firmware update over USB (DevLink's OTA service, or the restart into the
// updater on a box still on the older partition table), as the launcher's
// update screen shows it
static Gui::UpdateView update_view(const UpdateStatus &u) {
  using Stage = UpdateStatus::Stage;
  static constexpr const char *kTitle = "Updating firmware";
  static constexpr const char *kKeep = "Keep the USB cable connected. The box restarts into the new firmware once it is in.";
  switch (u.stage) {
  case Stage::PREPARING:
    return {.title = kTitle, .status = "Preparing...", .detail = kKeep, .percent = 0, .timeout_s = 90};
  case Stage::WRITING:
    return {.title = kTitle,
            .status = fmt::format("{}%   ({} of {} KB)", u.percent(), u.written / 1024, u.total / 1024),
            .detail = kKeep,
            .percent = u.percent(),
            .timeout_s = 20};
  case Stage::VERIFYING:
    return {.title = kTitle, .status = "Checking the new firmware...", .detail = kKeep, .percent = 100, .timeout_s = 60};
  case Stage::RESTARTING:
    return {.title = kTitle, .status = "Done: restarting into it...", .percent = 100, .timeout_s = 30};
  case Stage::FAILED:
    return {.title = "Update failed", .status = u.message, .detail = "The firmware was not changed.", .failed = true};
  case Stage::TO_UPDATER:
    return {.title = kTitle,
            .status = "Restarting into the updater...",
            .detail = "Keep the box connected to the PC: the updater takes the new firmware and restarts into it."};
  case Stage::NONE:
    break;
  }
  return {};
}

// The game list is read from the card, some of it file by file: for a large
// collection longer than a stage of the start may take (boot_guard.hpp)
extern "C" void rom_info_progress(void) { boot_guard::progress(); }
// (it lists the games of the cores this firmware ships, and of those on the card)
extern "C" bool rom_info_ships(const char *core) { return ships_core(core); }
// A restart is about to wait for the display (emulink's, for an update)
extern "C" void emulink_restarting(void) { boot_guard::arm(10000); }

extern "C" void app_main(void) {
  boot_guard::begin(); // (a start takes a few seconds)
  espp::Logger logger({.tag = "esp-box-emu", .level = espp::Logger::Verbosity::INFO});
  logger.info("Bootup");
  // Why did we boot? A hang that ends in a silent hard reset (no panic output)
  // is a watchdog, a brownout or a power glitch, and this is the only place
  // that distinguishes them from a crash.
  fmt::print("[boot] reset reason: {}\n",
             espp::SystemInfo::reset_reason_name(espp::SystemInfo::reset_reason()));
#if CONFIG_ESP_TASK_WDT_EN
  // Diagnostic (local sdkconfig only): watch the main task so a silent hang
  // prints its backtrace after the timeout. Fed from Cart::run() and the menu
  // wait loop, never from the cores' own tasks.
  esp_task_wdt_add(nullptr);
#endif

  // initialize the hardware abstraction layer
  BoxEmu &emu = BoxEmu::get();
  logger.info("Box Emu version: {}", emu.version());

  // initialize
  if (!emu.initialize_box()) {
    logger.error("Failed to initialize box!");
    return;
  }

  // (a large card without a free count has its whole table read)
  boot_guard::progress(180000);
  if (!emu.initialize_sdcard()) {
    logger.warn("Failed to initialize SD card!");
    logger.warn("This may happen if the SD card is not inserted.");
  }
  boot_guard::progress();
  // the game cores' code is on the card (components/core_overlay)
  core_overlay_report();
  // the composite USB device on the USB-C port: the console moves to its CDC
  // port, the link services get its vendor interface, the uSD card its drive
  // function (the card stays ours until handed over)
  const bool usb_up = emu.initialize_usb_device();
  if (!usb_up) {
    logger.warn("USB composite device not available (console stays on USB-Serial-JTAG)");
  }


  if (!emu.initialize_memory()) {
    logger.error("Failed to initialize memory!");
    return;
  }

  if (!emu.initialize_gamepad()) {
    logger.warn("Failed to initialize gamepad!");
    logger.warn("This may happen if the gamepad is not connected.");
  }

  if (!emu.initialize_battery()) {
    logger.warn("Failed to initialize battery!");
    logger.warn("This may happen if the battery is not connected.");
  }

  if (!emu.initialize_video()) {
    logger.error("Failed to initialize video!");
    return;
  }

  if (!emu.initialize_haptics()) {
    logger.warn("Failed to initialize haptics!");
    logger.warn("This may happen if the gamepad is not connected.");
  }

  // the settings kept on the SD card (volume, brightness, video scaling,
  // haptics, the last game and its save slots); the first boot writes the
  // defaults
  {
    Settings defaults;
    defaults.volume = static_cast<uint8_t>(emu.volume());
    defaults.muted = emu.is_muted();
    defaults.brightness = static_cast<uint8_t>(emu.brightness());
    defaults.video_setting = static_cast<uint8_t>(emu.video_setting());
    auto &settings = AppSettings::get();
    settings.init(std::string(BoxEmu::mount_point) + "/settings.bin", defaults);
    const Settings s = settings.get_settings();
    emu.volume(s.volume);
    emu.mute(s.muted);
    emu.brightness(std::max<int>(10, s.brightness));
    emu.video_setting(static_cast<VideoSetting>(std::min<int>(s.video_setting, 2)));
    logger.info("settings: volume {}{}, brightness {}, video {}, resume {}, haptic {}, genesis cpu {}%, last game '{}'",
                s.volume, s.muted ? " (muted)" : "", s.brightness, s.video_setting, s.resume_last_save,
                s.haptic_waveform, s.genesis_cpu_percent, s.last_rom);
  }

  logger.info("initializing gui...");

  auto display = BoxEmu::Bsp::get().display();

  // initialize the gui. (Not on this stack: it is 19 KB, most of it the box art's
  // decoder, and the stack is internal RAM, which the games need)
  const auto gui_memory = std::make_unique<Gui>(Gui::Config{
      .play_haptic = [&emu]() { emu.play_haptic_effect(); },
      .set_waveform = [&emu](uint8_t waveform) { emu.set_haptic_effect(waveform); },
      .save_dir = Cart::save_dir(),
      .log_level = espp::Logger::Verbosity::WARN
    });
  Gui &gui = *gui_memory;

  // the USB link's services (core dump, system, monitor) and the test control
  // (see tools/emulink); its requests for the launcher / the game run here, on
  // the main loop, through main_queue. A firmware update's progress goes on
  // the screen (RemoteControl keeps it from writing the flash while a game runs).
  MainQueue main_queue;
  DevLink::set_update_listener([&gui](const UpdateStatus &u) {
    if (u.stage == UpdateStatus::Stage::NONE) gui.hide_update();
    else gui.show_update(update_view(u));
  });
  RemoteControl control(gui, main_queue);
  DevLink devlink({.device_name = "ESP-Box-Emu", .firmware = esp_app_get_description()->version});
  devlink.register_module(control);
  {
    // where this firmware's core files go and which it needs, for the link's
    // hosts to check the card and copy them there
    char dir[48];
    std::vector<std::pair<std::string, uint32_t>> files;
    const int n = core_overlay_core_files(dir, sizeof dir);
    const char *core;
    unsigned size;
    for (int i = 0; i < n && core_overlay_core_file(i, &core, &size); i++) {
      files.emplace_back(std::string(core) + ".bin", size);
    }
    control.set_core_files(dir, files);
    // and the emulator-SDK core files it ships: in the shared folder, kept
    // across updates (a host copies the build's where the card's differs)
    control.set_shared_core_files(shared_core_folder(), sdk_core_files());
  }
  // up and running: an update that got this far is good (else the bootloader
  // rolls back to the previous firmware on the next reset)
  // (not without USB: no other update could come in to fix that)
  if (usb_up) DevLink::mark_app_valid();
  if (boot_guard::started() != ESP_OK) {
    logger.warn("restarts are not watched: no room for the shutdown handler");
  }

  {
    // (the GUI's LVGL task is already running: this sets a label)
    std::lock_guard<std::recursive_mutex> lk(BoxEmu::lvgl_mutex());
    gui.set_haptic_waveform(AppSettings::get().get_settings().haptic_waveform);
  }
  AppSettings::get().save(); // set_haptic_waveform() above marks it changed

  print_mem_census("boot");
  print_mem_blocks("boot", 2048);
#if CONFIG_HEAP_TRACING_STANDALONE
  if (auto *records = static_cast<heap_trace_record_t *>(
          heap_caps_calloc(kHeapTraceRecords, sizeof(heap_trace_record_t), MALLOC_CAP_SPIRAM))) {
    heap_trace_init_standalone(records, kHeapTraceRecords);
  }
#endif

  // set the task priority (for main) to high
  vTaskPrioritySet(nullptr, 20);

  // why the last game did not start, for the launcher
  std::string launch_error;

  // main loop
  while (true) {
    // reset gui ready to play and user_quit
    gui.ready_to_play(false);
    while (!gui.ready_to_play()) {
      std::this_thread::sleep_for(50ms);
      // settings changed in the GUI are written once the changes stop (not
      // while the PC has the card; the GUI hands it over under this lock)
      {
        std::lock_guard<std::recursive_mutex> lk(BoxEmu::lvgl_mutex());
        if (!emu.usb_msc_host_has_card()) AppSettings::get().save_if_idle();
      }
      main_queue.poll();
#if CONFIG_ESP_TASK_WDT_EN
      esp_task_wdt_reset();
#endif
    }

    // have broken out of the loop, let the user know we're processing...
    emu.set_haptic_effect(gui.get_haptic_waveform());
    emu.play_haptic_effect();

    gui.pause();

    auto maybe_selected_rom = gui.get_selected_rom();
    if (maybe_selected_rom.has_value()) {
      auto selected_rom = maybe_selected_rom.value();
      logger.info("Selected rom:\n\t{}", selected_rom);
      AppSettings::get().modify([&](Settings &s) { s.last_rom = selected_rom.rom_path; });
      AppSettings::get().save();

      // Memory census around the cart's lifetime: "menu" is the baseline,
      // "launch" shows what the core took (and where its big buffers landed,
      // see the per-core [.. mem] lines), and "quit" is diffed against the
      // baseline so a leak or fragmentation across a play cycle shows up as a
      // non-zero delta.
      const MemSnapshot menu_mem = print_mem_census("menu");
#if CONFIG_HEAP_TRACING_STANDALONE
      heap_trace_start(HEAP_TRACE_LEAKS);
#endif

      // Cart handles platform specific code, state management, etc.
      {
        std::string error;
        // (nobody there to answer the pause menu: a launch over USB)
        const bool host_launch = control.take_host_launch();
        std::unique_ptr<Cart> cart(make_cart(selected_rom, display, error));
        if (cart) {
          control.set_cart(cart.get());
          // start from the save state this game was last saved to / loaded from
          if (AppSettings::get().get_settings().resume_last_save) {
            if (const auto slot = AppSettings::get().last_slot(selected_rom.rom_path)) {
              cart->resume_from_slot(*slot, host_launch);
            }
          }
          print_mem_census("launch", &menu_mem);
          print_mem_blocks("launch", 4096);
          while (cart->run())
            main_queue.poll();
          control.set_cart(nullptr);
        } else {
          // shown once the launcher is back, and reported to the USB link
          // (emulink launch fails with it instead of waiting for the game)
          launch_error = fmt::format("{} did not start. {}", selected_rom.name, error);
          logger.error("Failed to create cart! {}", launch_error);
          control.set_launch_error(launch_error);
        }
      }
      // the core's code out of PSRAM (components/core_overlay), with its cart gone
      core_overlay_unload();
      // Only the task lines matter here (stack high-water marks after a full
      // play session); the block threshold is set so no block line prints.
      // The census goes last so its `[mem] delta phase=quit` line marks the
      // end of a run for tools/serial_capture.py --until.
      print_mem_blocks("quit", SIZE_MAX);
#if CONFIG_HEAP_TRACING_STANDALONE
      heap_trace_stop();
      {
        // (heap_trace_dump() prints to the UART only)
        size_t leaked = 0;
        const size_t count = heap_trace_get_count();
        for (size_t i = 0; i < count; i++) {
          heap_trace_record_t r;
          if (heap_trace_get(i, &r) != ESP_OK || !r.address) continue;
          leaked += r.size;
          std::string callers;
          for (auto *pc : r.alloced_by) {
            if (pc) callers += fmt::format(" {}", pc);
          }
          fmt::print("[leak] {} B at {}{}:{}\n", r.size, r.address,
                     esp_ptr_external_ram(r.address) ? " (PSRAM)" : "", callers);
        }
        fmt::print("[leak] total {} B in {} blocks\n", leaked, count);
      }
#endif
      print_mem_census("quit", &menu_mem);
    } else {
      logger.error("Invalid rom selected!");
    }

    // volume / brightness / video scaling may have changed in the pause menu
    // or with the volume buttons
    AppSettings::get().modify([&](Settings &s) {
      s.volume = static_cast<uint8_t>(emu.volume());
      s.muted = emu.is_muted();
      s.brightness = static_cast<uint8_t>(emu.brightness());
      s.video_setting = static_cast<uint8_t>(emu.video_setting());
    });
    AppSettings::get().save();

    // print the frame statistics from the previous run
    print_statistics();

    logger.info("Done playing, resuming gui...");

    logger.debug("Task table:\n{}", espp::TaskMonitor::get_latest_info_table());

    gui.resume();
    if (!launch_error.empty()) {
      gui.show_notice(launch_error);
      launch_error.clear();
    }
    display->force_refresh();
  }
}
