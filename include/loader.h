

#ifndef __LOADER_H__
#define __LOADER_H__

#ifdef __cplusplus
extern "C" {
#endif


typedef struct loader_s
{
	char *rom;
	char *base;
	char *sram;
	char *state;
	int ramloaded;
} loader_t;


extern loader_t loader;


int rom_load();
int sram_load();
int sram_save();

void loader_init();
void loader_unload(void);
void loader_select_game(int game_id);
/* Select a ROM file on the SD card.  path is a FatFS path, e.g. "0:/game.gb".
 * Calling this overrides any previously selected embedded game.                */
void loader_select_rom_file(const char *path);
void state_save(int n);
void state_load(int n);

#ifdef __cplusplus
}
#endif

#endif


