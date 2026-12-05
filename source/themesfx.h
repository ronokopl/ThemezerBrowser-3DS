#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

// Custom HOME Menu sound effects of a theme: decompresses body_LZ.bin, finds its CWAV sounds and plays them.
#define TSFX_MAX 8
extern const char *TSFX_NAME[TSFX_MAX];

// Parses a (LZ11-compressed) theme body. Returns the number of playable sounds (0 = none), -1 on bad data.
int tsfx_load(const u8 *body_lz, size_t len, char *err, size_t errlen);
void tsfx_clear(void);
int tsfx_count(void);
float tsfx_seconds(int i);
void tsfx_play(int i);
