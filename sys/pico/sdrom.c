/* sdrom.c - SD card ROM loader for RP2040 GNUBoy
 *
 * Provides:
 *   - FatFS initialization over SPI0 (GPIO 19/20/21/22)
 *   - Directory listing for .gb/.gbc files
 *   - Bank-level ROM access with an LRU cache
 *   - pico_get_rom_bank() called from mem.c
 *
 * Memory strategy: the menu frame-buffer (menu_fb_storage, 115 200 bytes) is
 * reused as the bank-cache backing store after the menu exits.  This costs us
 * zero additional BSS and gives 7 × 16 KB cache slots.
 */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

#include "ff.h"
#include "sd_card.h"
#include "hw_config.h"
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "pico/mutex.h"
#include "hardware/flash.h"
#include "hardware/sync.h"

#include "defs.h"
#include "mem.h"      /* for rom struct */
#include "sdrom.h"
#include "ff.h"       /* for DWORD / get_fattime */

/* Provide a minimal get_fattime() so we can omit FatFs_SPI/src/rtc.c (which
 * would conflict with our project's include/rtc.h).  Returns a fixed date
 * (2025-01-01 00:00:00) – accurate timestamps are not required for this use. */
DWORD get_fattime(void) {
    /* Bits 31-25: year since 1980  (2025 - 1980 = 45)
     * Bits 24-21: month (1)
     * Bits 20-16: day (1)
     * Bits 15-11: hour (0)
     * Bits 10-5:  minute (0)
     * Bits  4-0:  second/2 (0) */
    return ((45UL << 25) | (1UL << 21) | (1UL << 16));
}

/* ------------------------------------------------------------------ */
/* Internal state                                                       */
/* ------------------------------------------------------------------ */

static bool     s_mounted   = false;
static bool     s_sd_active = false;
static char     s_rom_path[256];

/* ------------------------------------------------------------------ */
/* Flash ROM cache                                                      */
/* ------------------------------------------------------------------ */
/* The ROM is copied into the top 1.5 MB of the 2 MB flash chip once at
 * game-select time.  After that, pico_get_rom_bank() returns a direct
 * XIP pointer with zero runtime SD overhead.
 *
 * Flash layout (2 MB chip, 0x10000000 base):
 *   0x000000 – 0x07FFFF  program binary  (~300 KB used, 512 KB reserved)
 *   0x080000 – 0x1FFFFF  ROM image       (up to 1.5 MB)
 *
 * After removing three large embedded ROMs the binary shrank to ~300 KB
 * (text=304904 B).  Moving the ROM area from 1 MB to 512 KB boundary is
 * safe: 214 KB headroom for code growth, 512 KB more ROM space.
 * Most GBC games (512 KB, 1 MB, 1.5 MB) now preload to flash with zero
 * runtime SD latency.  2 MB+ ROMs (Zelda, Shantae) still use SD cache.
 */
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (2u * 1024u * 1024u)
#endif
#define ROM_FLASH_MAX_BYTES  (1536u * 1024u)          /* 1.5 MB */
#define ROM_FLASH_OFFSET     (PICO_FLASH_SIZE_BYTES - ROM_FLASH_MAX_BYTES) /* = 0x080000 */

static bool     s_rom_in_flash = false;
static uint32_t s_flash_bytes  = 0;    /* bytes preloaded to flash (0 = none) */

/* ------------------------------------------------------------------ */
/* Persistent file handle – opened in sdrom_select(), closed in
 * sdrom_deactivate().  Eliminates the per-bank f_open() overhead. */
static FIL      s_fil;
static bool     s_fil_open  = false;

/* Cluster Link Map Table for FF_USE_FASTSEEK.
 * Replaces FAT-chain traversal in f_lseek() with an O(1) array lookup,
 * eliminating 1–3 ms of extra SD reads on every cache miss seek.
 *
 * Size = 600 DWORDs covers:
 *   32 KB clusters (SD ≥32 GB) : up to 19 MB ROM
 *   16 KB clusters (SD 8–32 GB): up to  9 MB ROM
 *    8 KB clusters (SD 2– 8 GB): up to  4.7 MB ROM  ← Shantae (4 MB) ✓
 *    4 KB clusters (SD  <2 GB) : up to  2.3 MB ROM  ← Zelda  (2 MB) ✓
 * If the table is still too small f_lseek returns FR_NOT_ENOUGH_CORE and
 * we fall back gracefully to normal (slow) seeking. */
#define CLMT_SIZE 600
static DWORD    s_clmt[CLMT_SIZE];

/* Bank cache – backed by menu_fb_storage (240×240×2 = 115 200 bytes).
 * We get 7 slots of 16 384 bytes each (7 × 16384 = 114 688 bytes used).
 * menu_fb_storage is safe to reuse here because the menu has already
 * finished and handed off display to the emulator frame-buffer.          */
#define CACHE_SLOTS 7

/* Pointer to the cache base; set in cache_reset() on first use. */
extern uint16_t menu_fb_storage[];   /* defined in menu.cpp */
static uint8_t *s_cache_base = NULL; /* (uint8_t*)menu_fb_storage */

static int      s_cache_bank[CACHE_SLOTS]; /* which ROM bank is in each slot */
static int      s_cache_lru [CACHE_SLOTS]; /* LRU counter per slot            */
static int      s_lru_tick  = 0;

/* Per-bank miss frequency counter for LFU eviction. */
static uint8_t  s_bank_miss_freq[256];

/* Diagnostics */
static uint32_t s_miss_count    = 0;
static uint32_t s_miss_total_us = 0;
static uint32_t s_hit_count     = 0;   /* cache hits since last stats reset */
static uint32_t s_miss_count_delta = 0; /* misses since last stats reset */

/* ------------------------------------------------------------------ */
/* Core 1 sequential-bank prefetch                                      */
/* ------------------------------------------------------------------ */
/* Core 1 runs prefetch_core1_main() for the lifetime of the session.
 * Protocol:
 *   s_prefetch_req >= 0  → core 1 should load that bank into the cache
 *   s_prefetch_req == -1 → core 1 is idle / request cancelled
 *
 * s_cache_lock: spinlock protecting cache metadata (s_cache_bank[],
 *               s_cache_lru[], s_lru_tick).  Held only for microseconds.
 * s_sd_mutex:   mutex serialising access to s_fil (the FatFs file handle).
 *               Uses WFE internally so display DMA IRQs can still fire.
 */
static volatile int  s_prefetch_req  = -1;
static spin_lock_t  *s_cache_lock    = NULL;
static mutex_t       s_sd_mutex;
static void prefetch_core1_main(void); /* forward declaration */
static void sdrom_core1_entry(void);   /* forward declaration */

static volatile bool s_core1_ready    = false;
static bool          s_core1_launched = false;
static uint32_t      s_prefetch_loads = 0;   /* banks loaded by core 1 prefetch */

/* ------------------------------------------------------------------ */
/* SD log file                                                          */
/* ------------------------------------------------------------------ */
static FIL  s_log_fil;
static bool s_log_open = false;

void sdlog_init(void) {
    if (!s_mounted) return;
    if (s_log_open) return;  /* already open – don't truncate the file again */
    /* Overwrite log each boot so it doesn't grow forever */
    FRESULT res = f_open(&s_log_fil, "0:/perf.log", FA_WRITE | FA_CREATE_ALWAYS);
    if (res != FR_OK) {
        printf("[LOG] Cannot open perf.log: %d\n", res);
        return;
    }
    s_log_open = true;
    UINT bw;
    const char *hdr = "=== GNUBoy perf log ===\r\n";
    f_write(&s_log_fil, hdr, strlen(hdr), &bw);
    f_sync(&s_log_fil);
    printf("[LOG] perf.log opened on SD\n");
}

void sdlog_write(const char *line) {
    if (!s_log_open) return;
    UINT bw;
    f_write(&s_log_fil, line, strlen(line), &bw);
    f_sync(&s_log_fil);   /* flush so data survives hard reset */
}

/* ------------------------------------------------------------------ */
/* Helpers                                                              */
/* ------------------------------------------------------------------ */

static void cache_reset(void) {
    /* Lazily point cache base at the menu frame-buffer on first call. */
    if (!s_cache_base) s_cache_base = (uint8_t*)menu_fb_storage;

    for (int i = 0; i < CACHE_SLOTS; i++) {
        s_cache_bank[i] = -1;
        s_cache_lru [i] = 0;
    }
    s_lru_tick = 0;
    s_miss_count = 0;
    s_miss_total_us = 0;
    for (int i = 0; i < 256; i++) s_bank_miss_freq[i] = 0;
    s_hit_count      = 0;
    s_miss_count_delta = 0;
}

static bool ends_with_gb(const char *name) {
    int n = strlen(name);
    if (n < 3) return false;
    /* accept .gb and .gbc (case-insensitive) */
    if (strcasecmp(name + n - 3, ".gb") == 0)  return true;
    if (n >= 4 && strcasecmp(name + n - 4, ".gbc") == 0) return true;
    return false;
}

/* ------------------------------------------------------------------ */
/* Public API                                                           */
/* ------------------------------------------------------------------ */

bool sdrom_init(void) {
    if (s_mounted) return true;

    /* Initialise cache spinlock and SD mutex once */
    if (!s_cache_lock) {
        s_cache_lock = spin_lock_init(spin_lock_claim_unused(true));
        mutex_init(&s_sd_mutex);
    }

    /* Launch core 1 to initialise SD (binding DMA_IRQ_1 to core 1's NVIC)
     * and to run the bank-prefetch engine.  SD init on core 1 is essential:
     * it ensures the DMA completion IRQ fires on core 1, which is always
     * running, rather than on core 0 which may be blocked in the emulator.
     * We spin-wait until core 1 signals s_core1_ready.                     */
    if (!s_core1_launched) {
        s_core1_launched = true;
        printf("[SDROM] Launching core 1 (SD init on DMA_IRQ_1 + prefetch)...\n");
        multicore_launch_core1(sdrom_core1_entry);
        while (!s_core1_ready) tight_loop_contents();
        printf("[SDROM] Core 1 ready\n");
    }

    static FATFS fs;
    FRESULT res = f_mount(&fs, "0:", 1);
    if (res != FR_OK) {
        printf("[SDROM] f_mount failed: %d\n", res);
        return false;
    }

    s_mounted = true;
    printf("[SDROM] SD mounted OK\n");
    return true;
}

bool sdrom_is_mounted(void) {
    return s_mounted;
}

int sdrom_list(char names[][128], int max_count) {
    if (!s_mounted) return 0;

    DIR     dir;
    FILINFO fno;
    int     count = 0;

    FRESULT res = f_opendir(&dir, "0:/");
    if (res != FR_OK) {
        printf("[SDROM] f_opendir failed: %d\n", res);
        return 0;
    }

    while (count < max_count) {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == '\0') break; /* end of dir */
        if (fno.fattrib & AM_DIR) continue;               /* skip dirs  */
        if (!ends_with_gb(fno.fname))  continue;

        strncpy(names[count], fno.fname, 127);
        names[count][127] = '\0';
        printf("[SDROM] Found: %s\n", names[count]);
        count++;
    }

    f_closedir(&dir);
    printf("[SDROM] %d ROM(s) found on SD\n", count);
    return count;
}

void sdrom_select(const char *path) {
    /* Stop any in-flight core 1 prefetch before touching s_fil */
    s_prefetch_req = -1;

    /* Close any previously open handle.
     * Hold the SD mutex so core 1 can't be mid-load on the old file. */
    if (s_cache_lock) mutex_enter_blocking(&s_sd_mutex);
    if (s_fil_open) {
        s_fil.cltbl = NULL;  /* must clear CLMT pointer before f_close */
        f_close(&s_fil);
        s_fil_open = false;
    }
    if (s_cache_lock) mutex_exit(&s_sd_mutex);

    strncpy(s_rom_path, path, sizeof(s_rom_path) - 1);
    s_rom_path[sizeof(s_rom_path) - 1] = '\0';

    FRESULT res = f_open(&s_fil, s_rom_path, FA_READ);
    if (res != FR_OK) {
        char _eb[300];
        snprintf(_eb, sizeof(_eb), "[SDROM] f_open FAILED res=%d path='%.200s'\r\n",
                 (int)res, s_rom_path);
        printf("%s", _eb);
        sdlog_write(_eb);
        s_sd_active = false;
        return;
    }
    s_fil_open     = true;
    s_sd_active    = true;
    s_rom_in_flash = false;  /* new file → flash cache stale */
    s_flash_bytes  = 0;

    /* Build fast-seek CLMT so f_lseek() becomes O(1) table lookup.
     * Without this, every cache-miss seek traverses the FAT chain over SPI
     * adding 1–3 ms of extra latency per bank access. */
    s_clmt[0]   = CLMT_SIZE;
    s_fil.cltbl = s_clmt;
    res = f_lseek(&s_fil, CREATE_LINKMAP);
    if (res == FR_OK) {
        printf("[SDROM] Fastseek CLMT ready (%lu clusters mapped)\n",
               (unsigned long)s_clmt[0]);
    } else {
        printf("[SDROM] Fastseek CLMT too small (need %lu DWORDs), using normal seek\n",
               (unsigned long)s_clmt[0]);
        s_fil.cltbl = NULL;  /* fall back to normal seeking */
    }

    /* NOTE: Core 1 prefetch disabled – the no-OS-FatFS SPI driver registers
     * its DMA completion IRQ on core 0's NVIC during sd_init_driver().  When
     * core 1 calls f_lseek/f_read it initiates DMA but the IRQ fires on
     * core 0; if core 0 is busy the completion semaphore is never signalled
     * and core 1 stalls forever, hanging the system on the LOADING screen.
     * The LFU cache below still runs on core 0 and provides the eviction
     * benefit; prefetch can be revisited once the DMA IRQ routing is fixed. */

    cache_reset();
    printf("[SDROM] Selected: %s (size=%llu)\n",
           s_rom_path, (unsigned long long)f_size(&s_fil));
}

bool sdrom_is_active(void) {
    return s_sd_active;
}

void sdrom_deactivate(void) {
    /* Signal core 1 to stop, then wait for any in-progress load to finish
     * before closing the file handle it might be reading from.            */
    s_prefetch_req = -1;
    if (s_cache_lock) {
        mutex_enter_blocking(&s_sd_mutex);
    }
    if (s_fil_open) {
        s_fil.cltbl = NULL;  /* must clear CLMT pointer before f_close */
        f_close(&s_fil);
        s_fil_open = false;
    }
    if (s_cache_lock) {
        mutex_exit(&s_sd_mutex);
    }
    s_sd_active = false;
    s_rom_in_flash = false;
    s_flash_bytes  = 0;
    s_rom_path[0] = '\0';
    cache_reset();
}

bool sdrom_read_header(uint8_t *buf) {
    if (!s_mounted || !s_sd_active || !s_fil_open) return false;

    /* Seek to start and read the first 512 bytes using the persistent handle */
    FRESULT res = f_lseek(&s_fil, 0);
    if (res != FR_OK) {
        printf("[SDROM] Header seek failed: %d\n", res);
        return false;
    }

    UINT br;
    res = f_read(&s_fil, buf, 512, &br);

    printf("[SDROM] Header read: res=%d br=%u file_size=%llu\n",
           res, br, (unsigned long long)f_size(&s_fil));

    if (res != FR_OK || br < 512) {
        printf("[SDROM] Header read failed\n");
        return false;
    }
    return true;
}

/* ------------------------------------------------------------------ */
/* Flash ROM preloader                                                  */
/* ------------------------------------------------------------------ */

/* ROM size table from GB header byte 0x148 */
static uint32_t rom_size_from_header(uint8_t b) {
    if (b <= 8) return 32768u << b;  /* 32 KB, 64 KB, … 8 MB */
    return 0;
}

bool sdrom_preload_to_flash(void) {
    if (!s_fil_open) {
        printf("[FLASH] no ROM file open\n");
        return false;
    }
    s_rom_in_flash = false;

    /* Ensure core 1 is not mid-load before XIP-disabling flash operations. */
    if (s_cache_lock) {
        s_prefetch_req = -1;
        mutex_enter_blocking(&s_sd_mutex);
        mutex_exit(&s_sd_mutex);
    }

    /* Read the ROM-size byte from the header at offset 0x148 */
    FRESULT res = f_lseek(&s_fil, 0x148);
    if (res != FR_OK) { printf("[FLASH] seek failed\n"); return false; }
    uint8_t size_byte = 0;
    UINT br;
    f_read(&s_fil, &size_byte, 1, &br);
    if (br < 1) { printf("[FLASH] header read failed\n"); return false; }

    uint32_t rom_bytes = rom_size_from_header(size_byte);
    if (rom_bytes == 0) {
        printf("[FLASH] Unknown ROM size (header byte 0x%02X)\n", size_byte);
        return false;
    }

    /* Partial-preload: if ROM > 1.5 MB, copy only the first 1.5 MB to flash.
     * pico_get_rom_bank() returns XIP pointers for banks 0..95 and falls
     * through to the SD cache for higher banks.  This eliminates cache-miss
     * latency for code/data that lives in the low part of the ROM (where most
     * GBC games keep their engine), while still serving large-ROM tail banks
     * from the 7-slot SD cache.                                               */
    bool partial = (rom_bytes > ROM_FLASH_MAX_BYTES);
    uint32_t flash_bytes = partial ? ROM_FLASH_MAX_BYTES : rom_bytes;

    if (partial) {
        printf("[FLASH] ROM %lu KB > max %lu KB — partial preload: first %lu KB to flash\n",
               (unsigned long)(rom_bytes / 1024),
               (unsigned long)(ROM_FLASH_MAX_BYTES / 1024),
               (unsigned long)(flash_bytes / 1024));
    } else {
        printf("[FLASH] Preloading %lu KB -> flash offset 0x%lX ...\n",
               (unsigned long)(flash_bytes / 1024), (unsigned long)ROM_FLASH_OFFSET);
    }

    /* flash_range_erase/program temporarily disable XIP.  Any code executing
     * from flash on core 1 during that window would crash.  We use
     * multicore_lockout_start/end_blocking() to halt core 1 in a RAM-only
     * tight loop (victim handler installed by multicore_lockout_victim_init).
     *
     * CRITICAL: f_read() must NOT be inside the lockout window.
     * The lockout victim handler calls save_and_disable_interrupts(), which
     * disables DMA_IRQ_1 on core 1.  If f_read() runs while core 1 is locked
     * out, spi_transfer()'s DMA completion IRQ is never serviced, the
     * semaphore times out after 1 s, and the read returns garbage.
     *
     * Safe split:
     *   1. f_lseek + f_read  — NO lockout; core 1 free to handle DMA_IRQ_1
     *   2. flash_range_erase/program — lockout; no DMA in flight at this point */

    /* --- Erase (no SD I/O: safe to hold lockout for the whole erase) ------- */
    uint32_t erase_size = (flash_bytes + FLASH_SECTOR_SIZE - 1u) & ~(FLASH_SECTOR_SIZE - 1u);
    multicore_lockout_start_blocking();
    {
        uint32_t ints = save_and_disable_interrupts();
        flash_range_erase(ROM_FLASH_OFFSET, erase_size);
        restore_interrupts(ints);
    }
    multicore_lockout_end_blocking();
    printf("[FLASH] Erase done, programming...\n");

    /* --- Program 4 KB at a time ------------------------------------------- */
    static uint8_t prog_buf[4096];
    for (uint32_t off = 0; off < flash_bytes; off += sizeof(prog_buf)) {
        uint32_t chunk = flash_bytes - off;
        if (chunk > sizeof(prog_buf)) chunk = sizeof(prog_buf);

        /* Step 1: SD read — outside lockout so DMA_IRQ_1 fires normally */
        res = f_lseek(&s_fil, off);
        if (res != FR_OK) {
            printf("[FLASH] seek error at %lu\n", (unsigned long)off);
            return false;
        }
        memset(prog_buf, 0xFF, sizeof(prog_buf));
        f_read(&s_fil, prog_buf, chunk, &br);
        /* f_read returned → DMA complete, no DMA in flight */

        /* Step 2: flash write — lockout core 1 only for this brief write */
        multicore_lockout_start_blocking();
        {
            uint32_t ints = save_and_disable_interrupts();
            flash_range_program(ROM_FLASH_OFFSET + off, prog_buf, sizeof(prog_buf));
            restore_interrupts(ints);
        }
        multicore_lockout_end_blocking();

        if (off % (64 * 1024) == 0)
            printf("[FLASH] %lu / %lu KB\n",
                   (unsigned long)(off / 1024), (unsigned long)(flash_bytes / 1024));
    }

    s_flash_bytes  = flash_bytes;
    s_rom_in_flash = !partial;  /* full preload → pure XIP, no SD needed */
    printf("[FLASH] %s preload complete: %lu KB in flash\n",
           partial ? "Partial" : "Full",
           (unsigned long)(flash_bytes / 1024));
    return true;
}

/* ------------------------------------------------------------------ */
/* Bank cache                                                           */
/* ------------------------------------------------------------------ */

/* Load one 16 KB bank from the SD file into a destination buffer.
 * Uses the persistent s_fil handle – no open/close overhead.         */
static bool load_bank_from_sd(int bank_num, uint8_t *dest) {
    if (!s_fil_open) {
        printf("[SDROM] load_bank_from_sd: file not open\n");
        return false;
    }

    uint32_t t0 = time_us_32();

    FSIZE_t offset = (FSIZE_t)bank_num * 16384;
    FRESULT res = f_lseek(&s_fil, offset);
    if (res != FR_OK) {
        printf("[SDROM] lseek to bank %d failed: %d\n", bank_num, res);
        return false;
    }

    UINT br;
    res = f_read(&s_fil, dest, 16384, &br);
    if (res != FR_OK) {
        printf("[SDROM] read bank %d failed: %d\n", bank_num, res);
        return false;
    }

    s_miss_count++;
    s_miss_total_us += (time_us_32() - t0);

    /* br < 16384 is OK for the last (partial) bank */
    return true;
}

/* Core 1 entry point – runs forever, prefetching the next ROM bank.
 *
 * Safety guarantee for s_fil access:
 *   Both cores acquire s_sd_mutex before calling load_bank_from_sd().
 *   mutex_enter_blocking() uses WFE internally, so display DMA IRQs
 *   on core 0 are NOT masked while waiting for the mutex.
 *
 * Safety guarantee for cache metadata:
 *   All reads/writes of s_cache_bank[], s_cache_lru[], s_lru_tick are
 *   done under s_cache_lock (a hardware spinlock, held only briefly).
 *   Because core 1's eviction always picks the slot with the LOWEST
 *   LRU and core 0 always stamps a freshly-used slot with the HIGHEST
 *   LRU, the two cores naturally target different slots.               */
static void prefetch_core1_main(void) {
    for (;;) {
        int bank = s_prefetch_req;
        if (bank < 0 || !s_cache_base || !s_sd_active) {
            tight_loop_contents();
            continue;
        }

        /* Quick check without lock – skip if already cached */
        bool in_cache = false;
        for (int i = 0; i < CACHE_SLOTS; i++) {
            if (s_cache_bank[i] == bank) { in_cache = true; break; }
        }
        if (in_cache) { s_prefetch_req = -1; continue; }

        /* Acquire SD mutex (IRQ-safe: uses WFE, allows display DMA IRQ) */
        mutex_enter_blocking(&s_sd_mutex);

        /* Re-check: core 0 may have cancelled this prefetch while we waited */
        if (s_prefetch_req != bank || !s_sd_active) {
            mutex_exit(&s_sd_mutex);
            continue;
        }

        /* Find LRU eviction slot under cache lock */
        uint32_t save = spin_lock_blocking(s_cache_lock);
        in_cache = false;
        int evict = 0;
        for (int i = 0; i < CACHE_SLOTS; i++) {
            if (s_cache_bank[i] == bank) { in_cache = true; break; }
            if (s_cache_lru[i] < s_cache_lru[evict]) evict = i;
        }
        spin_unlock(s_cache_lock, save);

        if (!in_cache) {
            uint8_t *slot = s_cache_base + (size_t)evict * 16384;
            load_bank_from_sd(bank, slot);
            s_prefetch_loads++;

            /* Cache the loaded bank; core 0's LRU-based eviction will
             * naturally avoid this freshly-stamped slot (tick is high). */
            save = spin_lock_blocking(s_cache_lock);
            s_cache_bank[evict] = bank;
            s_cache_lru[evict]  = ++s_lru_tick;
            spin_unlock(s_cache_lock, save);
        }

        mutex_exit(&s_sd_mutex);
        s_prefetch_req = -1;
    }
}

/* Core 1 entry: initialise SD on DMA_IRQ_1, then run the prefetch loop.
 *
 * Why here and not on core 0?
 *   spi.c registers the SD DMA completion IRQ via irq_set_enabled() during
 *   sd_init_driver().  That call binds the IRQ to the NVIC of whichever core
 *   is running at that moment.  If sd_init_driver() ran on core 0 (old code),
 *   the IRQ fired on core 0's NVIC; when core 0 was busy in the emulator the
 *   semaphore in spi_transfer() was never released → core 1 stalled forever
 *   on the LOADING screen (deadlock).
 *
 *   By running sd_init_driver() here, on core 1, the IRQ is bound to core 1.
 *   Core 1 is always in its prefetch loop (or idle tight-loop), so the DMA
 *   completion IRQ fires promptly on core 1 regardless of core 0 load.
 *   Core 0's f_read() calls (cache misses, menu, flash preload) also benefit:
 *   the DMA IRQ fires on core 1 and releases the semaphore that core 0 waits
 *   on — no deadlock possible.
 *
 * set_spi_dma_irq_channel(true, true) switches the SD DMA from DMA_IRQ_0 to
 * DMA_IRQ_1 before sd_init_driver() runs.  The display driver (st7789.cpp)
 * uses DMA_IRQ_0 — no conflict.
 *
 * multicore_lockout_victim_init() is called first so that core 0 can halt
 * core 1 (via multicore_lockout_start_blocking) during flash_range_erase /
 * flash_range_program, which require XIP to be disabled.               */
static void sdrom_core1_entry(void) {
    multicore_lockout_victim_init();        /* enable flash-safe lockout    */
    set_spi_dma_irq_channel(true, true);   /* SD DMA → DMA_IRQ_1           */
    if (!sd_init_driver()) {
        printf("[SDROM/C1] sd_init_driver() failed\n");
        /* Stay alive (tight loop) so lockout victim still works. */
        for (;;) tight_loop_contents();
    }
    s_core1_ready = true;                  /* signal core 0 to continue    */
    prefetch_core1_main();                 /* never returns                */
}

/* Return a pointer to 16 KB of data for the requested bank.
 * If the bank is already cached, just update LRU and return it.
 * Otherwise evict the LFU slot, load from SD, then return.           */
byte *pico_get_rom_bank(int bank_num) {
    if (s_rom_in_flash) {
        /* Full preload: entire ROM in flash — XIP, zero SD latency */
        return (byte *)(XIP_BASE + ROM_FLASH_OFFSET + (size_t)bank_num * 16384u);
    }
    if (s_flash_bytes > 0) {
        /* Partial preload: banks 0..N-1 in flash, higher banks via SD cache */
        size_t bank_off = (size_t)bank_num * 16384u;
        if (bank_off < (size_t)s_flash_bytes) {
            return (byte *)(XIP_BASE + ROM_FLASH_OFFSET + bank_off);
        }
    }
    if (!s_sd_active) {
        /* Embedded-ROM mode: direct pointer into flash */
        return rom.bank[bank_num];
    }

    /* ---- Cache lookup under spinlock -------------------------------- */
    uint32_t save = spin_lock_blocking(s_cache_lock);

    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (s_cache_bank[i] == bank_num) {
            /* Cache HIT */
            s_cache_lru[i] = ++s_lru_tick;
            if (s_bank_miss_freq[bank_num] < 255) s_bank_miss_freq[bank_num]++;
            s_hit_count++;
            uint8_t *ptr = s_cache_base + (size_t)i * 16384;
            spin_unlock(s_cache_lock, save);
            /* Kick core 1 to prefetch the next sequential bank */
            s_prefetch_req = bank_num + 1;
            return ptr;
        }
    }

    /* ---- Cache MISS: pick LFU eviction slot (under spinlock) -------- */
    if (s_bank_miss_freq[bank_num] < 255) s_bank_miss_freq[bank_num]++;
    s_miss_count_delta++;

    /* LFU eviction with LRU tiebreaker */
    int evict = 0;
    for (int i = 1; i < CACHE_SLOTS; i++) {
        int b_cur = s_cache_bank[evict];
        int b_i   = s_cache_bank[i];
        int f_cur = (b_cur >= 0) ? s_bank_miss_freq[b_cur] : 0;
        int f_i   = (b_i   >= 0) ? s_bank_miss_freq[b_i]   : 0;
        if (f_i < f_cur || (f_i == f_cur && s_cache_lru[i] < s_cache_lru[evict]))
            evict = i;
    }

    spin_unlock(s_cache_lock, save);

    /* Cancel any pending prefetch so core 1 doesn't race on s_fil */
    s_prefetch_req = -1;

    /* Serialise s_fil access with core 1 (mutex uses WFE → display IRQ OK) */
    mutex_enter_blocking(&s_sd_mutex);
    uint8_t *slot_ptr = s_cache_base + (size_t)evict * 16384;
    if (!load_bank_from_sd(bank_num, slot_ptr)) {
        printf("[SDROM] ERROR loading bank %d\n", bank_num);
    }
    mutex_exit(&s_sd_mutex);

    /* Update metadata under spinlock */
    save = spin_lock_blocking(s_cache_lock);
    s_cache_bank[evict] = bank_num;
    s_cache_lru[evict]  = ++s_lru_tick;
    spin_unlock(s_cache_lock, save);

    /* Kick core 1 to prefetch the next sequential bank */
    s_prefetch_req = bank_num + 1;
    return slot_ptr;
}

void sdrom_print_stats(void) {
    char buf[128];
    if (s_rom_in_flash) {
        snprintf(buf, sizeof(buf), "[SDROM] full flash=%luKB - 0 SD reads\r\n",
                 (unsigned long)(s_flash_bytes / 1024));
        printf("%s", buf);
        sdlog_write(buf);
        s_hit_count = s_miss_count_delta = 0;
        return;
    }
    if (!s_sd_active) {
        snprintf(buf, sizeof(buf), "[SDROM] embedded ROM (no SD)\r\n");
        printf("%s", buf);
        sdlog_write(buf);
        return;
    }
    uint32_t total   = s_hit_count + s_miss_count_delta;
    uint32_t hit_pct = total ? (s_hit_count * 100 / total) : 100;
    uint32_t avg_us  = s_miss_count ? (s_miss_total_us / s_miss_count) : 0;
    snprintf(buf, sizeof(buf),
             "[SDROM] flash=%luKB hits=%lu misses=%lu hit=%lu%% total_miss=%lu avg_miss=%luus prefetch_loads=%lu\r\n",
             (unsigned long)(s_flash_bytes / 1024),
             (unsigned long)s_hit_count,
             (unsigned long)s_miss_count_delta,
             (unsigned long)hit_pct,
             (unsigned long)s_miss_count,
             (unsigned long)avg_us,
             (unsigned long)s_prefetch_loads);
    printf("%s", buf);
    sdlog_write(buf);
    /* Reset per-interval counters */
    s_hit_count        = 0;
    s_miss_count_delta = 0;
    s_prefetch_loads   = 0;
}
