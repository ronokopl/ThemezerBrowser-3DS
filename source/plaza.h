#pragma once
// Theme Plaza (themeplaza.art) client, using the small public JSON API that Anemone3DS uses.
// Item ids are stored in Item.hex as "P<number>" so they never clash with Themezer ids.
#include "api.h"
#include <string.h>

#define PLAZA_HOST "themeplaza.art"
#define PLAZA_PER_PAGE 24          // ids per list page; shown as 3 grid pages of 8

static inline bool is_plaza_hex(const char *hex) { return hex && hex[0] == 'P'; }

// Sort orders for Theme Plaza. The app API only lists newest first, so "most downloaded" and
// "most liked" come from a saved top list (plaza_top.json in the GitHub repo, a copy in romfs).
enum { PLZ_NEWEST, PLZ_DOWNLOADS, PLZ_LIKES, PLZ_SORT_COUNT };
extern const char *const PLZ_SORT_NAME[PLZ_SORT_COUNT];
#define PLAZA_TOP_URL "https://raw.githubusercontent.com/ronokopl/ThemezerBrowser-3DS/main/plaza_top.json"
#define PLAZA_TOP_ROMFS "romfs:/plaza_top.json"

// List URL for grid page `page` (1-based, 8 per page) of kind with optional search text.
// With a sort other than newest and no search text this is the saved top list.
void plaza_list_url(int kind, const char *query, int sort, int page, char *out, size_t cap);
static inline bool plaza_is_top_url(const char *u) { return u && strstr(u, "plaza_top.json") != NULL; }
// Parses the saved top list into the 8 items of grid page `page`.
int plaza_parse_top(int kind, int sort, const char *json, size_t len, int page, Item **out, int *total, int *pages, char *err, size_t errlen);
// Parses a list answer into the 8 items of grid page `page`. Returns count, -1 on error (err filled).
int plaza_parse_list(int kind, const char *json, size_t len, int page, Item **out, int *total, int *pages, char *err, size_t errlen);
// Detail URL for one item, and parsing it into it (keeps the URLs already set).
void plaza_query_url(const char *hex, char *out, size_t cap);
int plaza_parse_query(const char *json, size_t len, Item *it, char *err, size_t errlen);
// Fills thumbnail/preview/BGM/download URLs for an item id.
void plaza_fill_urls(Item *it, int kind, const char *hex);
// True if a response body is Cloudflare's HTML challenge instead of JSON/data.
bool plaza_is_blocked(const unsigned char *body, size_t len);
