#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>
#include "image.h"

#define API_URL "https://api.themezer.net/graphql"
#define SITE_URL "https://themezer.net"

enum { K_THEME, K_SPLASH, K_BADGE, K_COUNT };
extern const char *KIND_NAME[K_COUNT];   // "Themes", ...
extern const char *KIND_ONE[K_COUNT];    // "Theme", ...
extern const char *KIND_PATH[K_COUNT];   // "themes", "splashes", "badge-sets"

enum { T_NONE, T_LOADING, T_READY, T_FAIL, T_SHOWN };

typedef struct {
	int kind;
	char hex[12];
	char name[96];
	char creator[48];
	char desc[400];
	char tags[200];        // "a, b, c"
	int downloads, saves, badges;
	bool nsfw, ai, bgm, sfx, cursor, folders, gamecard;
	char thumb[300];       // collage thumbnail (JPEG)
	char sd[300];          // bigger collage (JPEG)
	char top[300];         // full top-screen image (PNG), theme/splash; badge preview
	char bottom[300];      // full bottom-screen image (PNG)
	char bgm_url[300];     // BGM preview (Ogg Vorbis), themes only
	char body_url[300];    // body_LZ.bin (holds the custom sound effects), themes only
	char dl[128];          // download URL (zip)
	// thumbnail (worker fills, main uploads)
	int tstate;
	Pixels tpx;
	int mstate;            // Theme Plaza details: 0 none, 1 loading, 2 done, 3 failed
} Item;

// Filters, matching the site's "Search & Filter" panel.
enum { SORT_TRENDING, SORT_DOWNLOADS, SORT_SAVES, SORT_CREATED, SORT_UPDATED, SORT_RELEVANCE, SORT_COUNT };
extern const char *SORT_LABEL[SORT_COUNT];
enum { TRI_ANY, TRI_YES, TRI_NO };
enum { F_BGM, F_CURSOR, F_FOLDERS, F_GAMECARD, F_SFX, F_COUNT };
extern const char *FEATURE_LABEL[F_COUNT];
extern const char *CREATED_LABEL[5];
extern const char *TOP_DRAW[5], *TOP_FRAME[4], *BOT_DRAW[4], *BOT_FRAME[6]; // [0] = "Any type"
#define NCOLORS 11
extern const char *COLOR_LABEL[NCOLORS];
extern const u32 COLOR_RGB[NCOLORS];
#define MAX_TAGS 8
#define TAG_LEN 48
typedef struct { char key[TAG_LEN]; char name[TAG_LEN]; int count; } TagOpt;

typedef struct {
	int sort, asc;
	int created;          // CREATED_LABEL index
	int nsfw;             // 0 hide, 1 show, 2 only (needs login)
	int ai;               // 0 show, 1 hide, 2 only
	int feat[F_COUNT];    // TRI_*
	int top_draw, top_frame, bot_draw, bot_frame;
	int color;            // COLOR_LABEL index
	int ntags;            // active tags (all must match)
	char tag_key[MAX_TAGS][TAG_LEN], tag_name[MAX_TAGS][TAG_LEN];
	char query[128];
} Filters;

void filters_reset(Filters *f);

#define PER_PAGE 8

// JSON bodies for POSTing to API_URL (malloc'd, caller frees)
char *api_build_search(int kind, const Filters *f, int page, bool logged_in);
char *api_build_single(int kind, const char *hex);
char *api_build_me(void);
// Tags that go with the current filters, most used first (the site's tag list). With search set: tags whose
// name contains it (used ones first, then every other tag on Themezer).
char *api_build_tags(int kind, const Filters *f, bool logged_in, const char *search);
int api_parse_tags(int kind, const char *json, size_t len, const char *search, TagOpt *out, int max, char *err, size_t errlen);

// Parsers. Return item count (>= 0) or -1 with err filled.
int api_parse_search(int kind, const char *json, size_t len, Item **out, int *total, int *pages, char *err, size_t errlen);
int api_parse_single(int kind, const char *json, size_t len, Item *out, char *err, size_t errlen);
// Fills username/nsfw_mode; returns 1 logged in, 0 not, -1 error.
int api_parse_me(const char *json, size_t len, char *user, size_t ucap, char *mode, size_t mcap, char *err, size_t errlen);

void api_free_items(Item *it, int n);
