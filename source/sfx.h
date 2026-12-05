#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

enum { S_MOVE, S_SELECT, S_BACK, S_TAB, S_PAGE, S_ERROR, S_QUEUE, S_DONE, S_TOGGLE, S_OPEN, S_COUNT };
enum { SV_CHIP, SV_CHILL, SV_SHOP, SV_COUNT };
extern const char *SFX_VARIANT_NAME[SV_COUNT];

bool sfx_init(void);            // false if the DSP firmware is missing (sounds then stay silent)
void sfx_exit(void);
void sfx_set_variant(int v);    // re-synthesizes the UI sounds
void sfx_set_enabled(bool on);
void sfx_play(int id);

// BGM preview (Ogg Vorbis in memory; takes ownership of data). Loops until stopped.
bool bgm_play(u8 *data, size_t len);
void bgm_stop(void);
bool bgm_playing(void);
float bgm_level(void);          // rough current loudness 0..1 for a visualizer
