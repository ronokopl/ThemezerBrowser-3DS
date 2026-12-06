// Themezer GraphQL API (https://api.themezer.net/graphql), 3DS section only.
#include "api.h"
#include <jansson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

const char *KIND_NAME[K_COUNT] = { "Themes", "Splashes", "Badge Sets" };
const char *KIND_ONE[K_COUNT] = { "Theme", "Splash", "Badge Set" };
const char *KIND_PATH[K_COUNT] = { "themes", "splashes", "badge-sets" };
const char *SORT_LABEL[SORT_COUNT] = { "Trending now", "Most downloaded", "Most saved", "Newest", "Recently updated", "Relevance" };
static const char *SORT_ENUM[SORT_COUNT] = { "Trending", "Downloads", "Saves", "Created", "Updated", "Relevance" };
const char *FEATURE_LABEL[F_COUNT] = { "BGM", "Custom cursor", "Custom folders", "Custom gamecard icon", "Custom SFX" };
static const char *FEATURE_ARG[F_COUNT] = { "hasBgm", "hasCustomCursor", "hasCustomFolderModel", "hasCustomGamecardIcon", "hasCustomSfx" };
const char *CREATED_LABEL[5] = { "Any time", "Past day", "Past week", "Past month", "Past year" };
static const int CREATED_DAYS[5] = { 0, 1, 7, 30, 365 };
const char *TOP_DRAW[5] = { "Any type", "None", "Solid color", "Solid + squares", "Texture" };
static const char *TOP_DRAW_E[5] = { 0, "None", "SolidColor", "SolidColorWithTexturedSquares", "Texture" };
const char *TOP_FRAME[4] = { "Any type", "No scroll", "Regular scroll", "Slow scroll" };
static const char *TOP_FRAME_E[4] = { 0, "NoScroll", "RegularScroll", "SlowScroll" };
const char *BOT_DRAW[4] = { "Any type", "None", "Solid color", "Texture" };
static const char *BOT_DRAW_E[4] = { 0, "None", "SolidColor", "Texture" };
const char *BOT_FRAME[6] = { "Any type", "No scroll", "Regular scroll", "Slow scroll", "Flipbook loop", "Flipbook ping-pong" };
static const char *BOT_FRAME_E[6] = { 0, "NoScroll", "RegularScroll", "SlowScroll", "FlipbookLoop", "FlipbookPingPong" };
const char *COLOR_LABEL[NCOLORS] = { "Any", "Red", "Orange", "Yellow", "Green", "Teal", "Blue", "Purple", "Pink", "Black", "White" };
const u32 COLOR_RGB[NCOLORS] = { 0, 0xE53935, 0xFB8C00, 0xFDD835, 0x43A047, 0x00ACC1, 0x1E88E5, 0x8E24AA, 0xEC407A, 0x111111, 0xF5F5F5 };

void filters_reset(Filters *f)
{
	memset(f, 0, sizeof *f);
}

// ---------------------------------------------------------------- query building
typedef struct { char *s; size_t len, cap; } Str;

static void sadd(Str *s, const char *t)
{
	size_t k = strlen(t);
	if (s->len + k + 1 > s->cap) {
		size_t nc = s->cap ? s->cap * 2 : 1024;
		while (nc < s->len + k + 1) nc *= 2;
		s->s = realloc(s->s, nc);
		s->cap = nc;
	}
	memcpy(s->s + s->len, t, k + 1);
	s->len += k;
}

// GraphQL string literal (JSON escaping is valid GraphQL escaping)
static void sadd_lit(Str *s, const char *t)
{
	json_t *j = json_string(t);
	char *e = j ? json_dumps(j, JSON_ENCODE_ANY) : NULL;
	sadd(s, e ? e : "\"\"");
	free(e);
	json_decref(j);
}

static const char *FIELDS_COMMON =
	"hexId name description downloadCount saveCount isNSFW isAIGenerated tags { name } creator { username } "
	"collagePreview { thumbUrl sdUrl } downloadUrl ";
static const char *FIELDS_THEME =
	"topImageUrl bottomImageUrl bgmPreviewUrl hasCustomSfx hasCustomCursor hasCustomFolderModel hasCustomGamecardIcon "
	"assets { bodyLzUrl }";
static const char *FIELDS_SPLASH = "assets { splashUrl splashBottomUrl previewUrl }";
static const char *FIELDS_BADGE = "badgeCount assets { previewUrl }";

static const char *NS[K_COUNT] = { "theme", "splash", "badge" };
static const char *LISTF[K_COUNT] = { "themes", "splashes", "badgeSets" };
static const char *ONEF[K_COUNT] = { "theme", "splash", "badgeSet" };

static void add_fields(Str *s, int kind)
{
	sadd(s, FIELDS_COMMON);
	sadd(s, kind == K_THEME ? FIELDS_THEME : kind == K_SPLASH ? FIELDS_SPLASH : FIELDS_BADGE);
}

static char *wrap_query(Str *q)
{
	json_t *o = json_pack("{s:s}", "query", q->s);
	char *out = json_dumps(o, JSON_COMPACT);
	json_decref(o);
	free(q->s);
	return out;
}

// Filter arguments shared by the list and the tag suggestions (no leading comma for the first one).
static void add_filter_args(Str *q, int kind, const Filters *f, bool logged_in, bool tags)
{
	char tmp[160];
	if (f->query[0]) { sadd(q, ", query: "); sadd_lit(q, f->query); }
	if (tags && f->ntags) {
		sadd(q, ", activeTags: [");
		for (int i = 0; i < f->ntags; i++) { if (i) sadd(q, ", "); sadd_lit(q, f->tag_key[i]); }
		sadd(q, "]");
	}
	if (!logged_in || f->nsfw == 0) sadd(q, ", isNSFW: false");
	else if (f->nsfw == 2) sadd(q, ", isNSFW: true");
	if (f->ai == 1) sadd(q, ", isAIGenerated: false");
	else if (f->ai == 2) sadd(q, ", isAIGenerated: true");
	if (f->created > 0 && f->created < 5) {
		time_t t = time(NULL) - (time_t)CREATED_DAYS[f->created] * 86400;
		struct tm *g = gmtime(&t);
		strftime(tmp, sizeof tmp, ", createdAtFrom: \"%Y-%m-%dT%H:%M:%S.000Z\"", g);
		sadd(q, tmp);
	}
	if (f->color > 0 && f->color < NCOLORS) {
		snprintf(tmp, sizeof tmp, ", colorHex: \"#%06lX\"", (unsigned long)COLOR_RGB[f->color]);
		sadd(q, tmp);
	}
	if (kind == K_THEME) {
		for (int i = 0; i < F_COUNT; i++) {
			if (f->feat[i] == TRI_ANY) continue;
			snprintf(tmp, sizeof tmp, ", %s: %s", FEATURE_ARG[i], f->feat[i] == TRI_YES ? "true" : "false");
			sadd(q, tmp);
		}
		if (f->top_draw > 0) { snprintf(tmp, sizeof tmp, ", topDrawType: %s", TOP_DRAW_E[f->top_draw]); sadd(q, tmp); }
		if (f->top_frame > 0) { snprintf(tmp, sizeof tmp, ", topFrameType: %s", TOP_FRAME_E[f->top_frame]); sadd(q, tmp); }
		if (f->bot_draw > 0) { snprintf(tmp, sizeof tmp, ", bottomDrawType: %s", BOT_DRAW_E[f->bot_draw]); sadd(q, tmp); }
		if (f->bot_frame > 0) { snprintf(tmp, sizeof tmp, ", bottomFrameType: %s", BOT_FRAME_E[f->bot_frame]); sadd(q, tmp); }
	}
}

char *api_build_search(int kind, const Filters *f, int page, bool logged_in)
{
	Str q = { 0 };
	char tmp[160];
	sadd(&q, "{ threeDs { ");
	sadd(&q, NS[kind]);
	sadd(&q, " { ");
	sadd(&q, LISTF[kind]);
	sadd(&q, "(");
	int sort = f->sort;
	if (sort == SORT_RELEVANCE && !f->query[0]) sort = SORT_TRENDING;
	snprintf(tmp, sizeof tmp, "sort: %s, order: %s, paginationArgs: { limit: %d, page: %d }",
	         SORT_ENUM[sort], f->asc ? "Asc" : "Desc", PER_PAGE, page);
	sadd(&q, tmp);
	add_filter_args(&q, kind, f, logged_in, true);
	sadd(&q, ") { pageInfo { itemCount pageCount } nodes { ");
	add_fields(&q, kind);
	sadd(&q, " } } } } }");
	return wrap_query(&q);
}

static const char *SUGF[K_COUNT] = { "suggestedThemeTags", "suggestedSplashTags", "suggestedBadgeSetTags" };

char *api_build_tags(int kind, const Filters *f, bool logged_in, const char *search)
{
	Str q = { 0 };
	sadd(&q, "{ ");
	if (search && search[0]) { sadd(&q, "tags(limit: 100, query: "); sadd_lit(&q, search); sadd(&q, ") { key name } "); }
	sadd(&q, "threeDs { ");
	sadd(&q, NS[kind]);
	sadd(&q, " { ");
	sadd(&q, SUGF[kind]);
	sadd(&q, "(limit: 50");
	if (search && search[0]) {
		// tags of the items that match the words, so the most used matching tags come first
		Filters g = *f;
		snprintf(g.query, sizeof g.query, "%s", search);
		g.ntags = 0;
		add_filter_args(&q, kind, &g, logged_in, false);
	} else {
		add_filter_args(&q, kind, f, logged_in, true);
	}
	sadd(&q, ") { key name usageCount } } } }");
	return wrap_query(&q);
}

char *api_build_single(int kind, const char *hex)
{
	Str q = { 0 };
	sadd(&q, "{ threeDs { ");
	sadd(&q, NS[kind]);
	sadd(&q, " { ");
	sadd(&q, ONEF[kind]);
	sadd(&q, "(hexId: ");
	sadd_lit(&q, hex);
	sadd(&q, ") { ");
	add_fields(&q, kind);
	sadd(&q, " } } } }");
	return wrap_query(&q);
}

char *api_build_me(void)
{
	Str q = { 0 };
	sadd(&q, "{ auth { me { username nsfwMode } } }");
	return wrap_query(&q);
}

// ---------------------------------------------------------------- parsing
static const char *jstr(json_t *o, const char *k)
{
	json_t *v = json_object_get(o, k);
	return json_is_string(v) ? json_string_value(v) : "";
}

static int jint(json_t *o, const char *k)
{
	json_t *v = json_object_get(o, k);
	return json_is_integer(v) ? (int)json_integer_value(v) : 0;
}

static bool jbool(json_t *o, const char *k) { return json_is_true(json_object_get(o, k)); }

// imgproxy preview URLs: drop the cache hash and ask for JPEG instead of WebP
static void jpeg_url(char *dst, size_t cap, const char *src)
{
	if (!src[0]) { dst[0] = 0; return; }
	const char *q = strchr(src, '?');
	int n = q ? (int)(q - src) : (int)strlen(src);
	snprintf(dst, cap, "%.*s@jpg", n, src);
}

static void cpy(char *dst, size_t cap, const char *src) { snprintf(dst, cap, "%s", src); }

// whitespace-collapsed copy of a description
static void clean_text(char *dst, size_t cap, const char *src)
{
	size_t o = 0;
	bool sp = false;
	for (; *src && o + 1 < cap; src++) {
		unsigned char c = *src;
		if (c == '\r' || c == '\n' || c == '\t' || c == ' ') { sp = o > 0; continue; }
		if (sp && o + 2 < cap) dst[o++] = ' ';
		sp = false;
		dst[o++] = c;
	}
	// don't cut a UTF-8 sequence in half
	while (o > 0 && ((unsigned char)dst[o - 1] & 0xC0) == 0x80) o--;
	if (o > 0 && ((unsigned char)dst[o - 1] & 0xC0) == 0xC0) o--;
	dst[o] = 0;
}

static void parse_item(int kind, json_t *n, Item *it)
{
	memset(it, 0, sizeof *it);
	it->kind = kind;
	cpy(it->hex, sizeof it->hex, jstr(n, "hexId"));
	clean_text(it->name, sizeof it->name, jstr(n, "name"));
	clean_text(it->desc, sizeof it->desc, jstr(n, "description"));
	cpy(it->creator, sizeof it->creator, jstr(json_object_get(n, "creator"), "username"));
	it->downloads = jint(n, "downloadCount");
	it->saves = jint(n, "saveCount");
	it->nsfw = jbool(n, "isNSFW");
	it->ai = jbool(n, "isAIGenerated");
	json_t *tags = json_object_get(n, "tags");
	size_t ti;
	json_t *tv;
	json_array_foreach(tags, ti, tv) {
		const char *t = jstr(tv, "name");
		size_t l = strlen(it->tags);
		if (l + strlen(t) + 3 >= sizeof it->tags) break;
		snprintf(it->tags + l, sizeof it->tags - l, "%s%s", l ? ", " : "", t);
	}
	json_t *cp = json_object_get(n, "collagePreview");
	jpeg_url(it->thumb, sizeof it->thumb, jstr(cp, "thumbUrl"));
	jpeg_url(it->sd, sizeof it->sd, jstr(cp, "sdUrl"));
	cpy(it->dl, sizeof it->dl, jstr(n, "downloadUrl"));
	json_t *as = json_object_get(n, "assets");
	if (kind == K_THEME) {
		cpy(it->top, sizeof it->top, jstr(n, "topImageUrl"));
		cpy(it->bottom, sizeof it->bottom, jstr(n, "bottomImageUrl"));
		cpy(it->bgm_url, sizeof it->bgm_url, jstr(n, "bgmPreviewUrl"));
		it->bgm = it->bgm_url[0] != 0;
		it->sfx = jbool(n, "hasCustomSfx");
		cpy(it->body_url, sizeof it->body_url, jstr(as, "bodyLzUrl"));
		it->cursor = jbool(n, "hasCustomCursor");
		it->folders = jbool(n, "hasCustomFolderModel");
		it->gamecard = jbool(n, "hasCustomGamecardIcon");
	} else if (kind == K_SPLASH) {
		cpy(it->top, sizeof it->top, jstr(as, "splashUrl"));
		cpy(it->bottom, sizeof it->bottom, jstr(as, "splashBottomUrl"));
	} else {
		it->badges = jint(n, "badgeCount");
		cpy(it->top, sizeof it->top, jstr(as, "previewUrl"));
	}
	if (!it->dl[0] && it->hex[0])
		snprintf(it->dl, sizeof it->dl, "https://api.themezer.net/3ds/%s/%s/download", KIND_PATH[kind], it->hex);
}

static json_t *load(const char *json, size_t len, char *err, size_t errlen)
{
	json_error_t je;
	json_t *root = json_loadb(json, len, 0, &je);
	if (!root) { snprintf(err, errlen, "Bad response from Themezer"); return NULL; }
	json_t *errs = json_object_get(root, "errors");
	if (json_array_size(errs) && !json_object_get(root, "data")) {
		snprintf(err, errlen, "%s", jstr(json_array_get(errs, 0), "message"));
		json_decref(root);
		return NULL;
	}
	return root;
}

static json_t *kind_ns(json_t *root, int kind)
{
	return json_object_get(json_object_get(json_object_get(root, "data"), "threeDs"), NS[kind]);
}

int api_parse_search(int kind, const char *json, size_t len, Item **out, int *total, int *pages, char *err, size_t errlen)
{
	*out = NULL;
	*total = *pages = 0;
	json_t *root = load(json, len, err, errlen);
	if (!root) return -1;
	json_t *conn = json_object_get(kind_ns(root, kind), LISTF[kind]);
	json_t *nodes = json_object_get(conn, "nodes");
	if (!json_is_array(nodes)) {
		json_t *errs = json_object_get(root, "errors");
		snprintf(err, errlen, "%s", json_array_size(errs) ? jstr(json_array_get(errs, 0), "message") : "No results");
		json_decref(root);
		return -1;
	}
	json_t *pi = json_object_get(conn, "pageInfo");
	*total = jint(pi, "itemCount");
	*pages = jint(pi, "pageCount");
	int n = (int)json_array_size(nodes);
	Item *items = n ? calloc(n, sizeof *items) : NULL;
	if (n && !items) { json_decref(root); snprintf(err, errlen, "Out of memory"); return -1; }
	for (int i = 0; i < n; i++) parse_item(kind, json_array_get(nodes, i), &items[i]);
	json_decref(root);
	*out = items;
	return n;
}

int api_parse_single(int kind, const char *json, size_t len, Item *out, char *err, size_t errlen)
{
	json_t *root = load(json, len, err, errlen);
	if (!root) return -1;
	json_t *n = json_object_get(kind_ns(root, kind), ONEF[kind]);
	if (!json_is_object(n)) {
		snprintf(err, errlen, "Not found (removed or private)");
		json_decref(root);
		return -1;
	}
	parse_item(kind, n, out);
	json_decref(root);
	return 1;
}

int api_parse_me(const char *json, size_t len, char *user, size_t ucap, char *mode, size_t mcap, char *err, size_t errlen)
{
	json_t *root = load(json, len, err, errlen);
	if (!root) return -1;
	json_t *me = json_object_get(json_object_get(json_object_get(root, "data"), "auth"), "me");
	int r = 0;
	if (json_is_object(me)) {
		snprintf(user, ucap, "%s", jstr(me, "username"));
		snprintf(mode, mcap, "%s", jstr(me, "nsfwMode"));
		r = 1;
	}
	json_decref(root);
	return r;
}

void api_free_items(Item *it, int n)
{
	if (!it) return;
	for (int i = 0; i < n; i++) img_free(&it[i].tpx);
	free(it);
}

static bool has_ci(const char *hay, const char *needle)
{
	size_t n = strlen(needle);
	for (; *hay; hay++)
		if (!strncasecmp(hay, needle, n)) return true;
	return n == 0;
}

int api_parse_tags(int kind, const char *json, size_t len, const char *search, TagOpt *out, int max, char *err, size_t errlen)
{
	json_error_t je;
	json_t *root = json_loadb(json, len, 0, &je);
	if (!root) { snprintf(err, errlen, "Bad answer from Themezer"); return -1; }
	json_t *data = json_object_get(root, "data");
	if (!json_is_object(data)) {
		json_t *e = json_array_get(json_object_get(root, "errors"), 0);
		snprintf(err, errlen, "%s", e ? jstr(e, "message") : "Themezer sent no data");
		json_decref(root);
		return -1;
	}
	int n = 0;
	bool srch = search && search[0];
	for (int pass = 0; pass < 2 && n < max; pass++) {
		json_t *arr = pass == 0 ? json_object_get(json_object_get(json_object_get(data, "threeDs"), NS[kind]), SUGF[kind])
		                        : json_object_get(data, "tags");
		size_t i;
		json_t *t;
		json_array_foreach(arr, i, t) {
			if (n >= max) break;
			const char *k = jstr(t, "key"), *nm = jstr(t, "name");
			if (!k[0]) continue;
			if (srch && !has_ci(nm, search) && !has_ci(k, search)) continue;
			bool dup = false;
			for (int j = 0; j < n && !dup; j++) dup = !strcmp(out[j].key, k);
			if (dup) continue;
			snprintf(out[n].key, sizeof out[n].key, "%s", k);
			clean_text(out[n].name, sizeof out[n].name, nm[0] ? nm : k);
			out[n].count = jint(t, "usageCount");
			n++;
		}
	}
	json_decref(root);
	return n;
}
