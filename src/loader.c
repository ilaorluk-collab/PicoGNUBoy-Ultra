#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#undef _GNU_SOURCE
#define _GNU_SOURCE
#include <string.h>

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>

#include "defs.h"
#include "regs.h"
#include "mem.h"
#include "hw.h"
#include "rtc.h"
#include "rc.h"
#include "lcd.h"
#include "save.h"
#include "sound.h"
#include "sys.h"

// Подключаем массив с играми
#include "../assets/roms.h"

#ifdef PICO
#include "../sys/pico/sdrom.h"
#endif

static int  selected_game   = 0;
static bool use_sd_rom      = false;
static char sd_rom_path[256];

// Game names (must match the order in rom.c)
static const char* game_names[1] = {
    "DuckTales"
};

void loader_select_game(int game_id) {
    if (game_id >= 0 && game_id < NUM_GAMES) {
        selected_game = game_id;
        use_sd_rom    = false;
#ifdef PICO
        sdrom_deactivate();
#endif
        printf("[LOADER] Selected embedded game: %d (%s)\n", game_id, game_names[game_id]);
    }
}

void loader_select_rom_file(const char *path) {
    strncpy(sd_rom_path, path, sizeof(sd_rom_path) - 1);
    sd_rom_path[sizeof(sd_rom_path) - 1] = '\0';
    use_sd_rom = true;
    printf("[LOADER] Selected SD ROM: %s\n", sd_rom_path);
}

static byte *loadfile(FILE *f, int *len);

static int mbc_table[256] =
{
	0, 1, 1, 1, 0, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 3,
	3, 3, 3, 3, 0, 0, 0, 0, 0, 5, 5, 5, MBC_RUMBLE, MBC_RUMBLE, MBC_RUMBLE, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,

	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,

	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,

	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, MBC_HUC3, MBC_HUC1
};

static int rtc_table[256] =
{
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
	1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0
};

static int batt_table[256] =
{
	0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 1, 0, 0,
	1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0,
	0
};

static int romsize_table[256] =
{
	2, 4, 8, 16, 32, 64, 128, 256, 512,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 128, 128, 128
};

static int ramsize_table[256] =
{
	1, 1, 1, 4, 16,
	4
};

static char *romfile;
static char *sramfile;
static char *rtcfile;
static char *saveprefix;
static char *bootroms[2];

static char *savename;
static char *savedir;

static int saveslot;

static int forcebatt, nobatt;
static int forcedmg, gbamode;

static int memfill = -1, memrand = -1;

static FILE* rom_loadfile(char *fn, byte** data, int *len) 
{
	return NULL;
}

int bootrom_load() 
{
	REG(RI_BOOT) = 0xff;
	return 0;
}

static void initmem(void *mem, int size)
{
	char *p = mem;
	if (memrand >= 0)
	{
		srand(memrand ? memrand : time(0));
		while(size--) *(p++) = rand();
	}
	else if (memfill >= 0)
		memset(p, memfill, size);
}

static byte *loadfile(FILE *f, int *len)
{
	return NULL;
}

static byte *inf_buf;
static int inf_pos, inf_len;

static void inflate_callback(byte b)
{
	if (inf_pos >= inf_len)
	{
		inf_len += 512;
		inf_buf = realloc(inf_buf, inf_len);
		if (!inf_buf) die("out of memory inflating file @ %d bytes\n", inf_pos);
	}
	inf_buf[inf_pos++] = b;
}

static void write_dec(byte *data, int len) {
	int i;
	for(i=0; i < len; i++)
		inflate_callback(data[i]);
}

/* Parse a 512-byte ROM header buffer and fill global rom/mbc/rtc/hw structs. */
static int parse_rom_header(const byte *header)
{
	byte c;

	memcpy(rom.name, header + 0x0134, 16);
	if (rom.name[14] & 0x80) rom.name[14] = 0;
	if (rom.name[15] & 0x80) rom.name[15] = 0;
	rom.name[16] = 0;
	printf("[LOADER] ROM name: %s\n", rom.name);

	/* Dump all key header bytes for diagnostics */
	printf("[LOADER] Header bytes: MBC=%02X ROM_sz=%02X RAM_sz=%02X CGB=%02X LIC=%02X%02X\n",
	       header[0x0147], header[0x0148], header[0x0149],
	       header[0x0143], header[0x0144], header[0x0145]);

	c = header[0x0147];
	mbc.type    = mbc_table[c];
	mbc.batt    = (batt_table[c] && !nobatt) || forcebatt;
	rtc.batt    = rtc_table[c];
	mbc.romsize = romsize_table[header[0x0148]];
	mbc.ramsize = ramsize_table[header[0x0149]];

	if (!mbc.romsize) {
		printf("[LOADER] romsize_table[%02X]=0, unknown ROM size\n", header[0x0148]);
		return -1;
	}
	if (!mbc.ramsize) {
		printf("[LOADER] ramsize_table[%02X]=0, unknown SRAM size\n", header[0x0149]);
		return -1;
	}

	printf("[LOADER] MBC type=%d  ROM=%d banks (%d KB)  RAM=%d banks (%d KB)\n",
	       mbc.type, mbc.romsize, 16 * mbc.romsize, mbc.ramsize, 8 * mbc.ramsize);

	c = header[0x0143];
	hw.cgb = ((c == 0x80) || (c == 0xc0)) && !forcedmg;
	hw.gba = (hw.cgb && gbamode);
	printf("[LOADER] CGB flag=%02X  hw.cgb=%d\n", c, hw.cgb);
	return 0;
}

int rom_load()
{
	byte c;

#ifdef PICO
	if (use_sd_rom) {
		/* ---- SD-card ROM ---- */
		byte header_buf[512];

		sdlog_write("[ROM] before sdrom_select\r\n");
		sdrom_select(sd_rom_path);
		sdlog_write("[ROM] sdrom_select done\r\n");

		sdlog_write("[ROM] before sdrom_read_header\r\n");
		if (!sdrom_read_header(header_buf)) {
			printf("[LOADER] Failed to read SD ROM header\n");
			sdlog_write("[ROM] sdrom_read_header FAILED\r\n");
			return -1;
		}
		sdlog_write("[ROM] sdrom_read_header done\r\n");

		if (parse_rom_header(header_buf) < 0) {
			sdlog_write("[ROM] parse_rom_header FAILED\r\n");
			return -1;
		}
		sdlog_write("[ROM] parse_rom_header done\r\n");

		/* rom.bank is not used in SD mode; pico_get_rom_bank() handles
		 * all bank accesses via the LRU cache in sdrom.c.               */
		rom.bank = NULL;

		int sram_bytes = 8192 * mbc.ramsize;
		printf("[LOADER] Allocating %d bytes for SRAM\n", sram_bytes);
		ram.sbank = malloc(sram_bytes);
		if (!ram.sbank) {
			printf("[LOADER] Out of memory for SRAM!\n");
			sdlog_write("[ROM] malloc SRAM FAILED\r\n");
			return -1;
		}
		initmem(ram.sbank, sram_bytes);
		initmem(ram.ibank, 4096 * 8);

		mbc.rombank = 1;
		mbc.rambank = 0;

		printf("[LOADER] SD ROM loaded: %s\n", sd_rom_path);
		sdlog_write("[ROM] SD ROM loaded OK\r\n");
		return 0;
	}
#endif

	/* ---- Embedded (flash) ROM ---- */
	if (selected_game < 0 || selected_game >= NUM_GAMES) {
		printf("[LOADER] ERROR: No game selected! (selected_game=%d)\n", selected_game);
		return -1;
	}

	const byte *data = (const byte*)games[selected_game];
	int         len  = games_len[selected_game];

	printf("[LOADER] Loading embedded %s (%d bytes)\n",
	       game_names[selected_game], len);

	if (parse_rom_header(data) < 0)
		return -1;

	/* Point directly at flash data – no copy needed */
	rom.bank = (byte(*)[16384])data;

	ram.sbank = malloc(8192 * mbc.ramsize);
	if (!ram.sbank) {
		printf("[LOADER] Out of memory for SRAM!\n");
		return -1;
	}
	initmem(ram.sbank, 8192 * mbc.ramsize);
	initmem(ram.ibank, 4096 * 8);

	mbc.rombank = 1;
	mbc.rambank = 0;

	printf("[LOADER] Embedded ROM loaded successfully\n");
	return 0;
}

int sram_load()
{
	return -1;
}

int sram_save()
{
	return -1;
}

void state_save(int n)
{
}

void state_load(int n)
{
}

void rtc_save()
{
}

void rtc_load()
{
}

void loader_unload()
{
	if (ram.sbank) {
		free(ram.sbank);
		ram.sbank = NULL;
	}
	memset(ram.ibank, 0, sizeof(ram.ibank));
	
	rom.bank = NULL;
	mbc.type = 0;
	mbc.romsize = 0;
	mbc.ramsize = 0;
	mbc.batt = 0;
}

static char *base(char *s)
{
	char *p;
	p = strrchr(s, '/');
	if (p) return p+1;
	return s;
}

static char *ldup(char *s)
{
	int i;
	char *n, *p;
	p = n = malloc(strlen(s) + 1);
	for (i = 0; s[i]; i++) if (isalnum(s[i])) *(p++) = tolower(s[i]);
	*p = 0;
	return n;
}

static void cleanup()
{
	sram_save();
	rtc_save();
}

void loader_init()
{
	printf("[LOADER] loader_init() started\n");
	char *name, *p;

	sys_checkdir(savedir, 1);

	printf("[LOADER] calling rom_load()\n");
	int _rom_ret = rom_load();
	printf("[LOADER] rom_load returned %d\n", _rom_ret);
	sdlog_write(_rom_ret == 0 ? "[LOADER] rom_load OK\r\n"
	                          : "[LOADER] rom_load FAILED - stopping\r\n");
	if (_rom_ret != 0) {
		/* ROM failed to load - do not enter emulator with invalid state */
		printf("[LOADER] Fatal: ROM load failed, halting\n");
		for(;;) {}   /* spin - user must reset, display shows LOADING screen */
	}
	
	printf("[LOADER] calling bootrom_load()\n");
	bootrom_load();
	printf("[LOADER] bootrom_load done\n");
	
	vid_settitle(rom.name);

	name = "game";
	
	printf("[LOADER] calling sram_load()\n");
	sram_load();
	printf("[LOADER] sram_load done\n");
	
	printf("[LOADER] calling rtc_load()\n");
	rtc_load();
	printf("[LOADER] rtc_load done\n");

	atexit(cleanup);
	printf("[LOADER] loader_init() finished\n");
}

rcvar_t loader_exports[] =
{
	RCV_STRING("savedir", &savedir),
	RCV_STRING("bootrom_dmg", &bootroms[0]),
	RCV_STRING("bootrom_cgb", &bootroms[1]),
	RCV_STRING("savename", &savename),
	RCV_INT("saveslot", &saveslot),
	RCV_BOOL("forcebatt", &forcebatt),
	RCV_BOOL("nobatt", &nobatt),
	RCV_BOOL("forcedmg", &forcedmg),
	RCV_BOOL("gbamode", &gbamode),
	RCV_INT("memfill", &memfill),
	RCV_INT("memrand", &memrand),
	RCV_END
};