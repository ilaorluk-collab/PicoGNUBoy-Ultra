#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "pico/stdlib.h"
#include "st7789.hpp"
#include "loader.h"
#include "palette.h"
#include "sys.h"
#include "sdrom.h"

extern "C" void run_game_menu();

#define RGB565(r,g,b) (((((b)>>3)<<11) | (((g)>>2)<<5) | ((r)>>3)))

/* Shared 240×240 frame-buffer.  Used by the menu for display, then reused
 * by sdrom.c as the bank cache after game selection (it's no longer needed
 * for display once the emulator is running).                               */
uint16_t menu_fb_storage[240 * 240];
static uint16_t* g_fb = nullptr;

static uint8_t current_brightness = 255;
static int     current_palette    = 0;
static int     current_volume     = 100;
static int     s_bright_pct       = 100;

static void set_brightness(uint8_t brightness) {
    current_brightness = brightness;
    gpio_set_function(7, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(7);
    pwm_set_wrap(slice, 65535);
    pwm_set_enabled(slice, true);
    uint32_t level = (uint32_t)brightness * 65535 / 255;
    pwm_set_gpio_level(7, level);
}
extern "C" uint8_t get_brightness()                 { return current_brightness; }
extern "C" void    set_brightness_global(uint8_t b) { set_brightness(b); }

static const uint16_t palettes[4][4] = {
    { 0xFED8, 0xF690, 0xCD43, 0x6A0D },
    { 0xE79A, 0xB652, 0x7C8C, 0x4286 },
    { 0xD5BF, 0x2CDD, 0x1B36, 0x118C },
    { 0xD6B5, 0xAD75, 0x7C94, 0x3949 }
};
static const char* palette_names[] = {
    "PASTEL BLUE", "CLASSIC GREEN", "PASTEL ORANGE", "PASTEL PURPLE"
};

extern "C" void apply_palette(int palette_index) {
    if (palette_index < 0 || palette_index >= 4) palette_index = 0;
    current_palette = palette_index;
    gb_set_palette(palette_index);
}
extern "C" int  get_volume()               { return current_volume; }
extern "C" void set_volume_global(int vol) {
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    current_volume = vol;
    pcm_set_volume(vol);
}

/* ─────────────────────────── font renderer ─────────────────────────── */

static void draw_char(int x, int y, char c, uint16_t color) {
    static const uint8_t font[][8] = {
        {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' ' [0]
        {0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00}, // '!' [1]
        {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, // '"' [2]
        {0x24,0x7E,0x24,0x24,0x7E,0x24,0x00,0x00}, // '#' [3]
        {0x3C,0x42,0x46,0x4A,0x52,0x62,0x3C,0x00}, // '0' [4]
        {0x18,0x28,0x08,0x08,0x08,0x08,0x3E,0x00}, // '1' [5]
        {0x3C,0x42,0x02,0x0C,0x30,0x40,0x7E,0x00}, // '2' [6]
        {0x3C,0x42,0x02,0x1C,0x02,0x42,0x3C,0x00}, // '3' [7]
        {0x08,0x18,0x28,0x48,0x7E,0x08,0x08,0x00}, // '4' [8]
        {0x7E,0x40,0x7C,0x02,0x02,0x42,0x3C,0x00}, // '5' [9]
        {0x3C,0x40,0x7C,0x42,0x42,0x42,0x3C,0x00}, // '6' [10]
        {0x7E,0x02,0x04,0x08,0x10,0x20,0x20,0x00}, // '7' [11]
        {0x3C,0x42,0x42,0x3C,0x42,0x42,0x3C,0x00}, // '8' [12]
        {0x3C,0x42,0x42,0x3E,0x02,0x04,0x38,0x00}, // '9' [13]
        {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, // ':' [14]
        {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, // '-' [15]
        {0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x00}, // '.' [16]
        {0x02,0x04,0x08,0x10,0x20,0x40,0x00,0x00}, // '/' [17]
        {0x04,0x08,0x10,0x20,0x10,0x08,0x04,0x00}, // '<' [18]
        {0x20,0x10,0x08,0x04,0x08,0x10,0x20,0x00}, // '>' [19]
    };
    static const uint8_t letters[][8] = {
        {0x3C,0x42,0x42,0x7E,0x42,0x42,0x42,0x00}, // A
        {0x7C,0x42,0x42,0x7C,0x42,0x42,0x7C,0x00}, // B
        {0x3C,0x42,0x40,0x40,0x40,0x42,0x3C,0x00}, // C
        {0x78,0x44,0x42,0x42,0x42,0x44,0x78,0x00}, // D
        {0x7E,0x40,0x40,0x7C,0x40,0x40,0x7E,0x00}, // E
        {0x7E,0x40,0x40,0x7C,0x40,0x40,0x40,0x00}, // F
        {0x3C,0x42,0x40,0x4E,0x42,0x42,0x3C,0x00}, // G
        {0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x00}, // H
        {0x7E,0x18,0x18,0x18,0x18,0x18,0x7E,0x00}, // I
        {0x06,0x02,0x02,0x02,0x42,0x42,0x3C,0x00}, // J
        {0x42,0x44,0x48,0x70,0x48,0x44,0x42,0x00}, // K
        {0x40,0x40,0x40,0x40,0x40,0x40,0x7E,0x00}, // L
        {0x82,0xC6,0xAA,0x92,0x82,0x82,0x82,0x00}, // M
        {0x42,0x62,0x52,0x4A,0x46,0x42,0x42,0x00}, // N
        {0x3C,0x42,0x42,0x42,0x42,0x42,0x3C,0x00}, // O
        {0x7C,0x42,0x42,0x7C,0x40,0x40,0x40,0x00}, // P
        {0x3C,0x42,0x42,0x42,0x4A,0x44,0x3A,0x00}, // Q
        {0x7C,0x42,0x42,0x7C,0x48,0x44,0x42,0x00}, // R
        {0x3C,0x42,0x40,0x3C,0x02,0x42,0x3C,0x00}, // S
        {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, // T
        {0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00}, // U
        {0x42,0x42,0x42,0x42,0x42,0x24,0x18,0x00}, // V
        {0x82,0x82,0x82,0x92,0xAA,0xC6,0x82,0x00}, // W
        {0x42,0x42,0x24,0x18,0x24,0x42,0x42,0x00}, // X
        {0x42,0x42,0x42,0x24,0x18,0x18,0x18,0x00}, // Y
        {0x7E,0x02,0x04,0x18,0x20,0x40,0x7E,0x00}, // Z
    };

    if (!g_fb) return;
    const uint8_t* data = nullptr;

    if      (c >= 'A' && c <= 'Z') data = letters[c - 'A'];
    else if (c >= 'a' && c <= 'z') { draw_char(x, y, c - 'a' + 'A', color); return; }
    else if (c >= '0' && c <= '9') data = font[c - '0' + 4];
    else if (c == ' ')  return;
    else if (c == '!')  data = font[1];
    else if (c == ':')  data = font[14];
    else if (c == '-')  data = font[15];
    else if (c == '.')  data = font[16];
    else if (c == '/')  data = font[17];
    else if (c == '<')  data = font[18];
    else if (c == '>')  data = font[19];

    if (!data) return;
    for (int r = 0; r < 8; r++) {
        uint8_t bits = data[r];
        for (int b = 0; b < 8; b++) {
            if (bits & (0x80 >> b)) {
                int px = x + b, py = y + r;
                if (px >= 0 && px < 240 && py >= 0 && py < 240)
                    g_fb[py * 240 + px] = color;
            }
        }
    }
}

static void draw_text(int x, int y, const char* str, uint16_t color) {
    while (*str) { draw_char(x, y, *str++, color); x += 8; }
}

/* ─────────────────────────── drawing helpers ───────────────────────── */

static void fill_rect(int x, int y, int w, int h, uint16_t color) {
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++)
            if (row >= 0 && row < 240 && col >= 0 && col < 240)
                g_fb[row * 240 + col] = color;
}

static void draw_text_centered(int y, const char* str, uint16_t color) {
    int x = (240 - (int)strlen(str) * 8) / 2;
    draw_text(x < 0 ? 0 : x, y, str, color);
}

/* ─────────────────────────── scrollable list ───────────────────────── */

#define VISIBLE_ITEMS   6
#define ITEM_H         28
#define LIST_Y         38

static void draw_list(const char** names, int count, int sel, int scroll) {
    for (int i = 0; i < VISIBLE_ITEMS; i++) {
        int idx = scroll + i;
        if (idx >= count) break;
        int y = LIST_Y + i * ITEM_H;
        if (idx == sel) {
            fill_rect(12, y - 2, 216, ITEM_H - 4, palettes[current_palette][2]);
            draw_text(22, y + 2, names[idx], palettes[current_palette][0]);
        } else {
            draw_text(22, y + 2, names[idx], palettes[current_palette][1]);
        }
    }
    /* scroll thumb on the right edge */
    if (count > VISIBLE_ITEMS) {
        int track_h = VISIBLE_ITEMS * ITEM_H;
        int thumb_h = track_h * VISIBLE_ITEMS / count;
        if (thumb_h < 8) thumb_h = 8;
        int max_off  = count - VISIBLE_ITEMS;
        int thumb_y  = LIST_Y + scroll * (track_h - thumb_h) / max_off;
        fill_rect(234, LIST_Y, 4, track_h, palettes[current_palette][3]);
        fill_rect(234, thumb_y,  4, thumb_h, palettes[current_palette][1]);
    }
}

static void scroll_adjust(int sel, int& scroll, int count) {
    if (sel < scroll)                  scroll = sel;
    if (sel >= scroll + VISIBLE_ITEMS) scroll = sel - VISIBLE_ITEMS + 1;
}

/* ═══════════════════════════════════════════════════════════════════════
 *  Main menu entry point
 * ═══════════════════════════════════════════════════════════════════════ */
extern "C" void run_game_menu() {
    enum ButtonIO {
        UP=16, DOWN=14, LEFT=13, RIGHT=17,
        A=3, B=6, X=28, Y=4,
        L=18, R=5, SELECT=26, START=27
    };
    const int btn_pins[] = {UP,DOWN,LEFT,RIGHT,A,B,X,Y,L,R,SELECT,START};
    for (int p : btn_pins) { gpio_init(p); gpio_set_dir(p, GPIO_IN); gpio_pull_up(p); }

    set_brightness(current_brightness);

    st7789::frame_buffer = menu_fb_storage;
    g_fb = menu_fb_storage;
    st7789::set_pixel_sesquialteral(false);
    st7789::set_window(0, 0, 240, 240);

    /* load SD game list */
    static char        sd_names[32][128];
    static const char* sd_ptrs[32];
    int num_sd = 0;
    if (sdrom_init()) {
        num_sd = sdrom_list(sd_names, 32);
        for (int i = 0; i < num_sd; i++) sd_ptrs[i] = sd_names[i];
    }

    /* embedded ROM list */
    static const char* dev_names[] = {
        "DuckTales"
    };
    static const int NUM_DEV = 1;

    apply_palette(current_palette);

    /* main menu items */
    static const char* main_items[] = { "SD ROMS", "DEVICE ROMS", "THEMES", "BRIGHTNESS" };
    const int NUM_MAIN = 4;

    /* state – reset to top on each menu entry */
    int mode       = 0;   /* 0=main  1=sd list  2=device list  3=themes  4=brightness */
    int main_sel   = 0;
    int sd_sel     = 0,  sd_scroll  = 0;
    int dev_sel    = 0,  dev_scroll = 0;

    auto clear = [&]() {
        for (int i = 0; i < 240*240; i++) g_fb[i] = RGB565(0, 0, 0);
    };

    while (true) {
        clear();

        /* ── render ────────────────────────────────────────────── */
        if (mode == 0) {
            /* ── MAIN MENU ── */
            draw_text_centered(12, "GNUBOY", palettes[current_palette][2]);
            fill_rect(20, 28, 200, 1, palettes[current_palette][3]);

            for (int i = 0; i < NUM_MAIN; i++) {
                int y = 56 + i * 44;
                if (i == main_sel) {
                    fill_rect(20, y - 8, 200, 26, palettes[current_palette][2]);
                    draw_text_centered(y, main_items[i], palettes[current_palette][0]);
                } else {
                    draw_text_centered(y, main_items[i], palettes[current_palette][1]);
                }
            }

        } else if (mode == 1) {
            /* ── SD ROMS ── */
            draw_text_centered(12, "SD ROMS", palettes[current_palette][2]);
            fill_rect(20, 28, 200, 1, palettes[current_palette][3]);

            if (num_sd == 0) {
                draw_text_centered(100, "NO SD CARD", palettes[current_palette][1]);
                draw_text_centered(118, "OR NO ROMS FOUND", palettes[current_palette][3]);
            } else {
                draw_list((const char**)sd_ptrs, num_sd, sd_sel, sd_scroll);
            }
            draw_text_centered(226, "A-START  B-BACK", palettes[current_palette][3]);

        } else if (mode == 2) {
            /* ── DEVICE ROMS ── */
            draw_text_centered(12, "DEVICE ROMS", palettes[current_palette][2]);
            fill_rect(20, 28, 200, 1, palettes[current_palette][3]);
            draw_list((const char**)dev_names, NUM_DEV, dev_sel, dev_scroll);
            draw_text_centered(226, "A-START  B-BACK", palettes[current_palette][3]);

        } else if (mode == 3) {
            /* ── THEMES ── */
            draw_text_centered(12, "THEMES", palettes[current_palette][2]);
            fill_rect(20, 28, 200, 1, palettes[current_palette][3]);

            /* palette selector: <  NAME  > */
            draw_char(20, 65, '<', palettes[current_palette][1]);
            draw_text_centered(65, palette_names[current_palette], palettes[current_palette][2]);
            draw_char(212, 65, '>', palettes[current_palette][1]);

            /* 4 color swatches */
            const int sw = 30, gap = 10;
            int x0 = (240 - 4*sw - 3*gap) / 2;
            for (int p = 0; p < 4; p++)
                fill_rect(x0 + p*(sw + gap), 95, sw, sw, palettes[current_palette][p]);

            draw_text_centered(150, "LEFT-RIGHT TO CHANGE", palettes[current_palette][1]);
            draw_text_centered(168, "B-BACK", palettes[current_palette][1]);

        } else if (mode == 4) {
            /* ── BRIGHTNESS ── */
            draw_text_centered(12, "BRIGHTNESS", palettes[current_palette][2]);
            fill_rect(20, 28, 200, 1, palettes[current_palette][3]);

            /* Value text: <  100  > or <  80  > */
            char pct_str[16];
            snprintf(pct_str, sizeof(pct_str), "%d", s_bright_pct);

            draw_char(60, 65, '<', palettes[current_palette][1]);
            draw_text_centered(65, pct_str, palettes[current_palette][2]);
            draw_char(172, 65, '>', palettes[current_palette][1]);

            /* Progress bar border */
            int bar_x = 30, bar_y = 100, bar_w = 180, bar_h = 16;
            fill_rect(bar_x - 1, bar_y - 1, bar_w + 2, 1, palettes[current_palette][1]);
            fill_rect(bar_x - 1, bar_y + bar_h, bar_w + 2, 1, palettes[current_palette][1]);
            fill_rect(bar_x - 1, bar_y - 1, 1, bar_h + 2, palettes[current_palette][1]);
            fill_rect(bar_x + bar_w, bar_y - 1, 1, bar_h + 2, palettes[current_palette][1]);

            /* Progress bar fill */
            int fill_w = (bar_w * s_bright_pct) / 100;
            if (fill_w > 0) {
                fill_rect(bar_x, bar_y, fill_w, bar_h, palettes[current_palette][2]);
            }

            draw_text_centered(150, "LEFT-RIGHT TO CHANGE", palettes[current_palette][1]);
            draw_text_centered(168, "B-BACK", palettes[current_palette][1]);
        }

        st7789::update();

        /* ── input ─────────────────────────────────────────────── */
        while (true) {
            if (mode == 0) {
                /* ── main menu navigation ── */
                if (!gpio_get(UP)) {
                    main_sel = (main_sel - 1 + NUM_MAIN) % NUM_MAIN;
                    while (!gpio_get(UP))   sleep_ms(10);
                    break;
                }
                if (!gpio_get(DOWN)) {
                    main_sel = (main_sel + 1) % NUM_MAIN;
                    while (!gpio_get(DOWN)) sleep_ms(10);
                    break;
                }
                if (!gpio_get(A)) {
                    mode = main_sel + 1;
                    while (!gpio_get(A))    sleep_ms(10);
                    break;
                }

            } else if (mode == 1) {
                /* ── SD list navigation ── */
                if (!gpio_get(UP) && sd_sel > 0) {
                    sd_sel--;
                    scroll_adjust(sd_sel, sd_scroll, num_sd);
                    while (!gpio_get(UP))   sleep_ms(10);
                    break;
                }
                if (!gpio_get(DOWN) && sd_sel < num_sd - 1) {
                    sd_sel++;
                    scroll_adjust(sd_sel, sd_scroll, num_sd);
                    while (!gpio_get(DOWN)) sleep_ms(10);
                    break;
                }
                if (!gpio_get(A) && num_sd > 0) {
                    char path[132];
                    snprintf(path, sizeof(path), "0:/%s", sd_names[sd_sel]);
                    loader_select_rom_file(path);
                    goto game_selected;
                }
                if (!gpio_get(B)) {
                    mode = 0;
                    while (!gpio_get(B))    sleep_ms(10);
                    break;
                }

            } else if (mode == 2) {
                /* ── device ROM list navigation ── */
                if (!gpio_get(UP) && dev_sel > 0) {
                    dev_sel--;
                    scroll_adjust(dev_sel, dev_scroll, NUM_DEV);
                    while (!gpio_get(UP))   sleep_ms(10);
                    break;
                }
                if (!gpio_get(DOWN) && dev_sel < NUM_DEV - 1) {
                    dev_sel++;
                    scroll_adjust(dev_sel, dev_scroll, NUM_DEV);
                    while (!gpio_get(DOWN)) sleep_ms(10);
                    break;
                }
                if (!gpio_get(A)) {
                    loader_select_game(dev_sel);
                    goto game_selected;
                }
                if (!gpio_get(B)) {
                    mode = 0;
                    while (!gpio_get(B))    sleep_ms(10);
                    break;
                }

            } else if (mode == 3) {
                /* ── themes navigation ── */
                if (!gpio_get(LEFT)) {
                    current_palette = (current_palette - 1 + 4) % 4;
                    apply_palette(current_palette);
                    while (!gpio_get(LEFT)) sleep_ms(10);
                    break;
                }
                if (!gpio_get(RIGHT)) {
                    current_palette = (current_palette + 1) % 4;
                    apply_palette(current_palette);
                    while (!gpio_get(RIGHT)) sleep_ms(10);
                    break;
                }
                if (!gpio_get(B)) {
                    mode = 0;
                    while (!gpio_get(B))    sleep_ms(10);
                    break;
                }

            } else if (mode == 4) {
                /* ── brightness navigation ── */
                if (!gpio_get(LEFT)) {
                    if (s_bright_pct > 10) s_bright_pct -= 10;
                    set_brightness((uint8_t)(s_bright_pct * 255 / 100));
                    while (!gpio_get(LEFT)) sleep_ms(10);
                    break;
                }
                if (!gpio_get(RIGHT)) {
                    if (s_bright_pct < 100) s_bright_pct += 10;
                    set_brightness((uint8_t)(s_bright_pct * 255 / 100));
                    while (!gpio_get(RIGHT)) sleep_ms(10);
                    break;
                }
                if (!gpio_get(B)) {
                    mode = 0;
                    while (!gpio_get(B)) sleep_ms(10);
                    break;
                }
            }
            sleep_ms(10);
        }
    }

game_selected:
    /* Wait for the last menu-frame DMA to complete.
     * In non-sesquialteral mode dma_is_busy() always returns false, so
     * we just sleep long enough for the single bulk transfer (≈14 ms at
     * 62.5 MHz SPI).  Then show a LOADING screen — still in menu mode so
     * no DMA-IRQ chain is active.  main.c will call vid_game_start() after
     * sdrom_preload_to_flash() to safely enable sesquialteral game mode. */
    sleep_ms(20);
    for (int i = 0; i < 240*240; i++) g_fb[i] = RGB565(0, 0, 0);
    draw_text_centered(100, "LOADING", palettes[current_palette][2]);
    draw_text_centered(120, "PLEASE WAIT", palettes[current_palette][1]);
    st7789::update();
    sleep_ms(20);   /* let LOADING screen DMA complete before flash writes */
    /* Return here — DO NOT enable sesquialteral.  vid_game_start() does
     * that after flash programming is done. */
}
