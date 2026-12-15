// The game cores' code overlay (overlay.ld, include/core_overlay.h): every
// core's code is linked at one instruction-bus address; the core a game needs
// is read from its file on the SD card into a PSRAM block that is mapped at
// that address for the game.
//
// The ESP32-S3's MMU entry for a page serves the instruction bus (0x42...) and
// the data bus (0x3C...) alike, and a PSRAM page can be mapped at two
// addresses: the block comes from the PSRAM heap (its data-bus address is
// where the code is written) and map_window() maps the same pages at the
// overlay address, executable. Written through the data cache, the code is
// written back to PSRAM and the instruction cache (one, for both CPUs) drops
// the overlay range before the code runs.
#include "core_overlay.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sdkconfig.h"

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mmu_map.h"
#include "esp_private/cache_utils.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/cache_ll.h"
#include "hal/mmu_hal.h"
#include "soc/soc_caps.h"

static const char *TAG = "core_overlay";

#define PAGE 0x10000u

typedef void (*ctor_fn)(void);

// linker symbols (overlay.ld): the overlay range, and per core its code size
// (the symbol's value) and its constructor table (at the overlay address)
extern uint8_t _core_ovl_start[], _core_ovl_end[];
#define CORE_OVL_SYMBOLS(name)                                                                                        \
  extern const char _core_ovl_##name##_size[];                                                                         \
  extern const ctor_fn _core_ovl_ctors_##name##_start[], _core_ovl_ctors_##name##_end[];
CORE_OVL_SYMBOLS(nes)
CORE_OVL_SYMBOLS(gbc)
CORE_OVL_SYMBOLS(sms)
CORE_OVL_SYMBOLS(msx)
CORE_OVL_SYMBOLS(genesis)
CORE_OVL_SYMBOLS(doom)
CORE_OVL_SYMBOLS(darkforces)
CORE_OVL_SYMBOLS(pico8)

typedef struct {
  const char *name;
  size_t size;
  const ctor_fn *ctors, *ctors_end;
} member_t;

#define CORE_OVL_MEMBER(n)                                                                                            \
  {#n, (size_t)(uintptr_t)_core_ovl_##n##_size, _core_ovl_ctors_##n##_start, _core_ovl_ctors_##n##_end}

// (tools/core_overlay.py CORES)
static const member_t s_members[] = {
    CORE_OVL_MEMBER(nes),     CORE_OVL_MEMBER(gbc),  CORE_OVL_MEMBER(sms),        CORE_OVL_MEMBER(msx),
    CORE_OVL_MEMBER(genesis), CORE_OVL_MEMBER(doom), CORE_OVL_MEMBER(darkforces), CORE_OVL_MEMBER(pico8),
};
#define NUM_MEMBERS (int)(sizeof(s_members) / sizeof(s_members[0]))

static int s_loaded = -1;
static uint8_t *s_data;  // the PSRAM block (data-bus view)
static void *s_code;     // its executable mapping at the overlay address
static size_t s_mapped;  // bytes mapped
static uint32_t s_constructed; // bit per member: its constructors have run

// why the last load failed, for the launcher and the USB link (logged too);
// in PSRAM: the box's internal RAM is so tight that 256 more bytes there move
// a Genesis sound table out of it (slower)
static EXT_RAM_BSS_ATTR char s_error[256];

static void fail(const char *core, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(s_error, sizeof s_error, fmt, ap);
  va_end(ap);
  ESP_LOGE(TAG, "%s: %s", core, s_error);
}

// a path on the card as the player sees it: from the card's root
static const char *on_card(const char *path) { return strncmp(path, "/sdcard/", 8) == 0 ? path + 8 : path; }

// (what fixes a missing core file, or another build's)
#define COPY_HINT " An update with emulink or the web console copies this firmware's core files there."

// -- the core files (tools/core_overlay.py image writes them) ------------------
// /sdcard/cores/<the first 8 hex digits of the app's ELF SHA-256>/<core>.bin:
// a 512-byte header (one sector: the code that follows starts on a sector
// boundary, so the card reads it straight into place), then the core's
// linked bytes. A file fits only the link it was made by: its code calls the
// rest of the firmware at that link's addresses.
#define CORE_DIR "/sdcard/cores"
#define CORE_MAGIC "BOXCORE"
#define CORE_FORMAT 1
#define CORE_HEADER_SIZE 512
#define CORE_CHUNK (64 * 1024)
// The ESP32-S3's SDMMC host cannot DMA into PSRAM: for a PSRAM destination the
// driver reads one 512-byte block per command through a bounce buffer of its
// own. Whole chunks read into an internal DMA buffer (multi-block reads) and
// copied over are much faster.
#define CORE_BOUNCE (16 * 1024)

typedef struct {
  char magic[8];
  uint32_t format;
  uint32_t header_size;
  uint8_t elf_sha256[32]; // the firmware's (esp_app_desc_t::app_elf_sha256)
  uint32_t address;       // where the code is linked
  uint32_t size;          // its bytes, after the header
  uint32_t crc32;         // of those (zlib's CRC-32)
  char name[16];          // the core
} core_header_t;
_Static_assert(sizeof(core_header_t) <= CORE_HEADER_SIZE, "the header fits its sector");

static void core_dir(char *out, size_t n) {
  const uint8_t *sha = esp_app_get_description()->app_elf_sha256;
  snprintf(out, n, CORE_DIR "/%02x%02x%02x%02x", sha[0], sha[1], sha[2], sha[3]);
}

static const char k_other_build[] = "made for another firmware build";

// why a header does not fit this firmware's member, or NULL
static const char *header_problem(const core_header_t *h, const member_t *m) {
  if (memcmp(h->magic, CORE_MAGIC, sizeof h->magic) != 0) {
    return "not a core file";
  }
  if (h->format != CORE_FORMAT || h->header_size != CORE_HEADER_SIZE) {
    return "a core file of another format";
  }
  if (memcmp(h->elf_sha256, esp_app_get_description()->app_elf_sha256, sizeof h->elf_sha256) != 0) {
    return k_other_build;
  }
  if (strncmp(h->name, m->name, sizeof h->name) != 0) {
    return "another core's file";
  }
  if (h->address != (uint32_t)(uintptr_t)_core_ovl_start || h->size != m->size) {
    return "another link of this core";
  }
  return NULL;
}

// opens a member's file and checks its header: the descriptor (at the code),
// or -1 (the reason in s_error)
static int open_core(const member_t *m, core_header_t *h, char *path, size_t path_size) {
  char dir[32];
  core_dir(dir, sizeof dir);
  snprintf(path, path_size, "%s/%s.bin", dir, m->name);
  const int fd = open(path, O_RDONLY);
  if (fd < 0) {
    fail(m->name, "Its core file, %s, is not on the SD card." COPY_HINT, on_card(path));
    return -1;
  }
  const char *problem = read(fd, h, CORE_HEADER_SIZE) == CORE_HEADER_SIZE ? header_problem(h, m) : "too short";
  if (problem) {
    fail(m->name, "Its core file, %s, is %s.%s", on_card(path), problem, problem == k_other_build ? COPY_HINT : "");
    close(fd);
    return -1;
  }
  return fd;
}

// a member's code from its file into dst (the PSRAM block, through the data
// bus; `span` bytes of it, page-aligned), checked against the file's CRC
static bool read_core(const member_t *m, uint8_t *dst, size_t span, int64_t *read_us, int64_t *crc_us) {
  char path[64];
  core_header_t *h = heap_caps_aligned_alloc(32, CORE_HEADER_SIZE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!h) {
    fail(m->name, "No memory to read its core file.");
    return false;
  }
  const int fd = open_core(m, h, path, sizeof path);
  const uint32_t crc_expected = h->crc32;
  heap_caps_free(h);
  if (fd < 0) {
    return false;
  }
  // nothing of the block may be dirty in the data cache before (a write-back
  // would land on what the card's DMA writes)
  esp_cache_msync(dst, span, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                                 ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  const int64_t t0 = esp_timer_get_time();
#if SOC_SDMMC_PSRAM_DMA_CAPABLE
  uint8_t *bounce = NULL;
#else
  // (without the memory for it, straight into PSRAM: slower, but it works)
  uint8_t *bounce = heap_caps_malloc(CORE_BOUNCE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
#endif
  const size_t chunk = bounce ? CORE_BOUNCE : CORE_CHUNK;
  size_t done = 0;
  uint32_t crc = 0;
  while (done < m->size) {
    const size_t want = m->size - done < chunk ? m->size - done : chunk;
    const ssize_t got = read(fd, bounce ? bounce : dst + done, want);
    if (got <= 0) {
      break;
    }
    if (bounce) {
      // (the CRC of what came off the card, from internal RAM: no second
      // pass over the PSRAM block)
      crc = esp_rom_crc32_le(crc, bounce, (size_t)got);
      memcpy(dst + done, bounce, (size_t)got);
    }
    done += (size_t)got;
  }
  const bool crc_done = bounce != NULL;
  heap_caps_free(bounce);
  close(fd);
  // and after: what reached the block through the CPU (the file system copies
  // a partial last sector, the driver bounces what it cannot DMA) is in dirty
  // cache lines -- written back, not dropped -- and nothing stale stays
  esp_cache_msync(dst, span, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                                 ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  const int64_t t1 = esp_timer_get_time();
  if (done != m->size) {
    fail(m->name, "Its core file, %s, could not be read (%u of %u bytes).", on_card(path), (unsigned)done,
         (unsigned)m->size);
    return false;
  }
  if (!crc_done) {
    crc = esp_rom_crc32_le(0, dst, m->size);
  }
  const int64_t t2 = esp_timer_get_time();
  if (crc != crc_expected) {
    fail(m->name,
         "Its core file, %s, is damaged (CRC %08lx, its header says %08lx). Delete it and copy this firmware's "
         "core files again (emulink or the web console).",
         on_card(path), (unsigned long)crc, (unsigned long)crc_expected);
    return false;
  }
  *read_us = t1 - t0;
  *crc_us = t2 - t1;
  return true;
}

// Map [vaddr, vaddr + size) to the PSRAM at paddr (map) or unmap it, the way
// IDF's own MMU driver does it: with the caches and the other CPU stopped, so
// from internal RAM (mmu_hal is there too). Not through esp_mmu_map_virt():
// IDF 6.0, which CI builds with, does not have it. The driver does not track
// the window; it lies far above everything the firmware maps (overlay.ld).
// Returns the bytes mapped.
static IRAM_ATTR NOINLINE_ATTR uint32_t map_window(uint32_t vaddr, uint32_t paddr, uint32_t size, bool map) {
  uint32_t done = size;
  spi_flash_disable_interrupts_caches_and_other_cpu();
  if (map) {
    mmu_hal_map_region(0, MMU_TARGET_PSRAM0, vaddr, paddr, size, &done);
    const cache_bus_mask_t bus = cache_ll_l1_get_bus(0, vaddr, size);
    cache_ll_l1_enable_bus(0, bus);
#if !(CONFIG_FREERTOS_UNICORE || CONFIG_ESP_SYSTEM_SINGLE_CORE_MODE)
    cache_ll_l1_enable_bus(1, bus);
#endif
  } else {
    mmu_hal_unmap_region(0, vaddr, size);
  }
  spi_flash_enable_interrupts_caches_and_other_cpu();
  return done;
}

bool core_overlay_load(const char *core) {
  s_error[0] = '\0';
  int i = 0;
  while (i < NUM_MEMBERS && strcmp(core, s_members[i].name) != 0) {
    i++;
  }
  if (i == NUM_MEMBERS) {
    fail(core, "This firmware has no core '%s'.", core);
    return false;
  }
  if (i == s_loaded) {
    return true;
  }
  core_overlay_unload();
  const member_t *m = &s_members[i];
  if (m->size > (size_t)((uintptr_t)_core_ovl_end - (uintptr_t)_core_ovl_start)) {
    fail(core, "Its %u bytes of code are more than the overlay's range.", (unsigned)m->size);
    return false;
  }
  if (m->size == 0) {
    s_loaded = i;
    return true;
  }
  const int64_t t0 = esp_timer_get_time();
  const size_t mapped = (m->size + PAGE - 1) & ~(PAGE - 1);
  uint8_t *data = heap_caps_aligned_alloc(PAGE, mapped, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!data) {
    fail(core, "No %u KB of PSRAM for its code (the largest free block is %u KB).", (unsigned)(mapped / 1024),
         (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    return false;
  }
  int64_t read_us = 0, crc_us = 0;
  if (!read_core(m, data, mapped, &read_us, &crc_us)) {
    heap_caps_free(data);
    return false;
  }
  // the heap's PSRAM is one linear mapping: the block's pages are consecutive
  esp_paddr_t paddr = 0, page_paddr = 0;
  mmu_target_t target, page_target;
  bool linear = esp_mmu_vaddr_to_paddr(data, &paddr, &target) == ESP_OK && target == MMU_TARGET_PSRAM0;
  for (size_t off = PAGE; linear && off < mapped; off += PAGE) {
    linear = esp_mmu_vaddr_to_paddr(data + off, &page_paddr, &page_target) == ESP_OK &&
             page_target == MMU_TARGET_PSRAM0 && page_paddr == paddr + off;
  }
  void *code = (void *)_core_ovl_start;
  const uint32_t window = (uint32_t)(uintptr_t)code;
  if (!linear || map_window(window, paddr, mapped, true) != mapped) {
    fail(core, "Its PSRAM block could not be mapped at %p (%s).", code,
         linear ? "the MMU mapped less" : "not one linear PSRAM range");
    if (linear) {
      map_window(window, 0, mapped, false);
    }
    heap_caps_free(data);
    return false;
  }
  // (the code is in PSRAM: read_core() wrote the data cache back) drop the
  // overlay range from the instruction cache (it may hold another core's code)
  esp_cache_msync(code, mapped, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST);
  __asm__ volatile("isync" ::: "memory");
  s_data = data;
  s_code = code;
  s_mapped = mapped;
  s_loaded = i;
  const int64_t t1 = esp_timer_get_time();
  unsigned ctors = 0;
  if (!(s_constructed & (1u << i))) {
    // the core's static constructors, once per boot (its data persists); the
    // table is part of the code, read through the data-bus view
    s_constructed |= 1u << i;
    const uint8_t *table = data + ((uintptr_t)m->ctors - (uintptr_t)_core_ovl_start);
    ctors = (unsigned)(m->ctors_end - m->ctors);
    for (unsigned k = 0; k < ctors; k++) {
      ctor_fn fn;
      memcpy(&fn, table + k * sizeof(fn), sizeof(fn));
      fn();
    }
  }
  ESP_LOGI(TAG, "%s: %u KB of code loaded in %lld ms: read in %lld ms, CRC %lld ms (%u KB of PSRAM, %u constructors)",
           core, (unsigned)(m->size / 1024), (t1 - t0) / 1000, read_us / 1000, crc_us / 1000,
           (unsigned)(mapped / 1024), ctors);
  return true;
}

void core_overlay_unload(void) {
  if (s_code) {
    // A core's helper task that deletes itself signals its owner just before
    // vTaskDelete() (the Genesis sound task, Dark Forces' MIDI thread): its
    // last few instructions still run from the overlay. Give it the time to
    // get there before the code goes away.
    vTaskDelay(pdMS_TO_TICKS(20));
    // drop the code from the instruction cache too, so that anything of the
    // core that still runs faults instead of running it
    esp_cache_msync(s_code, s_mapped, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST);
    map_window((uint32_t)(uintptr_t)s_code, 0, s_mapped, false);
    heap_caps_free(s_data);
    ESP_LOGI(TAG, "%s: unloaded (%u KB of PSRAM freed)", s_members[s_loaded].name, (unsigned)(s_mapped / 1024));
  }
  s_code = NULL;
  s_data = NULL;
  s_mapped = 0;
  s_loaded = -1;
}

const char *core_overlay_loaded(void) { return s_loaded >= 0 ? s_members[s_loaded].name : ""; }

const char *core_overlay_error(void) { return s_error; }

int core_overlay_core_files(char *dir, unsigned dir_size) {
  core_dir(dir, dir_size);
  int n = 0;
  for (int i = 0; i < NUM_MEMBERS; i++) {
    n += s_members[i].size > 0; // (a core not in this build has no file)
  }
  return n;
}

bool core_overlay_core_file(int i, const char **core, unsigned *file_size) {
  for (int k = 0; k < NUM_MEMBERS; k++) {
    if (s_members[k].size > 0 && i-- == 0) {
      *core = s_members[k].name;
      *file_size = CORE_HEADER_SIZE + (unsigned)s_members[k].size;
      return true;
    }
  }
  return false;
}

void core_overlay_report(void) {
  // one pass over the folder, names and sizes only (each file's header and
  // CRC are checked when its core loads)
  char dir[32], path[64], wrong[96] = "";
  core_dir(dir, sizeof dir);
  int ok = 0, needed = 0;
  for (int i = 0; i < NUM_MEMBERS; i++) {
    if (s_members[i].size == 0) {
      continue;
    }
    needed++;
    struct stat st;
    snprintf(path, sizeof path, "%s/%s.bin", dir, s_members[i].name);
    if (stat(path, &st) == 0 && (size_t)st.st_size == CORE_HEADER_SIZE + s_members[i].size) {
      ok++;
    } else if (strlen(wrong) + strlen(s_members[i].name) + 2 < sizeof wrong) {
      strcat(wrong, " ");
      strcat(wrong, s_members[i].name);
    }
  }
  if (ok == needed) {
    ESP_LOGI(TAG, "all %d core files in %s", needed, dir);
  } else {
    ESP_LOGW(TAG, "%d of %d core files in %s (missing or another size:%s): their games cannot start", ok, needed, dir,
             wrong);
  }
}
