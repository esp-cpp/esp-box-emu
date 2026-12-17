#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The game cores' code overlay (overlay.ld): every core's code is linked at
/// one instruction-bus address and the core a game needs is read there, into
/// PSRAM, from its file on the SD card when it launches; the cores' code is
/// not in the firmware image.
///
/// Make a game core's code runnable: reads the core's file,
/// /sdcard/cores/<the first 8 hex digits of the app's ELF SHA-256>/<core>.bin
/// (the build writes them to build/cores/), into a PSRAM block the size of its
/// code, checks it, maps the block at the overlay address and, on the core's
/// first load, runs its static constructors. Call it before any of the core's
/// code runs (before its cart is made) and only while no other core's code
/// runs; a core that is loaded already stays (any other is unloaded first).
///
/// `core` is the overlay member's name (there are none now: every game
/// core is an emulator-SDK core file). Returns false for any other name, for a core file
/// that is missing, damaged or another build's, or when the PSRAM for the
/// code cannot be had; core_overlay_error() says why.
bool core_overlay_load(const char *core);

/// Unmap the loaded core's code and free its PSRAM (after its cart is gone:
/// nothing of the core may run any more, no task, callback or interrupt).
void core_overlay_unload(void);

/// The core whose code is loaded ("" for none).
const char *core_overlay_loaded(void);

/// Why the last core_overlay_load() failed, as a sentence or two for the
/// player (with what fixes it); "" after one that worked.
const char *core_overlay_error(void);

/// The folder this firmware's core files go in (/sdcard/cores/<the first 8
/// hex digits of its ELF SHA-256>) into `dir`, and how many files it needs
/// there.
int core_overlay_core_files(char *dir, unsigned dir_size);

/// The i-th file this firmware needs there (0 .. core_overlay_core_files() - 1):
/// its core (the file is <core>.bin) and its size in bytes; false past the end.
bool core_overlay_core_file(int i, const char **core, unsigned *file_size);

/// Log how many of the core files this firmware needs are on the card at
/// their size (one line; the others named). After the card is mounted.
void core_overlay_report(void);

#ifdef __cplusplus
}
#endif
