#undef _GNU_SOURCE
#define _GNU_SOURCE
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include <stdarg.h>
#include <signal.h>

#include "input.h"
#include "rc.h"
#include "sys.h"
#include "rckeys.h"
#include "emu.h"
#include "palette.h"
#include "exports.h"
#include "loader.h"
#include "io.h"
#include "hw.h"

#ifdef PICO
#include <stdbool.h>
#include <stdint.h>
void run_game_menu();
void sdlog_init(void);
void sdlog_write(const char *line);
bool sdrom_preload_to_flash(void);
/* Switch display from menu mode to game mode (sesquialteral, correct window).
 * Must be called AFTER sdrom_preload_to_flash() so flash writes don't kill
 * the DMA IRQ chain that sesquialteral mode depends on.                     */
void vid_game_start(void);
uint16_t *get_emu_framebuffer(void);
#endif

#include "Version"

#ifdef PICO
#include "hardware/vreg.h"
#include "hardware/clocks.h"
#include "pico/binary_info.h"
#include "pico/stdlib.h"
#endif

static char *defaultconfig[] =
{
	"bind up +up",
	"bind down +down",
	"bind left +left",
	"bind right +right",
	"bind w +up",
	"bind s +down",
	"bind a +left",
	"bind d +right",
	"bind q +a",
	"bind e +b",
	"bind enter +start",
	"bind x +select",
	"bind tab +select",
	"bind joyup +up",
	"bind joydown +down",
	"bind joyleft +left",
	"bind joyright +right",
	"bind joy0 +b",
	"bind joy1 +a",
	"bind joy2 +select",
	"bind joy3 +start",
	"bind 1 \"set saveslot 1\"",
	"bind 2 \"set saveslot 2\"",
	"bind 3 \"set saveslot 3\"",
	"bind 4 \"set saveslot 4\"",
	"bind 5 \"set saveslot 5\"",
	"bind 6 \"set saveslot 6\"",
	"bind 7 \"set saveslot 7\"",
	"bind 8 \"set saveslot 8\"",
	"bind 9 \"set saveslot 9\"",
	"bind 0 \"set saveslot 0\"",
	"bind ins savestate",
	"bind del loadstate",
	"set filterdmg 0",
	"set sound 1",
	"set scale 2",
	"set density 4",
	"set integer_scale 1",
	"set altenter 1",
	"set joy_rumble_strength 100", //0 to 100%
	"set joy_deadzone 40", //0 to 100%
	"set alert_on_quit 0",
	"source gnuboy.rc",
	"bootrom_dmg \"\"",
	"bootrom_gbc \"\"",
	NULL
};


static void banner()
{
	printf("\ngnuboy " VERSION "\n");
}

static void copyright()
{
	banner();
	printf(
"Copyright (C) 2000-2001 Laguna and Gilgamesh\n"
"Copyright (C) 2020 Alex Oberhofer\n"
"Portions contributed by other authors; see CREDITS for details.\n"
"\n"
"This program is free software; you can redistribute it and/or modify\n"
"it under the terms of the GNU General Public License as published by\n"
"the Free Software Foundation; either version 2 of the License, or\n"
"(at your option) any later version.\n"
"\n"
"This program is distributed in the hope that it will be useful,\n"
"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
"GNU General Public License for more details.\n"
"\n"
"You should have received a copy of the GNU General Public License\n"
"along with this program; if not, write to the Free Software\n"
"Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.\n"
"\n");
}

static void usage(char *name)
{
	copyright();
	printf("Type %s --help for detailed help.\n\n", name);
	exit(1);
}

static void copying()
{
	copyright();
	exit(0);
}

static void help(char *name)
{
	banner();
	printf("Usage: %s [options] romfile\n", name);
	printf("\n"
"      --source FILE             read rc commands from FILE\n"
"      --link CONFIG             connect via link cable\n"
"                                   to connect over TCP/IP: network:<local-port>:<remote-host>:<remote-port> (*nix systems only)\n"
"                                   to connect over local unix pipe: pipe:<file-path> (*nix systems only)\n"
"      --bind KEY COMMAND        bind KEY to perform COMMAND\n"
"      --VAR=VALUE               set rc variable VAR to VALUE\n"
"      --VAR                     set VAR to 1 (turn on boolean options)\n"
"      --no-VAR                  set VAR to 0 (turn off boolean options)\n"
"      --showvars                list all available rc variables\n"
"      --help                    display this help and exit\n"
"      --version                 output version information and exit\n"
"      --copying                 show copying permissions\n"
"");
	exit(0);
}


static void version(char *name)
{
	printf("%s-" VERSION "\n", name);
	exit(0);
}


void doevents()
{
	event_t ev;
	int st;

	ev_poll();
	while (ev_getevent(&ev))
	{
		if (ev.type != EV_PRESS && ev.type != EV_RELEASE)
			continue;
		st = (ev.type != EV_RELEASE);
		rc_dokey(ev.code, st);
	}

	io_recv();
}




static void shutdown()
{
	vid_close();
	pcm_close();
	io_shutdown();
}

void die(char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	exit(1);
}

static int bad_signals[] =
{
	/* These are all standard, so no need to #ifdef them... */
	SIGINT, SIGSEGV, SIGTERM, SIGFPE, SIGABRT, SIGILL,
#ifdef SIGQUIT
	SIGQUIT,
#endif
#ifdef SIGPIPE
	SIGPIPE,
#endif
	0
};

static void fatalsignal(int s)
{
	die("Signal %d\n", s);
}

static void catch_signals()
{
	int i;
	for (i = 0; bad_signals[i]; i++)
		signal(bad_signals[i], fatalsignal);
}



static char *base(char *s)
{
	char *p;
	p = strrchr(s, '/');
	if (p) return p+1;
	return s;
}

#ifdef PICO
/* Dynamic clock: 125 MHz for menu/GB, 250 MHz for GBC. Voltage is set once
 * at startup to 1.20 V which is safe for both speeds.                       */
#endif

// Pico version
int main()
{
    int i;
    char *s = 0;

#ifdef PICO
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    sleep_ms(10);
    set_sys_clock_khz(250000, true);
    stdio_init_all();
    sleep_ms(2000);
    printf("[DEBUG] stdio_init_all done\n");
    
    // Принудительно включаем подсветку (на всякий случай)
    gpio_init(7);
    gpio_set_dir(7, GPIO_OUT);
    gpio_put(7, 1);
    printf("[DEBUG] backlight on\n");
#endif

    printf("[DEBUG] before vid_preinit\n");
    vid_preinit();
    printf("[DEBUG] vid_preinit done\n");
    init_exports();

    s = "./";
    sys_sanitize(s);
    sys_initpath(s);

    for (i = 0; defaultconfig[i]; i++)
        rc_command(defaultconfig[i]);

    atexit(shutdown);
    catch_signals();

#ifdef PICO
    printf("[DEBUG] before vid_init\n");
    vid_init();              // ← СНАЧАЛА инициализируем дисплей
    printf("[DEBUG] vid_init done\n");
    
    play_startup_sound();
    printf("[DEBUG] startup sound played\n");
    
    pcm_init();
    printf("[DEBUG] pcm_init done\n");
    
    printf("[DEBUG] before run_game_menu\n");
    run_game_menu();         // ← ПОТОМ показываем меню
    printf("[DEBUG] run_game_menu returned\n");
    sdlog_init();  /* open perf.log NOW — SD already mounted by menu */
    sdlog_write("[BOOT] run_game_menu done\r\n");
#endif

    loader_init();           // sdrom_select() внутри → s_fil_open=true
    printf("[MAIN] loader_init done\n");
    sdlog_write("[BOOT] loader_init done\r\n");
    emu_reset();
    printf("[MAIN] emu_reset done\n");
    sdlog_write("[BOOT] emu_reset done\r\n");
    gb_set_palette(current_gb_palette);

    #ifdef PICO
    printf("[MAIN] before sdrom_preload_to_flash\n");
    sdlog_write("[BOOT] before sdrom_preload_to_flash\r\n");
    sdrom_preload_to_flash(); // файл уже открыт → теперь работает!
    printf("[MAIN] sdrom_preload_to_flash done\n");
    sdlog_write("[BOOT] sdrom_preload_to_flash done\r\n");
    printf("[MAIN] before vid_game_start\n");
    sdlog_write("[BOOT] before vid_game_start\r\n");
    /* Fill game framebuffer red so a brief red flash confirms the
     * display actually switches from menu content to game content.  */
    { uint16_t *fb = get_emu_framebuffer();
      for (int _i = 0; _i < 160 * 144; _i++) fb[_i] = 0xF800; }
    vid_game_start();         // enable sesquialteral game mode AFTER flash writes
    printf("[MAIN] vid_game_start done, entering emu_run\n");
    sdlog_write("[BOOT] vid_game_start done, entering emu_run\r\n");
    sdlog_init();  /* idempotent no-op — log already open */

    while(1) {
        emu_run();
        printf("[MAIN] emu_run returned (menu request)\n");
        sdlog_write("[LOOP] emu_run returned\r\n");
        run_game_menu();
        loader_unload();          // free previous ROM's SRAM allocation
        loader_init();            // открывает новый файл
        printf("[MAIN] loader_init done (loop)\n");
        sdlog_write("[LOOP] loader_init done\r\n");
        emu_reset();
        printf("[MAIN] emu_reset done (loop)\n");
        sdlog_write("[LOOP] emu_reset done\r\n");
        gb_set_palette(current_gb_palette);
        printf("[MAIN] before sdrom_preload_to_flash (loop)\n");
        sdlog_write("[LOOP] before sdrom_preload_to_flash\r\n");
        sdrom_preload_to_flash(); // копируем новую ROM в flash
        printf("[MAIN] sdrom_preload_to_flash done (loop)\n");
        sdlog_write("[LOOP] sdrom_preload_to_flash done\r\n");
        printf("[MAIN] before vid_game_start (loop)\n");
        sdlog_write("[LOOP] before vid_game_start\r\n");
        { uint16_t *fb = get_emu_framebuffer();
          for (int _i = 0; _i < 160 * 144; _i++) fb[_i] = 0xF800; }
        vid_game_start();         // enable sesquialteral game mode AFTER flash writes
        printf("[MAIN] vid_game_start done, entering emu_run (loop)\n");
        sdlog_write("[LOOP] vid_game_start done, entering emu_run\r\n");
        sdlog_init();  /* idempotent no-op */
    }
    #else
    emu_run();
    #endif

    return 0;
}
