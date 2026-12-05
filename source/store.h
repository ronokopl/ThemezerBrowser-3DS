#pragma once
#include <3ds.h>
#include <stdbool.h>

#define APP_DIR "sdmc:/3ds/ThemezerBrowser"

typedef struct {
	int kind;
	char hex[12];
	char name[96];
	char creator[48];
	char thumb[300];
	char path[256];   // history only
	u64 time;         // seconds since 1970
} Entry;

#define LIST_MAX 400

typedef struct { Entry *e; int n; const char *file; } List;

extern List g_favs, g_hist;

typedef struct {
	int sound_variant;
	bool sound_on;
	bool autoplay_bgm;
	int ui_theme;
	char cookie[2048];
	char user[48];
	char nsfw_mode[16];
} Settings;

extern Settings g_set;

void store_init(void);
void settings_save(void);
void list_save(List *l);
int list_find(List *l, int kind, const char *hex);
// Adds to the front (moving an existing entry there).
void list_add(List *l, const Entry *e);
void list_remove(List *l, int i);
