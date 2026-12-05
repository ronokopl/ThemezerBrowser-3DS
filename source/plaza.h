#pragma once
// Theme Plaza (themeplaza.art) client, using the small public JSON API that Anemone3DS uses.
// Item ids are stored in Item.hex as "P<number>" so they never clash with Themezer ids.
#include "api.h"

#define PLAZA_HOST "themeplaza.art"
#define PLAZA_PER_PAGE 24          // ids per list page; shown as 3 grid pages of 8

static inline bool is_plaza_hex(const char *hex) { return hex && hex[0] == 'P'; }

// List URL for grid page `page` (1-based, 8 per page) of kind with optional search text.
void plaza_list_url(int kind, const char *query, int page, char *out, size_t cap);
// Parses a list answer into the 8 items of grid page `page`. Returns count, -1 on error (err filled).
int plaza_parse_list(int kind, const char *json, size_t len, int page, Item **out, int *total, int *pages, char *err, size_t errlen);
// Detail URL for one item, and parsing it into it (keeps the URLs already set).
void plaza_query_url(const char *hex, char *out, size_t cap);
int plaza_parse_query(const char *json, size_t len, Item *it, char *err, size_t errlen);
// Fills thumbnail/preview/BGM/download URLs for an item id.
void plaza_fill_urls(Item *it, int kind, const char *hex);
// True if a response body is Cloudflare's HTML challenge instead of JSON/data.
bool plaza_is_blocked(const unsigned char *body, size_t len);
