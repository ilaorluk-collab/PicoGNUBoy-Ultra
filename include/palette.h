#ifndef PALETTE_H
#define PALETTE_H

#include "defs.h"
#include <stdint.h>

// Оригинальные функции
void pal_lock(byte n);
void pal_release(byte n);
void pal_expire();
void pal_set332();
byte pal_getcolor(int c, int r, int g, int b);

// Наши новые функции для смены палитры
#ifdef __cplusplus
extern "C" {
#endif

void gb_set_palette(int index);
extern const char* gb_palette_names[4];
extern int current_gb_palette;

#ifdef __cplusplus
}
#endif

#endif // PALETTE_H