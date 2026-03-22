#include "palette.h"
#include "fb.h"
#include "regs.h"
#include "lcd.h"
#include <stdio.h>
#include <stdint.h>

extern struct scan scan;

static const uint16_t gb_palettes[4][4] = {
    {
        0xFED8,
        0xF690,
        0xCD43,
        0x6A0D
    },
    {
        0xE79A,
        0xB652,
        0x7C8C,
        0x4286
    },
    {
        0xD5BF,
        0x2CDD,
        0x1B36,
        0x118C
    },
    {
        0xD6B5,
        0xAD75,
        0x7C94,
        0x3949
    }
};

const char* gb_palette_names[4] = {
    "Pastel Blue",
    "Classic Green",
    "Pastel Orange",
    "Pastel Purple"
};

int current_gb_palette = 0;
uint16_t current_palette_colors[4] = {0};

extern struct fb fb;

void gb_set_palette(int index) {
    if(index < 0 || index >= 4) index = 0;
    current_gb_palette = index;
    
    for(int i = 0; i < 4; i++) {
        current_palette_colors[i] = gb_palettes[current_gb_palette][i];
    }
    
    lcd_set_dmg_palette((uint16_t*)gb_palettes[current_gb_palette]);
    pal_dirty();
    
    fb.dirty = 1;
}

void pal_lock(byte n) {
}

void pal_release(byte n) {
}

void pal_expire() {
}

void pal_set332() {
}

byte pal_getcolor(int c, int r, int g, int b) {
    return 0;
}
