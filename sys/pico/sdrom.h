#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "defs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize SD card and mount FAT filesystem.
 * Returns true on success. Safe to call multiple times. */
bool sdrom_init(void);

/* Returns true if SD is mounted and ready. */
bool sdrom_is_mounted(void);

/* List .gb and .gbc files in the root of the SD card.
 * names[][64]: array of output filename strings (just the filename, no path).
 * max_count:   maximum number of entries to fill.
 * Returns number of entries found. */
int sdrom_list(char names[][128], int max_count);

/* Activate SD-ROM mode and record which file to load.
 * path: full FatFS path, e.g. "0:/tetris.gb". */
void sdrom_select(const char *path);

/* Returns true when an SD ROM is selected and active. */
bool sdrom_is_active(void);

/* Deactivate SD-ROM mode (switch back to embedded ROM). */
void sdrom_deactivate(void);

/* Read the first 512 bytes (ROM header region) of the selected file.
 * buf must be at least 512 bytes. Returns true on success. */
bool sdrom_read_header(uint8_t *buf);

/* Return a pointer to 16KB of bank data for the given bank number.
 * In SD mode this uses an internal LRU cache; in embedded mode it
 * returns rom.bank[bank_num] directly.
 * Called from mem.c via a forward declaration. */
byte *pico_get_rom_bank(int bank_num);

/* Print SD cache statistics to stdout (USB serial).
 * Shows: total misses, average miss time, hit rate since last call. */
void sdrom_print_stats(void);

/* Copy the selected ROM from SD into flash (top 1 MB of the 2 MB chip).
 * Call once after sdrom_select().  Returns true on success.
 * On success all subsequent pico_get_rom_bank() calls use XIP (zero latency).
 * Falls back gracefully to SD cache if ROM > 1 MB or flash write fails. */
bool sdrom_preload_to_flash(void);

/* Open "perf.log" on the SD card for writing (call after sdrom_init). */
void sdlog_init(void);

/* Append a line to perf.log and flush to card immediately. */
void sdlog_write(const char *line);

#ifdef __cplusplus
}
#endif
