// The ESP-Box-Emu updater (the ota_1 slot). The emulator app (ota_0) runs its
// code from PSRAM (SPIRAM_FETCH_INSTRUCTIONS), and writing the flash from it
// corrupts its PSRAM heap; instead an update reboots into this small app (no
// PSRAM), which serves the espp OTA protocol on the USB-C port's vendor
// interface, writes the new emulator into ota_0 and boots it (the OTA service
// restarts after FINISH). The same scheme as tab5-emu's updater.
//
// Booted with no update to take (e.g. ENTER_UPDATER and then nothing), it
// boots the emulator again after kIdleTimeout. If the emulator image is not
// usable (a failed update, or one that rolled back here) it waits for one;
// so it does after an update started (its slot is partly written), saying
// so once nothing comes for kStallTimeout.
//
// The box's screen says what it is doing (screen.hpp: no LVGL here): waiting
// for the image, its progress, the check, and what failed.
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

#include <esp_app_desc.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <hal/usb_serial_jtag_ll.h>
#include <soc/rtc_cntl_struct.h>

#include "dispatcher_worker.hpp"
#include "logger.hpp"
#include "ota.hpp"
#include "ota_service.hpp"
#include "system_service.hpp"
#include "usb_device.hpp"

#include "screen.hpp"

using namespace std::chrono_literals;

static constexpr auto kIdleTimeout = 90s;
/// an update that started and then had nothing from the PC for this long
/// stopped (its host gone): the screen says so (the wait goes on)
static constexpr auto kStallTimeout = 30s;

// Before a reboot into the ROM download mode: the S3's one internal USB PHY
// is muxed to the OTG controller (TinyUSB) by an RTC-domain register that
// survives the reset; give it back to USB-Serial-JTAG (see the emulator's
// BoxEmu::usb_prepare_for_rom_download()).
static void usb_phy_to_serial_jtag() {
  usb_serial_jtag_ll_phy_enable_external(false);
  RTCCNTL.usb_conf.sw_usb_phy_sel = 0;
  RTCCNTL.usb_conf.sw_hw_usb_phy_sel = 0;
}

static const esp_partition_t *emulator_partition() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
}

// Whether ota_0 holds an app that can boot (a valid image that did not fail
// its verification after an update).
static bool emulator_bootable() {
  const auto *p = emulator_partition();
  if (!p) return false;
  esp_app_desc_t desc;
  if (esp_ota_get_partition_description(p, &desc) != ESP_OK) return false;
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(p, &state) == ESP_OK &&
      (state == ESP_OTA_IMG_INVALID || state == ESP_OTA_IMG_ABORTED)) {
    return false;
  }
  return true;
}

// The same, with the whole image checked (as the boot does): an update that
// stopped part way can leave a header that reads fine.
static bool emulator_startable() {
  if (!emulator_bootable()) return false;
  const auto *p = emulator_partition();
  const esp_partition_pos_t pos = {.offset = p->address, .size = p->size};
  esp_image_metadata_t metadata = {};
  return esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &metadata) == ESP_OK;
}

static constexpr const char *kTitle = "Updating firmware";
static constexpr const char *kKeep = "Keep the box connected to the PC: it restarts into the new firmware when done.";

// The OTA service with its progress on the screen. Its requests run with the
// screen's lock held (no drawing while the flash is written), and what each
// one did is read from its reply.
class ShownOta {
public:
  ShownOta(espp::Ota &ota, Screen &screen, std::function<void(std::span<const uint8_t>)> send)
      : ota_(ota)
      , screen_(screen)
      , send_(std::move(send))
      , service_(ota, {.send = [this](std::span<const uint8_t> frame) { on_reply(frame); },
                       .restart_delay = std::chrono::milliseconds(1000),
                       .on_update_finished = [this] { finished_ = true; },
                       .log_level = espp::Logger::Verbosity::INFO}) {}

  uint8_t module_id() const { return service_.module_id(); }
  espp::DispatcherModuleInfo module_info() const { return service_.module_info(); }

  void handle(const espp::stream_frame::Frame &frame) {
    if (frame.module != module_id() || frame.is_reply()) return;
    using T = espp::OtaService::MessageType;
    const auto type = static_cast<T>(frame.type);
    const bool had_session = ota_.session_active();
    if (restarting_ && (type == T::Begin || type == T::Data || type == T::Finish || type == T::MarkValid ||
                        type == T::MarkInvalid)) {
      // the slot a BEGIN would erase is the one that boots now
      send_(espp::detail::ota_stream::make_error(static_cast<uint32_t>(std::errc::operation_not_permitted),
                                                 "refused: the box is about to restart into its new firmware",
                                                 module_id()));
      return;
    }
    if (type == T::Begin) {
      screen_.show({.title = kTitle, .status = "Preparing...", .detail = kKeep, .percent = 0});
    } else if (type == T::Finish && had_session) {
      screen_.show({.title = kTitle, .status = "Checking the new firmware...", .detail = kKeep, .percent = 100});
    }
    ok_ = false;
    code_ = 0;
    error_.clear();
    finished_ = false;
    {
      std::lock_guard<std::mutex> lk(screen_.lock());
      service_.handle(frame);
    }
    const size_t written = ota_.bytes_written(), total = ota_.image_size();
    switch (type) {
    case T::Begin:
      stale_abort_ = false;
      if (ok_) {
        shown_percent_ = -1;
        show_progress(written, total);
      } else if (code_ == static_cast<uint32_t>(std::errc::device_or_resource_busy)) {
        // a session an earlier host left: it aborts that and begins again
        stale_abort_ = true;
      } else {
        failed(error_);
      }
      break;
    case T::Data:
      if (ok_) show_progress(written, total);
      else if (had_session) failed(error_);
      break;
    case T::Finish:
      if (finished_) {
        restarting_ = true;
        screen_.show({.title = kTitle, .status = "Done: restarting into the new firmware...", .percent = 100});
      } else if (had_session) {
        failed(error_);
      }
      break;
    case T::Abort:
      // an update its host stopped, from BEGIN on (not the cleanup of a
      // session an earlier host left, before a new BEGIN)
      if (had_session && !stale_abort_) failed("The update was cancelled.");
      stale_abort_ = false;
      break;
    default:
      break;
    }
  }

  void on_rx_overflow() {
    if (service_.on_rx_overflow()) failed("Bytes from the PC were lost: the update stopped.");
  }

protected:
  void on_reply(std::span<const uint8_t> frame) {
    espp::stream_frame::StreamParser parser;
    for (const auto &f : parser.feed(frame)) {
      using T = espp::OtaService::MessageType;
      if (f.type == static_cast<uint8_t>(T::Ok)) {
        ok_ = true;
      } else if (f.type == static_cast<uint8_t>(T::Error)) {
        const auto info = espp::detail::ota_stream::parse_error(f);
        code_ = info ? info->code : 0;
        error_ = info ? info->message : "unknown error";
      }
    }
    send_(frame);
  }

  void show_progress(size_t written, size_t total) {
    const int percent = total ? static_cast<int>(uint64_t(written) * 100 / total) : 0;
    // (going on after a pause that the screen called a stop: all of it again)
    const bool redraw = screen_.failed();
    if (percent == shown_percent_ && !redraw) return;
    shown_percent_ = percent;
    const auto status = fmt::format("{}%   ({} of {} KB)", percent, written / 1024, total / 1024);
    if (redraw) screen_.show({.title = kTitle, .status = status, .detail = kKeep, .percent = percent});
    else screen_.progress(percent, status);
  }

  void failed(const std::string &why) {
    // (BEGIN erases the emulator's slot: after it, only the image itself says
    // whether there is still one to start)
    screen_.show({.title = "Update failed",
                  .status = why,
                  .detail = emulator_startable()
                                ? "The emulator on the box can still start. Send the update again (emulink ota, or "
                                  "the web console)."
                                : "The emulator cannot start until an update is done: send it again (emulink ota, "
                                  "or the web console).",
                  .failed = true});
  }

  espp::Ota &ota_;
  Screen &screen_;
  std::function<void(std::span<const uint8_t>)> send_;
  espp::OtaService service_;
  // (the link's task only: the requests and their replies)
  bool ok_{false};
  uint32_t code_{0};
  std::string error_;
  bool finished_{false};
  bool restarting_{false}; ///< a FINISH went through: the restart is on its way, and nothing more is written
  int shown_percent_{-1};
  bool stale_abort_{false}; ///< a BEGIN met a session an earlier host left: its ABORT is the cleanup
};

extern "C" void app_main(void) {
  espp::Logger logger({.tag = "updater", .level = espp::Logger::Verbosity::INFO});
  logger.info("ESP-Box-Emu updater {}", esp_app_get_description()->version);
  // this app is flashed once, not through an OTA; never leave it pending
  esp_ota_mark_app_valid_cancel_rollback();

  // the screen first: the box went dark at the reset
  Screen screen;
  if (screen.init()) {
    screen.show({.title = kTitle,
                 .status = "Waiting for the new firmware...",
                 .detail = emulator_startable()
                               ? "Keep the box connected to the PC. With no update coming, the emulator starts "
                                 "again in a minute and a half."
                               : "The emulator cannot start: send it a firmware update (emulink ota, or the web "
                                 "console)."});
  }

  espp::UsbDevice::Config cfg;
  cfg.manufacturer = "esp-cpp";
  cfg.product = "ESP-Box-Emu updater";
  cfg.serial_number = "esp-box-emu";
  espp::UsbDevice::CdcFunction cdc;
  cdc.interface_name = "ESP-Box-Emu updater console";
  cdc.route_console = true;
  cfg.cdc = cdc;
  espp::UsbDevice::VendorFunction vendor;
  vendor.interface_name = "ESP-Box-Emu link";
  vendor.webusb = true;
  vendor.landing_page_url = "esp-cpp.github.io/espp/apps/ota_console.html";
  cfg.vendor = vendor;

  espp::UsbDevice usb(cfg);

  std::mutex tx_mutex;
  auto send = [&](std::span<const uint8_t> frame) {
    std::lock_guard<std::mutex> lk(tx_mutex);
    usb.write_vendor(frame);
  };

  std::atomic<bool> busy{false}; // an update has started: do not time out
  // the idle timeout counts from the last request (a discovery or status
  // query only delays it; an update, once it writes, stops it)
  std::atomic<int64_t> last_rx_us{esp_timer_get_time()};
  espp::Ota ota({.progress_callback = [&](size_t written, size_t total) { busy = true; }});
  ShownOta ota_service(ota, screen, send);
  espp::SystemService system_service({.send = send,
                                      .on_reboot_request =
                                          [](espp::SystemService::RebootKind kind) {
                                            if (kind == espp::SystemService::RebootKind::Bootloader) {
                                              usb_phy_to_serial_jtag();
                                            }
                                            return true;
                                          }});
  espp::DispatcherWorker link({.send = send,
                               .on_overflow = [&]() { ota_service.on_rx_overflow(); },
                               .task_config = {.name = "link", .stack_size_bytes = 8192}});
  link.register_module(ota_service);
  link.register_module(system_service);
  link.serve_discovery("ESP-Box-Emu updater", esp_app_get_description()->version);
  usb.set_vendor_receive_callback([&](std::span<const uint8_t> data) {
    last_rx_us = esp_timer_get_time();
    link.push(data);
  });

  std::error_code ec;
  if (!usb.initialize(ec)) {
    logger.error("USB device: {}", ec.message());
  }
  logger.info("waiting for an emulator image (espp OTA on the vendor interface)");

  bool stall_shown = false;
  while (true) {
    std::this_thread::sleep_for(1s);
    const auto idle = std::chrono::microseconds(esp_timer_get_time() - last_rx_us);
    // an update its host left (killed, unplugged): the emulator's slot is
    // partly written, so it cannot start; say so and wait for the update
    // again (it begins anew: the session left is aborted then)
    if (idle > kStallTimeout && ota.session_active()) {
      if (!stall_shown) {
        logger.warn("the update stopped: nothing from the PC for {} s", kStallTimeout.count());
        screen.show({.title = "Update stopped",
                     .status = "Nothing came from the PC for a while.",
                     .detail = "The emulator cannot start until an update is done: send it again (emulink ota, "
                               "or the web console).",
                     .failed = true});
        stall_shown = true;
      }
    } else if (idle < kStallTimeout) {
      stall_shown = false;
    }
    // nothing asked of us: back to the emulator, if it can boot
    if (!busy && idle > kIdleTimeout && emulator_bootable()) {
      // (a slot whose header reads fine can still fail the full image check:
      // then stay here, where an update can still fix it)
      esp_err_t err;
      {
        std::lock_guard<std::mutex> lk(screen.lock()); // (a flash write: no drawing meanwhile)
        err = esp_ota_set_boot_partition(emulator_partition());
      }
      if (err != ESP_OK) {
        logger.error("the emulator image does not verify ({}); waiting for an update", esp_err_to_name(err));
        screen.show({.title = "No emulator to start",
                     .status = "Its image does not check out.",
                     .detail = "Send the box a firmware update (emulink ota, or the web console).",
                     .failed = true});
        busy = true;
        continue;
      }
      logger.info("no update; booting the emulator");
      screen.show({.title = "No update came", .status = "Starting the emulator again..."});
      esp_restart();
    }
  }
}
