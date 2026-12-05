#include "plaza.h"
#include <ctype.h>
#include <jansson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BASE "https://themeplaza.art"

static void url_escape(const char *s, char *out, size_t cap)
{
	size_t o = 0;
	for (; *s && o + 4 < cap; s++) {
		unsigned char c = *s;
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = c;
		else o += snprintf(out + o, cap - o, "%%%02X", c);
	}
	out[o] = 0;
}

const char *const PLZ_SORT_NAME[PLZ_SORT_COUNT] = { "Newest", "Most downloaded", "Most liked" };

void plaza_list_url(int kind, const char *query, int sort, int page, char *out, size_t cap)
{
	if (sort != PLZ_NEWEST && (!query || !query[0])) {
		snprintf(out, cap, PLAZA_TOP_URL "?sort=%d", sort); // same file for every page; the query only splits the cache
		return;
	}
	char q[400];
	url_escape(query ? query : "", q, sizeof q);
	int ppage = (page - 1) / 3 + 1;
	snprintf(out, cap, BASE "/api/anemone/v1/list?page=%d&category=%d&query=%s", ppage, kind + 1, q);
}

void plaza_fill_urls(Item *it, int kind, const char *hex)
{
	const char *id = hex + 1;
	it->kind = kind;
	snprintf(it->hex, sizeof it->hex, "%s", hex);
	snprintf(it->thumb, sizeof it->thumb, BASE "/download/%s/preview", id);
	snprintf(it->sd, sizeof it->sd, "%s", it->thumb);
	snprintf(it->top, sizeof it->top, "%s", it->thumb);
	if (kind == K_BADGE) it->bottom[0] = 0;
	else snprintf(it->bottom, sizeof it->bottom, "%s", it->thumb);   // same picture: split into top/bottom halves
	snprintf(it->dl, sizeof it->dl, BASE "/download/%s", id);
	it->bgm_url[0] = it->body_url[0] = 0;
	if (kind == K_THEME) { snprintf(it->bgm_url, sizeof it->bgm_url, BASE "/download/%s/bgm", id); it->bgm = true; }
	if (!it->name[0]) snprintf(it->name, sizeof it->name, "Theme Plaza #%s", id);
}

bool plaza_is_blocked(const unsigned char *b, size_t len)
{
	size_t i = 0;
	while (i < len && isspace(b[i])) i++;
	return i < len && b[i] == '<';
}

int plaza_parse_list(int kind, const char *json, size_t len, int page, Item **out, int *total, int *pages, char *err, size_t errlen)
{
	*out = NULL; *total = 0; *pages = 0;
	if (plaza_is_blocked((const unsigned char *)json, len)) { snprintf(err, errlen, "Theme Plaza is rate-limiting us - wait a minute and retry"); return -1; }
	json_error_t je;
	json_t *root = json_loadb(json, len, 0, &je);
	if (!root) { snprintf(err, errlen, "Theme Plaza sent something unexpected"); return -1; }
	json_t *ok = json_object_get(root, "success");
	if (!json_is_true(ok)) {
		json_decref(root);
		return 0;                       // "No items found"
	}
	int pp = (int)json_integer_value(json_object_get(root, "pages"));
	json_t *arr = json_object_get(root, "items");
	int n_all = json_is_array(arr) ? (int)json_array_size(arr) : 0;
	*pages = pp * 3;
	*total = pp > 1 ? (pp - 1) * PLAZA_PER_PAGE + n_all : n_all;
	int slice = (page - 1) % 3, start = slice * PER_PAGE;
	int n = n_all - start;
	if (n > PER_PAGE) n = PER_PAGE;
	if (n < 0) n = 0;
	// trim the grid page count on the last list page
	if (pp && (page - 1) / 3 + 1 == pp) *pages = (pp - 1) * 3 + (n_all + PER_PAGE - 1) / PER_PAGE;
	Item *its = n ? calloc(n, sizeof *its) : NULL;
	for (int i = 0; i < n; i++) {
		char hex[12];
		snprintf(hex, sizeof hex, "P%lld", (long long)json_integer_value(json_array_get(arr, start + i)));
		plaza_fill_urls(&its[i], kind, hex);
	}
	json_decref(root);
	*out = its;
	return n;
}

int plaza_parse_top(int kind, int sort, const char *json, size_t len, int page, Item **out, int *total, int *pages, char *err, size_t errlen)
{
	static const char *const CAT[3] = { "themes", "splashes", "badges" };
	*out = NULL; *total = 0; *pages = 0;
	json_error_t je;
	json_t *root = json_loadb(json, len, 0, &je);
	if (!root) { snprintf(err, errlen, "The saved Theme Plaza top list is damaged"); return -1; }
	json_t *arr = json_object_get(json_object_get(root, kind >= 0 && kind < 3 ? CAT[kind] : "themes"),
	                              sort == PLZ_LIKES ? "most-liked" : "most-downloaded");
	int n_all = json_is_array(arr) ? (int)json_array_size(arr) : 0;
	*total = n_all;
	*pages = (n_all + PER_PAGE - 1) / PER_PAGE;
	int start = (page - 1) * PER_PAGE, n = n_all - start;
	if (n > PER_PAGE) n = PER_PAGE;
	if (n < 0) n = 0;
	Item *its = n ? calloc(n, sizeof *its) : NULL;
	for (int i = 0; i < n; i++) {
		char hex[12];
		snprintf(hex, sizeof hex, "P%lld", (long long)json_integer_value(json_array_get(arr, start + i)));
		plaza_fill_urls(&its[i], kind, hex);
	}
	json_decref(root);
	*out = its;
	return n;
}

void plaza_query_url(const char *hex, char *out, size_t cap)
{
	snprintf(out, cap, BASE "/api/anemone/v1/query?item_id=%s", hex + 1);
}

static void str(json_t *o, const char *k, char *out, size_t cap)
{
	const char *s = json_string_value(json_object_get(o, k));
	if (s) snprintf(out, cap, "%s", s);
}

int plaza_parse_query(const char *json, size_t len, Item *it, char *err, size_t errlen)
{
	if (plaza_is_blocked((const unsigned char *)json, len)) { snprintf(err, errlen, "Theme Plaza is rate-limiting us - wait a minute"); return -1; }
	json_error_t je;
	json_t *root = json_loadb(json, len, 0, &je);
	if (!root || !json_is_true(json_object_get(root, "success"))) {
		snprintf(err, errlen, "Item not found on Theme Plaza");
		if (root) json_decref(root);
		return -1;
	}
	str(root, "title", it->name, sizeof it->name);
	str(root, "author", it->creator, sizeof it->creator);
	str(root, "description", it->desc, sizeof it->desc);
	it->downloads = (int)json_integer_value(json_object_get(root, "download_count"));
	it->saves = (int)json_integer_value(json_object_get(root, "likes"));
	it->nsfw = json_integer_value(json_object_get(root, "nsfw")) != 0;
	json_t *tags = json_object_get(root, "tags");
	it->tags[0] = 0;
	if (json_is_array(tags)) {
		size_t o = 0;
		for (size_t i = 0; i < json_array_size(tags) && o + 4 < sizeof it->tags; i++) {
			const char *t = json_string_value(json_array_get(tags, i));
			if (t) o += snprintf(it->tags + o, sizeof it->tags - o, "%s%s", o ? ", " : "", t);
		}
	}
	json_t *md = json_object_get(root, "metadata");
	if (json_is_object(md) && it->kind == K_THEME) {
		json_t *b = json_object_get(md, "enable_bgm");
		if (b) it->bgm = json_integer_value(b) != 0;
		it->sfx = false;   // sounds would need the whole theme download
		json_t *c = json_object_get(md, "custom_sfx");
		(void)c;
	}
	json_decref(root);
	return 1;
}
