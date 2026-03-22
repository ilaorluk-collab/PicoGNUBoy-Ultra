


#include "defs.h"
#include "regs.h"
#include "hw.h"
#include "cpu.h"
#include "mem.h"
#include "lcd.h"
#include "rc.h"
#include "rtc.h"
#include "sys.h"
#include "sound.h"
#include "cpu.h"
#include "io.h"
#include "palette.h"

#ifdef PICO
#include "hardware/gpio.h"
#include "pico/stdlib.h"
#include "sdrom.h"
void sdlog_write(const char *line);
extern volatile uint32_t g_sound_mix_us;
extern volatile uint32_t g_sound_mix_calls;
#define L_BTN 18
#define R_BTN 1
#define START_BTN 27
static int check_menu_return() {
	return (!gpio_get(L_BTN) && !gpio_get(R_BTN));
}
extern uint8_t get_brightness(void);
extern void set_brightness_global(uint8_t brightness);
static void handle_brightness() {
	static int btn_pressed = 0;
	int start = !gpio_get(START_BTN);
	int l = !gpio_get(L_BTN);
	int r = !gpio_get(R_BTN);
	
	if (start && l && !btn_pressed) {
		uint8_t b = get_brightness();
		if (b > 25) b -= 25;
		else b = 0;
		set_brightness_global(b);
		btn_pressed = 1;
	}
	else if (start && r && !btn_pressed) {
		uint8_t b = get_brightness();
		if (b < 230) b += 25;
		else b = 255;
		set_brightness_global(b);
		btn_pressed = 1;
	}
	else if (!start || (!l && !r)) {
		btn_pressed = 0;
	}
}
#else
static int check_menu_return() { return 0; }
#endif


static int framelen = 16743;
static int framecount;

rcvar_t emu_exports[] =
{
	RCV_INT("framelen", &framelen),
	RCV_INT("framecount", &framecount),
	RCV_END
};







void emu_init()
{
	io_init();
}


/*
 * emu_reset is called to initialize the state of the emulated
 * system. It should set cpu registers, hardware registers, etc. to
 * their appropriate values at powerup time.
 */

void emu_reset()
{
	hw_reset();
	lcd_reset();
	cpu_reset();
	mbc_reset();
	sound_reset();
	io_reset();
	mem_mapbootrom();
	gb_set_palette(current_gb_palette);
}





void emu_step()
{
	cpu_emulate(cpu.lcdc);
}



/* This mess needs to be moved to another module; it's just here to
 * make things work in the mean time. */

void *sys_timer();

void emu_run()
{
	void *timer = sys_timer();
	int delay;

#ifdef PICO
	sdlog_write("[EMU] emu_run entered\r\n");

	/* Performance counters – reset every LOG_INTERVAL frames */
#define PERF_LOG_INTERVAL 60
	static uint32_t perf_frames     = 0;
	static uint32_t perf_t_cpu      = 0; /* us in cpu_emulate (active lines) */
	static uint32_t perf_t_vbl      = 0; /* us in cpu_emulate (vblank)       */
	static uint32_t perf_t_vid      = 0; /* us in vid_end                    */
	static uint32_t perf_t_snd      = 0; /* us in explicit sound_mix+pcm_submit */
	static uint32_t perf_frame_sum  = 0; /* total frame time us      */
	static uint32_t perf_frame_max  = 0;
	static uint32_t perf_frame_min  = 0xFFFFFFFFu;
	uint32_t _t0, _t1, _frame_start;
#endif

	vid_begin();
	lcd_begin();

#ifdef PICO
	_frame_start = time_us_32();
#endif

	for (;;)
	{
#ifdef PICO
		_t0 = time_us_32();
#endif
		cpu_emulate(2280);
		while (R_LY > 0 && R_LY < 144)
			emu_step();
#ifdef PICO
		_t1 = time_us_32();
		perf_t_cpu += _t1 - _t0;
		_t0 = _t1;
#endif

		vid_end();
#ifdef PICO
		_t1 = time_us_32();
		perf_t_vid += _t1 - _t0;
		_t0 = _t1;
#endif

		rtc_tick();
		sound_mix();
		#ifdef PICO
		pcm_submit();
		_t1 = time_us_32();
		perf_t_snd += _t1 - _t0;
		#else
		if (!pcm_submit())
		{
			delay = framelen - sys_elapsed(timer);
			sys_sleep(delay);
			sys_elapsed(timer);
		}
		#endif
		doevents();

		#ifdef PICO
		if (check_menu_return()) {
			while(check_menu_return()) sleep_ms(10);
			return;
		}
		handle_brightness();
		#endif

		vid_begin();
		if (framecount) { if (!--framecount) die("finished\n"); }

#ifdef PICO
		_t0 = time_us_32();
#endif
		if (!(R_LCDC & 0x80))
			cpu_emulate(32832);

		while (R_LY > 0) /* wait for next frame */
			emu_step();
#ifdef PICO
		perf_t_vbl += time_us_32() - _t0;
#endif

#ifdef PICO
		/* --- frame complete: rate-limit then collect stats --- */
		{
			uint32_t _now = time_us_32();
			uint32_t ft   = _now - _frame_start;

			/* Target 59.73 fps = 16742 µs per frame.
			 * If we finished early, sleep the remainder so the game
			 * runs at the correct speed (important for GBC games).   */
#define FRAME_TARGET_US 16742u
			if (ft < FRAME_TARGET_US) {
				sleep_us(FRAME_TARGET_US - ft);
				_now = time_us_32();
				ft   = _now - _frame_start;
			}

			_frame_start  = _now;

			perf_frame_sum += ft;
			if (ft > perf_frame_max) perf_frame_max = ft;
			if (ft < perf_frame_min) perf_frame_min = ft;
			perf_frames++;

			if (perf_frames >= PERF_LOG_INTERVAL) {
				uint32_t avg = perf_frame_sum / perf_frames;
				uint32_t fps = avg ? 1000000u / avg : 0;
				/* g_sound_mix_us covers ALL sound_mix() calls (from
				 * cpu path + explicit call), reset it here.          */
				uint32_t snd_all   = g_sound_mix_us;
				uint32_t snd_calls = g_sound_mix_calls;
				g_sound_mix_us    = 0;
				g_sound_mix_calls = 0;

				char _buf[200];
				snprintf(_buf, sizeof(_buf),
				         "[PERF] fps=%lu avg=%luus min=%luus max=%luus"
				         " | cpu=%luus vbl=%luus vid=%luus"
				         " snd_all=%luus(%lu calls)\r\n",
				         (unsigned long)fps,
				         (unsigned long)avg,
				         (unsigned long)perf_frame_min,
				         (unsigned long)perf_frame_max,
				         (unsigned long)(perf_t_cpu  / perf_frames),
				         (unsigned long)(perf_t_vbl  / perf_frames),
				         (unsigned long)(perf_t_vid  / perf_frames),
				         (unsigned long)(snd_all     / perf_frames),
				         (unsigned long)(snd_calls   / perf_frames));
				printf("%s", _buf);
				sdlog_write(_buf);
				sdrom_print_stats();

				perf_frames    = 0;
				perf_t_cpu     = 0;
				perf_t_vbl     = 0;
				perf_t_vid     = 0;
				perf_t_snd     = 0;
				perf_frame_sum = 0;
				perf_frame_max = 0;
				perf_frame_min = 0xFFFFFFFFu;
			}
		}
#endif
	}
}












