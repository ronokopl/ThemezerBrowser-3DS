#define _GNU_SOURCE
// Themezer Browser for Nintendo 3DS: browse themezer.net's 3DS section (themes, splashes, badge sets)
// and download them for Anemone3DS through a sequential download queue.
// Top screen: preview + details. Bottom screen: tabs, card grid, filters and touch buttons.
#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "api.h"
#include "badges.h"
#include <dirent.h>
#include "cache.h"
#include "dl.h"
#include "image.h"
#include "net.h"
#include "pair.h"
#include "plaza.h"
#include "qr.h"
#include "sfx.h"
#include "store.h"
#include "themesfx.h"
#include "ui.h"
#include "update.h"

#include "version.h"
#ifndef APP_TITLE
#define APP_TITLE "Themezer Browser"
#define APP_FLAVOR "stable"
#define APP_EXTRA_CREDIT ""
#endif
#define GITHUB_URL "github.com/ronokopl/ThemezerBrowser-3DS"
#define PATREON_URL "patreon.com/ronokopl"
#define COLS 4
#define ROWS 2
#define GRID_Y 30
#define CELL_W 80
#define CELL_H 88
#define PV_W 176
#define PV_H 206

// ================================================================ worker (all browsing network I/O)
static LightLock L;
static LightEvent wake;
static volatile bool quitting;
static NetConn *conn, *conn2;       // conn2: second loader (selected preview first, then thumbnails)
static LightEvent wake2;
static char w_cookie[2048];          // copy of the session for the worker (under L)

enum { SRC_TZ, SRC_TP };
static int src = SRC_TZ;             // content source (Theme Plaza only in the experimental build)
static const char *SRC_NAME[2] = { "Themezer", "Theme Plaza" };

// Theme Plaza sits behind Cloudflare: space requests out and back off when it sends its HTML challenge.
#define PLAZA_GAP_MS 220
#define PLAZA_BACKOFF_MS 30000
static LightLock plz_lk;
static u64 plz_next, plz_block_until;

static volatile int s_gen;           // search
static bool s_pending, s_ready;
static char *s_body;
static int s_kind, s_src, s_page, s_res_gen = -1, s_n, s_total, s_pages;
static Item *s_items;
static char s_err[128];

static volatile int one_gen;         // single item (favorites / history)
static bool one_pending, one_ready, one_ok;
static int one_kind;
static char one_hex[12], one_err[96];
static Item one_item;

static volatile int tg_gen;          // tag suggestions for the filter picker
static bool tg_pending, tg_ready;
static char *tg_body, tg_search[TAG_LEN], tg_err[96];
static int tg_kind, tg_n;
static TagOpt tg_opts[64];

static bool me_pending, me_ready;    // session check
static char me_cookie[2048], me_user[48], me_mode[16], me_err[96];
static int me_res;

static volatile int pv_gen;          // preview picture
static bool pv_pending, pv_ready, pv_ok;
static char pv_url[300];
static Pixels pv_px;
static int pv_res_gen = -1;

static volatile int fl_gen;          // full-screen pictures (top + bottom)
static bool fl_pending, fl_ready;
static char fl_url[2][300];
static Pixels fl_px[2];
static int fl_res_gen = -1;

static volatile int bg_gen;          // BGM preview
static bool bg_pending, bg_ready;
static char bg_url[300], bg_err[96];
static u8 *bg_data;
static size_t bg_len;
static int bg_res_gen = -1;
static volatile u32 bg_now, bg_total;

static volatile int sx_gen;          // theme sound effects (body_LZ.bin)
static bool sx_pending, sx_ready;
static char sx_url[300], sx_err[96];
static u8 *sx_data;
static size_t sx_len;
static int sx_res_gen = -1;

static Item *items;                  // current grid page (freed only by main, under L)
static int nitems;
static volatile int view_gen;

static int fetch_net(NetConn *c, const char *url, const char *post, Buf *b, volatile int *gen, int want, char *err, size_t errlen,
                     volatile u32 *now, volatile u32 *total);
#define NOCACHE -1
// cache_age: NOCACHE, 0 (any age) or max age in seconds. Cached answers come back as HTTP 200.
static int fetch(NetConn *c, const char *url, const char *post, Buf *b, volatile int *gen, int want, char *err, size_t errlen,
                 volatile u32 *now, volatile u32 *total, int cache_age)
{
	const char *key = post ? post : url;
	if (cache_age >= 0) {
		u8 *d; size_t n;
		if (cache_get(key, &d, &n, (u32)cache_age)) {
			free(b->data);
			b->data = d; b->len = n; b->cap = n + 1;
			if (err) err[0] = 0;
			return 200;
		}
	}
	int code = fetch_net(c, url, post, b, gen, want, err, errlen, now, total);
	if (code == 200 && cache_age >= 0 && b->len) cache_put(key, b->data, b->len);
	return code;
}

static int fetch_net(NetConn *c, const char *url, const char *post, Buf *b, volatile int *gen, int want, char *err, size_t errlen,
                 volatile u32 *now, volatile u32 *total)
{
	char ck[2048];
	bool plaza = strstr(url, PLAZA_HOST) != NULL;
	if (plaza) {
		LightLock_Lock(&plz_lk);
		u64 now = osGetTime();
		if (now < plz_block_until) {
			LightLock_Unlock(&plz_lk);
			if (err) snprintf(err, errlen, "Theme Plaza asked us to slow down - try again in %d s", (int)((plz_block_until - now) / 1000) + 1);
			return -1000;
		}
		u64 at = plz_next > now ? plz_next : now;
		plz_next = at + PLAZA_GAP_MS;
		LightLock_Unlock(&plz_lk);
		if (at > now) svcSleepThread((s64)(at - now) * 1000000LL);
	}
	LightLock_Lock(&L);
	snprintf(ck, sizeof ck, "%s", w_cookie);
	LightLock_Unlock(&L);
	NetReq r = { .url = url, .post_json = post, .cookie = ck, .out = b, .gen = gen, .want = want,
	             .err = err, .errlen = errlen, .now = now, .total = total };
	int code = net_do(c, &r);
	if (plaza && code == 200 && b && plaza_is_blocked(b->data, b->len)) {
		LightLock_Lock(&plz_lk);
		plz_block_until = osGetTime() + PLAZA_BACKOFF_MS;
		LightLock_Unlock(&plz_lk);
		if (err) snprintf(err, errlen, "Theme Plaza is rate-limiting us - wait a minute and retry");
		return -1001;
	}
	return code;
}

// One results page from either source. req = GraphQL body (Themezer) or list URL (Theme Plaza).
static int search_fetch(NetConn *c, Buf *bp, int from, int kind, int pg, const char *req, volatile int *gen, int g,
                        Item **its, int *n, int *total, int *pages, char *err, size_t errlen)
{
	*its = NULL; *n = -1; *total = *pages = 0;
	int code = from == SRC_TP ? fetch(c, req, NULL, bp, gen, g, err, errlen, NULL, NULL, 600)
	                          : fetch(c, API_URL, req, bp, gen, g, err, errlen, NULL, NULL, 600);
	bool top = from == SRC_TP && plaza_is_top_url(req);
	if (top && code != 200) {
		// GitHub unreachable: use the copy that ships with the app
		FILE *f = fopen(PLAZA_TOP_ROMFS, "rb");
		if (f) {
			fseek(f, 0, SEEK_END);
			long sz = ftell(f);
			fseek(f, 0, SEEK_SET);
			free(bp->data);
			bp->data = malloc(sz + 1);
			bp->len = bp->data ? fread(bp->data, 1, sz, f) : 0;
			bp->cap = sz + 1;
			fclose(f);
			if (bp->len) code = 200;
		}
	}
	if (code == 200 && top) {
		const char *q = strstr(req, "?sort=");
		*n = plaza_parse_top(kind, q ? atoi(q + 6) : PLZ_DOWNLOADS, (char *)bp->data, bp->len, pg, its, total, pages, err, errlen);
	} else if (code == 200) {
		*n = from == SRC_TP ? plaza_parse_list(kind, (char *)bp->data, bp->len, pg, its, total, pages, err, errlen)
		                    : api_parse_search(kind, (char *)bp->data, bp->len, its, total, pages, err, errlen);
	} else if (code > 0) {
		snprintf(err, errlen, "%s answered HTTP %d", SRC_NAME[from], code);
	}
	return code;
}

// Theme Plaza lists only ids: names, authors and tags come one item at a time (after the thumbnails).
static Item meta_it[PER_PAGE];
static bool meta_ready[PER_PAGE];

static bool do_meta(NetConn *c, Buf *bp, char *err, size_t errlen)
{
	int idx = -1, vg = view_gen;
	for (int i = 0; i < nitems && i < PER_PAGE; i++)
		if (is_plaza_hex(items[i].hex) && items[i].mstate == 0) { idx = i; break; }
	if (idx < 0) return false;
	items[idx].mstate = 1;
	Item it = items[idx];
	it.tpx = (Pixels){ 0 };
	LightLock_Unlock(&L);
	char u[200];
	plaza_query_url(it.hex, u, sizeof u);
	int ok = fetch(c, u, NULL, bp, &view_gen, vg, err, errlen, NULL, NULL, 0) == 200 &&
	         plaza_parse_query((char *)bp->data, bp->len, &it, err, errlen) > 0;
	LightLock_Lock(&L);
	if (vg == view_gen && idx < nitems) {
		if (ok) { meta_it[idx] = it; meta_ready[idx] = true; }
		else items[idx].mstate = 3;
	}
	LightLock_Unlock(&L);
	return true;
}

// Called with L held. Returns true (and releases L) if it did some work.
static bool do_preview(NetConn *c, Buf *bp, char *err, size_t errlen)
{
	if (!pv_pending) return false;
	int g = pv_gen;
	char u[300];
	strcpy(u, pv_url);
	pv_pending = false;
	LightLock_Unlock(&L);
	Pixels full = { 0 }, fit = { 0 };
	bool ok = false;
	if (fetch(c, u, NULL, bp, &pv_gen, g, err, errlen, NULL, NULL, 0) == 200 && img_decode(bp->data, bp->len, 600, &full))
		ok = img_fit(&full, PV_W, PV_H, &fit);
	img_free(&full);
	LightLock_Lock(&L);
	if (g == pv_gen) {
		img_free(&pv_px);
		pv_px = fit; fit = (Pixels){ 0 };
		pv_ok = ok;
		pv_ready = true;
		pv_res_gen = g;
	}
	LightLock_Unlock(&L);
	img_free(&fit);
	return true;
}

// Called with L held. Loads one grid thumbnail of the current page.
static bool do_thumb(NetConn *c, Buf *bp, char *err, size_t errlen)
{
	int idx = -1, vg = view_gen;
	char url[300];
	for (int i = 0; i < nitems; i++) {
		if (items[i].tstate != T_NONE) continue;
		if (!items[i].thumb[0]) { items[i].tstate = T_FAIL; continue; }
		idx = i;
		items[i].tstate = T_LOADING;
		strcpy(url, items[i].thumb);
		break;
	}
	if (idx < 0) return false;
	LightLock_Unlock(&L);
	Pixels p = { 0 }, t = { 0 };
	bool ok = false;
	if (fetch(c, url, NULL, bp, &view_gen, vg, err, errlen, NULL, NULL, 0) == 200 && img_decode(bp->data, bp->len, 400, &p))
		ok = img_fit(&p, CELL_W - 8, CELL_H - 8, &t);
	img_free(&p);
	LightLock_Lock(&L);
	if (vg == view_gen && idx < nitems) {
		items[idx].tpx = t;
		t = (Pixels){ 0 };
		items[idx].tstate = ok ? T_READY : T_FAIL;
	} else if (vg != view_gen) {
		// page changed meanwhile: nothing to update
	}
	LightLock_Unlock(&L);
	img_free(&t);
	return true;
}

// ---- prefetch: when nothing else is loading, warm the cache with the current page's previews
// and the next PF_PAGES pages (results, thumbnails, then previews).
#define PF_PAGES 5
static volatile int pf_gen;
static int pf_kind, pf_src, pf_n, pf_page[PF_PAGES];
static char *pf_body[PF_PAGES];
static bool pf_parsed[PF_PAGES];
static char pf_thumb[PF_PAGES][PER_PAGE][300], pf_sd[PF_PAGES][PER_PAGE][300];

static bool pf_get(NetConn *c, Buf *bp, const char *url, const char *post, int g, char *err, size_t errlen, int age)
{
	LightLock_Unlock(&L);
	int code = fetch(c, url, post, bp, &pf_gen, g, err, errlen, NULL, NULL, age);
	(void)code;
	return true;
}

// Called with L held.
static bool do_prefetch(NetConn *c, Buf *bp, char *err, size_t errlen)
{
	int g = pf_gen;
	if (!pf_n) return false;
	char url[300];
	// 1) previews of the page you are looking at
	for (int i = 0; i < nitems; i++) {
		const char *u = items[i].sd[0] ? items[i].sd : items[i].thumb;
		if (u[0] && !cache_has(u, 0)) { strcpy(url, u); return pf_get(c, bp, url, NULL, g, err, errlen, 0); }
	}
	// 2) next pages: results, then their thumbnails
	for (int p = 0; p < pf_n; p++) {
		if (!pf_parsed[p]) {
			char *body = strdup(pf_body[p]);
			int kind = pf_kind, from = pf_src, ppage = pf_page[p];
			LightLock_Unlock(&L);
			Item *its = NULL;
			int tot, pg, n = -1;
			if (body) search_fetch(c, bp, from, kind, ppage, body, &pf_gen, g, &its, &n, &tot, &pg, err, errlen);
			free(body);
			LightLock_Lock(&L);
			if (g == pf_gen) {
				pf_parsed[p] = true;
				for (int i = 0; i < PER_PAGE; i++) {
					pf_thumb[p][i][0] = pf_sd[p][i][0] = 0;
					if (i < n) { strcpy(pf_thumb[p][i], its[i].thumb); strcpy(pf_sd[p][i], its[i].sd[0] ? its[i].sd : its[i].thumb); }
				}
				if (n <= 0) pf_n = p;        // ran past the last page (or failed): stop here
			}
			LightLock_Unlock(&L);
			api_free_items(its, n);
			return true;
		}
		for (int i = 0; i < PER_PAGE; i++)
			if (pf_thumb[p][i][0] && !cache_has(pf_thumb[p][i], 0)) { strcpy(url, pf_thumb[p][i]); return pf_get(c, bp, url, NULL, g, err, errlen, 0); }
	}
	// 3) next pages' previews
	for (int p = 0; p < pf_n; p++)
		for (int i = 0; i < PER_PAGE; i++)
			if (pf_sd[p][i][0] && !cache_has(pf_sd[p][i], 0)) { strcpy(url, pf_sd[p][i]); return pf_get(c, bp, url, NULL, g, err, errlen, 0); }
	return false;
}

// Second loader: the selected item's big preview always goes first, then grid thumbnails.
static void worker2(void *arg)
{
	(void)arg;
	Buf b = { 0 };
	char err[128];
	while (!quitting) {
		LightLock_Lock(&L);
		if (do_preview(conn2, &b, err, sizeof err)) continue;
		if (do_thumb(conn2, &b, err, sizeof err)) continue;
		LightLock_Unlock(&L);
		LightEvent_WaitTimeout(&wake2, 250 * 1000 * 1000LL);
	}
	free(b.data);
}

static void kick(void) { pf_gen++; LightEvent_Signal(&wake2); LightEvent_Signal(&wake); }

static void worker(void *arg)
{
	(void)arg;
	Buf b = { 0 };
	char err[128];
	while (!quitting) {
		LightLock_Lock(&L);
		if (s_pending) {
			int g = s_gen, kind = s_kind, from = s_src, pg = s_page;
			char *body = s_body;
			s_body = NULL;
			s_pending = false;
			LightLock_Unlock(&L);
			Item *its = NULL;
			int n = -1, total = 0, pages = 0;
			int code = search_fetch(conn, &b, from, kind, pg, body, &s_gen, g, &its, &n, &total, &pages, err, sizeof err);
			(void)code;
			free(body);
			LightLock_Lock(&L);
			if (g == s_gen) {
				api_free_items(s_items, s_n);
				s_items = its; its = NULL;
				s_n = n < 0 ? 0 : n;
				s_total = total; s_pages = pages;
				s_res_gen = g;
				snprintf(s_err, sizeof s_err, "%s", n < 0 ? err : "");
				s_ready = true;
			}
			LightLock_Unlock(&L);
			api_free_items(its, n);
			continue;
		}
		if (one_pending) {
			int g = one_gen, kind = one_kind;
			char hex[12];
			strcpy(hex, one_hex);
			one_pending = false;
			LightLock_Unlock(&L);
			Item it;
			memset(&it, 0, sizeof it);
			int r = -1;
			if (is_plaza_hex(hex)) {
				char u[200];
				plaza_query_url(hex, u, sizeof u);
				plaza_fill_urls(&it, kind, hex);
				int code = fetch(conn, u, NULL, &b, &one_gen, g, err, sizeof err, NULL, NULL, 600);
				if (code == 200) r = plaza_parse_query((char *)b.data, b.len, &it, err, sizeof err);
				else if (code > 0) snprintf(err, sizeof err, "Theme Plaza answered HTTP %d", code);
			} else {
				char *body = api_build_single(kind, hex);
				int code = fetch(conn, API_URL, body, &b, &one_gen, g, err, sizeof err, NULL, NULL, NOCACHE);
				free(body);
				if (code == 200) r = api_parse_single(kind, (char *)b.data, b.len, &it, err, sizeof err);
				else if (code > 0) snprintf(err, sizeof err, "Themezer answered HTTP %d", code);
			}
			LightLock_Lock(&L);
			if (g == one_gen) {
				one_item = it;
				one_ok = r > 0;
				snprintf(one_err, sizeof one_err, "%s", err);
				one_ready = true;
			}
			LightLock_Unlock(&L);
			continue;
		}
		if (tg_pending) {
			int g = tg_gen, k = tg_kind;
			char *body = tg_body, sr[TAG_LEN];
			tg_body = NULL;
			snprintf(sr, sizeof sr, "%s", tg_search);
			tg_pending = false;
			LightLock_Unlock(&L);
			static TagOpt o[64];
			int n = -1;
			err[0] = 0;
			int code = fetch(conn, API_URL, body, &b, &tg_gen, g, err, sizeof err, NULL, NULL, 600);
			free(body);
			if (code == 200) n = api_parse_tags(k, (char *)b.data, b.len, sr, o, 64, err, sizeof err);
			else if (code > 0) snprintf(err, sizeof err, "Themezer answered HTTP %d", code);
			LightLock_Lock(&L);
			if (g == tg_gen) {
				tg_n = n < 0 ? 0 : n;
				memcpy(tg_opts, o, sizeof(TagOpt) * tg_n);
				snprintf(tg_err, sizeof tg_err, "%s", n < 0 ? (err[0] ? err : "Couldn't load tags") : "");
				tg_ready = true;
			}
			LightLock_Unlock(&L);
			continue;
		}
		if (me_pending) {
			char ck[2048];
			strcpy(ck, me_cookie);
			me_pending = false;
			LightLock_Unlock(&L);
			char *body = api_build_me();
			NetReq r = { .url = API_URL, .post_json = body, .cookie = ck, .out = &b, .err = err, .errlen = sizeof err };
			int code = net_do(conn, &r);
			free(body);
			char user[48] = "", mode[16] = "";
			int res = -1;
			if (code == 200) res = api_parse_me((char *)b.data, b.len, user, sizeof user, mode, sizeof mode, err, sizeof err);
			else if (code > 0) snprintf(err, sizeof err, "Themezer answered HTTP %d", code);
			LightLock_Lock(&L);
			me_res = res;
			snprintf(me_user, sizeof me_user, "%s", user);
			snprintf(me_mode, sizeof me_mode, "%s", mode);
			snprintf(me_err, sizeof me_err, "%s", err);
			me_ready = true;
			LightLock_Unlock(&L);
			continue;
		}
		if (fl_pending) {
			int g = fl_gen;
			char u[2][300];
			memcpy(u, fl_url, sizeof u);
			fl_pending = false;
			LightLock_Unlock(&L);
			Pixels px[2] = { 0 };
			if (u[0][0] && !strcmp(u[0], u[1])) {
				// Theme Plaza: one preview with the top screen above the bottom screen
				Pixels full = { 0 };
				if (fetch(conn, u[0], NULL, &b, &fl_gen, g, err, sizeof err, NULL, NULL, 0) == 200 && img_decode(b.data, b.len, 1024, &full)) {
					int hh = full.h / 2;
					Pixels top = { full.px, full.w, hh };
					img_fit(&top, 412, 240, &px[0]);
					int cw = full.w * 320 / 400, cx = (full.w - cw) / 2;
					Pixels bot = { malloc((size_t)cw * hh * 4), cw, hh };
					if (bot.px) {
						for (int y = 0; y < hh; y++) memcpy(bot.px + y * cw, full.px + (hh + y) * full.w + cx, cw * 4);
						img_fit(&bot, 320, 240, &px[1]);
						img_free(&bot);
					}
					img_free(&full);
				}
				u[0][0] = u[1][0] = 0;
			}
			for (int i = 0; i < 2 && g == fl_gen; i++) {
				if (!u[i][0]) continue;
				Pixels full = { 0 };
				if (fetch(conn, u[i], NULL, &b, &fl_gen, g, err, sizeof err, NULL, NULL, 0) == 200 && img_decode(b.data, b.len, 1024, &full)) {
					img_fit(&full, i == 0 ? 412 : 320, 240, &px[i]);
					img_free(&full);
				}
			}
			LightLock_Lock(&L);
			if (g == fl_gen) {
				for (int i = 0; i < 2; i++) { img_free(&fl_px[i]); fl_px[i] = px[i]; px[i] = (Pixels){ 0 }; }
				fl_ready = true;
				fl_res_gen = g;
			}
			LightLock_Unlock(&L);
			img_free(&px[0]); img_free(&px[1]);
			continue;
		}
		if (bg_pending) {
			int g = bg_gen;
			char u[300];
			strcpy(u, bg_url);
			bg_pending = false;
			LightLock_Unlock(&L);
			u8 *data = NULL;
			size_t len = 0;
			int code = fetch(conn, u, NULL, &b, &bg_gen, g, err, sizeof err, &bg_now, &bg_total, NOCACHE);
			if (code == 200 && b.len) { data = b.data; len = b.len; b = (Buf){ 0 }; }
			else if (code == 404) snprintf(err, sizeof err, "This theme has no background music");
			else if (code > 0) snprintf(err, sizeof err, "BGM download failed (HTTP %d)", code);
			LightLock_Lock(&L);
			if (g == bg_gen) {
				free(bg_data);
				bg_data = data; bg_len = len; data = NULL;
				bg_ready = true;
				bg_res_gen = g;
				snprintf(bg_err, sizeof bg_err, "%s", err);
			}
			LightLock_Unlock(&L);
			free(data);
			continue;
		}
		if (sx_pending) {
			int g = sx_gen;
			char u[300];
			strcpy(u, sx_url);
			sx_pending = false;
			LightLock_Unlock(&L);
			u8 *data = NULL;
			size_t len = 0;
			int code = fetch(conn, u, NULL, &b, &sx_gen, g, err, sizeof err, NULL, NULL, NOCACHE);
			if (code == 200 && b.len) { data = b.data; len = b.len; b = (Buf){ 0 }; }
			else if (code > 0) snprintf(err, sizeof err, "Sound download failed (HTTP %d)", code);
			LightLock_Lock(&L);
			if (g == sx_gen) {
				free(sx_data);
				sx_data = data; sx_len = len; data = NULL;
				sx_ready = true;
				sx_res_gen = g;
				snprintf(sx_err, sizeof sx_err, "%s", err);
			}
			LightLock_Unlock(&L);
			free(data);
			continue;
		}
		if (do_preview(conn, &b, err, sizeof err)) continue;     // (normally handled by the second loader)
		if (do_thumb(conn, &b, err, sizeof err)) continue;
		if (do_meta(conn, &b, err, sizeof err)) continue;
		if (do_prefetch(conn, &b, err, sizeof err)) continue;
		LightLock_Unlock(&L);
		LightEvent_WaitTimeout(&wake, 250 * 1000 * 1000LL);
	}
	free(b.data);
}

// ================================================================ app state
enum { M_BROWSE, M_DETAIL, M_FULL, M_FILTER, M_QUEUE, M_MENU, M_LIST, M_ACCOUNT, M_SFX, M_BADGES, M_ABOUT, M_UPDATE, M_PICK };
static int mode = M_BROWSE, detail_from = M_BROWSE, menu_from = M_BROWSE;
static bool logged_in;
static bool autotest;

static int kind = K_THEME;
static Filters filt[K_COUNT];
static int page[K_COUNT] = { 1, 1, 1 }, pages = 0, total = 0;
static int sel;
static bool loading;
static char ui_err[128];
static GTex thumbs[PER_PAGE];

// Theme Plaza sort per tab (most downloaded by default; comes from the saved top list)
static int plz_sort[K_COUNT] = { PLZ_DOWNLOADS, PLZ_DOWNLOADS, PLZ_DOWNLOADS };

// GraphQL body (Themezer) or list URL (Theme Plaza) for page pg of the current tab
static char *search_request(int pg)
{
	if (src == SRC_TP) {
		char *u = malloc(512);
		if (u) plaza_list_url(kind, filt[kind].query, plz_sort[kind], pg, u, 512);
		return u;
	}
	return api_build_search(kind, &filt[kind], pg, logged_in);
}
static float sel_x, sel_y, tab_x, grid_slide;

static GTex pv_tex;
static char pv_shown[300], pv_want[300];
static int pv_idle;
static bool pv_loading;

static Item det;                     // item shown in the detail page
static bool det_loading;             // fetching det by id
static GTex full_tex[2];
static bool full_loading;
static float full_hint;

static int bgm_state;                // 0 off, 1 downloading, 2 playing
static char bgm_hex[12];
static int sfx_state;                // 0 none, 1 downloading, 2 loaded, 3 failed
static char sfx_hex[12], sfx_msg[96];
static int sfx_sel, sfx_last = -1;
static float sfx_last_t = -10;

static char toast_msg[128];
static float toast_t = -10;
static u32 toast_col;

static void toast(const char *msg, u32 col)
{
	snprintf(toast_msg, sizeof toast_msg, "%s", msg);
	toast_t = g_time;
	toast_col = col;
}

static void at_log(const char *fmt, const char *a);
void open_list(List *l);
void open_account(void);
static char g_pair_cookie[2048];   // session received by pairing, waiting for verification
static bool want_kb_search;        // keyboard requests are run after the frame is finished
static bool filters_active(const Filters *f);

// ---------------------------------------------------------------- requests
static void set_worker_cookie(void)
{
	LightLock_Lock(&L);
	snprintf(w_cookie, sizeof w_cookie, "%s", logged_in ? g_set.cookie : "");
	LightLock_Unlock(&L);
	dl_set_cookie(logged_in ? g_set.cookie : "");
}

static void request_search(void)
{
	char *body = search_request(page[kind]);
	LightLock_Lock(&L);
	s_gen++;
	free(s_body);
	s_body = body;
	s_kind = kind;
	s_src = src;
	s_page = page[kind];
	s_pending = true;
	view_gen++;
	LightLock_Unlock(&L);
	kick();
	loading = true;
	ui_err[0] = 0;
}

static bool tg_loading;
static void request_tags(const char *search)
{
	char *body = api_build_tags(kind, &filt[kind], logged_in, search);
	LightLock_Lock(&L);
	tg_gen++;
	free(tg_body);
	tg_body = body;
	tg_kind = kind;
	snprintf(tg_search, sizeof tg_search, "%s", search ? search : "");
	tg_pending = true;
	tg_ready = false;
	LightLock_Unlock(&L);
	LightEvent_Signal(&wake);
	tg_loading = true;
}

static void new_search(void)
{
	page[kind] = 1;
	sel = 0;
	request_search();
}

static void request_preview(const char *url)
{
	if (!strcmp(url, pv_shown) && pv_tex.ok) return;
	if (!strcmp(url, pv_want) && pv_loading) return;
	snprintf(pv_want, sizeof pv_want, "%s", url);
	LightLock_Lock(&L);
	pv_gen++;
	snprintf(pv_url, sizeof pv_url, "%s", url);
	pv_pending = url[0] != 0;
	LightLock_Unlock(&L);
	pv_loading = url[0] != 0;
	if (pv_loading) kick();
}

static void request_single(int k, const char *hex)
{
	LightLock_Lock(&L);
	one_gen++;
	one_kind = k;
	snprintf(one_hex, sizeof one_hex, "%s", hex);
	one_pending = true;
	LightLock_Unlock(&L);
	kick();
	det_loading = true;
}

static void request_me(const char *cookie)
{
	LightLock_Lock(&L);
	snprintf(me_cookie, sizeof me_cookie, "%s", cookie);
	me_pending = true;
	LightLock_Unlock(&L);
	kick();
}

static void stop_bgm(void)
{
	LightLock_Lock(&L);
	bg_gen++;
	bg_pending = false;
	LightLock_Unlock(&L);
	bgm_stop();
	bgm_state = 0;
}

static void toggle_bgm(const Item *it)
{
	if (bgm_state && !strcmp(bgm_hex, it->hex)) { stop_bgm(); sfx_play(S_BACK); return; }
	stop_bgm();
	if (!it->bgm_url[0]) { sfx_play(S_ERROR); toast("This theme has no background music", C_AMBER); return; }
	snprintf(bgm_hex, sizeof bgm_hex, "%s", it->hex);
	LightLock_Lock(&L);
	bg_gen++;
	snprintf(bg_url, sizeof bg_url, "%s", it->bgm_url);
	bg_pending = true;
	LightLock_Unlock(&L);
	kick();
	bgm_state = 1;
	sfx_play(S_SELECT);
}

static void open_full(void)
{
	for (int i = 0; i < 2; i++) gtex_free(&full_tex[i]);
	LightLock_Lock(&L);
	fl_gen++;
	snprintf(fl_url[0], sizeof fl_url[0], "%s", det.top[0] ? det.top : det.sd);
	snprintf(fl_url[1], sizeof fl_url[1], "%s", det.bottom);
	fl_pending = true;
	LightLock_Unlock(&L);
	kick();
	full_loading = true;
	full_hint = g_time;
	mode = M_FULL;
	sfx_play(S_OPEN);
}

static void open_sfx(void)
{
	mode = M_SFX;
	sfx_sel = 0;
	sfx_play(S_OPEN);
	if (sfx_state && !strcmp(sfx_hex, det.hex)) return;   // already loaded/loading for this theme
	tsfx_clear();
	snprintf(sfx_hex, sizeof sfx_hex, "%s", det.hex);
	sfx_msg[0] = 0;
	if (!det.body_url[0]) { sfx_state = 3; snprintf(sfx_msg, sizeof sfx_msg, "No sound data for this theme"); return; }
	LightLock_Lock(&L);
	sx_gen++;
	snprintf(sx_url, sizeof sx_url, "%s", det.body_url);
	sx_pending = true;
	LightLock_Unlock(&L);
	kick();
	sfx_state = 1;
}

static void play_theme_sfx(int i)
{
	if (sfx_state != 2 || i < 0 || i >= tsfx_count()) return;
	tsfx_play(i);
	sfx_last = i;
	sfx_last_t = g_time;
}

// ---------------------------------------------------------------- results from the worker
// (L held) point the prefetcher at the pages after the one just shown
static void pf_setup_locked(void)
{
	pf_gen++;
	for (int p = 0; p < PF_PAGES; p++) { free(pf_body[p]); pf_body[p] = NULL; pf_parsed[p] = false; }
	pf_n = 0;
	pf_kind = kind;
	pf_src = src;
	if (ui_err[0]) return;
	int ahead = src == SRC_TP ? 2 : PF_PAGES;      // be gentle with Theme Plaza
	for (int p = 0; p < ahead && page[kind] + 1 + p <= pages; p++) {
		pf_page[p] = page[kind] + 1 + p;
		pf_body[p] = search_request(pf_page[p]);
		if (!pf_body[p]) break;
		pf_n = p + 1;
	}
}

static void sync_with_worker(void)
{
	LightLock_Lock(&L);
	if (s_ready && s_res_gen == s_gen) {
		s_ready = false;
		for (int i = 0; i < PER_PAGE; i++) gtex_free(&thumbs[i]);
		api_free_items(items, nitems);
		items = s_items;
		nitems = s_n;
		memset(meta_ready, 0, sizeof meta_ready);
		s_items = NULL;
		s_n = 0;
		total = s_total;
		pages = s_pages;
		snprintf(ui_err, sizeof ui_err, "%s", s_err);
		loading = false;
		if (sel >= nitems) sel = nitems ? nitems - 1 : 0;
		view_gen++;
		kick();
		if (ui_err[0]) sfx_play(S_ERROR);
		pf_setup_locked();
		if (autotest) { char m[200]; snprintf(m, sizeof m, "search kind=%d n=%d total=%d err=%s", kind, nitems, total, ui_err); at_log("%s", m); }
	}
	for (int i = 0; i < nitems && i < PER_PAGE; i++) {
		if (meta_ready[i]) {
			meta_ready[i] = false;
			Item *d = &items[i], *m = &meta_it[i];
			memcpy(d->name, m->name, sizeof d->name);
			memcpy(d->creator, m->creator, sizeof d->creator);
			memcpy(d->desc, m->desc, sizeof d->desc);
			memcpy(d->tags, m->tags, sizeof d->tags);
			d->downloads = m->downloads; d->saves = m->saves; d->nsfw = m->nsfw; d->bgm = m->bgm;
			d->mstate = 2;
			if (mode == M_DETAIL && !strcmp(det.hex, d->hex) && !det_loading) { Pixels keep = det.tpx; det = *d; det.tpx = keep; }
		}
		if (items[i].tstate == T_READY) {
			gtex_load(&thumbs[i], &items[i].tpx);
			img_free(&items[i].tpx);
			items[i].tstate = T_SHOWN;
		}
	}
	if (pv_ready && pv_res_gen == pv_gen) {
		pv_ready = false;
		pv_loading = false;
		if (pv_ok) gtex_load(&pv_tex, &pv_px);
		else gtex_free(&pv_tex);
		img_free(&pv_px);
		snprintf(pv_shown, sizeof pv_shown, "%s", pv_want);
	}
	if (fl_ready && fl_res_gen == fl_gen) {
		fl_ready = false;
		full_loading = false;
		for (int i = 0; i < 2; i++) { gtex_load(&full_tex[i], &fl_px[i]); img_free(&fl_px[i]); }
	}
	if (one_ready) {
		one_ready = false;
		det_loading = false;
		if (one_ok && mode == M_DETAIL) det = one_item;
		else if (!one_ok) {
			toast(one_err[0] ? one_err : "Couldn't load that item", C_RED);
			sfx_play(S_ERROR);
			if (mode == M_DETAIL) mode = detail_from;
		}
	}
	u8 *bdata = NULL;
	size_t blen = 0;
	bool bready = false;
	char berr[96] = "";
	if (bg_ready && bg_res_gen == bg_gen) {
		bg_ready = false;
		bready = true;
		bdata = bg_data; blen = bg_len; bg_data = NULL;
		snprintf(berr, sizeof berr, "%s", bg_err);
	}
	u8 *xdata = NULL;
	size_t xlen = 0;
	bool xready = false;
	if (sx_ready && sx_res_gen == sx_gen) {
		sx_ready = false;
		xready = true;
		xdata = sx_data; xlen = sx_len; sx_data = NULL;
		if (!xdata) snprintf(sfx_msg, sizeof sfx_msg, "%s", sx_err[0] ? sx_err : "Download failed");
	}
	bool mready = me_ready;
	int mres = me_res;
	char muser[48], mmode[16], merr[96];
	if (mready) {
		me_ready = false;
		strcpy(muser, me_user); strcpy(mmode, me_mode); strcpy(merr, me_err);
	}
	LightLock_Unlock(&L);

	if (bready) {
		if (bdata && bgm_play(bdata, blen)) bgm_state = 2;
		else { bgm_state = 0; sfx_play(S_ERROR); toast(berr[0] ? berr : "Couldn't play this BGM", C_RED); }
	}
	if (bready && autotest) { char m[160]; snprintf(m, sizeof m, "bgm ready len=%u state=%d err=%s", (unsigned)blen, bgm_state, berr); at_log("%s", m); }
	if (bgm_state == 2 && !bgm_playing()) bgm_state = 0;
	if (xready) {
		int n = xdata ? tsfx_load(xdata, xlen, sfx_msg, sizeof sfx_msg) : -1;
		free(xdata);
		sfx_state = n > 0 ? 2 : 3;
		if (n > 0) { play_theme_sfx(0); }
		else sfx_play(S_ERROR);
		if (autotest) { char m[140]; snprintf(m, sizeof m, "theme sfx: %d sounds %s", n, sfx_msg); at_log("%s", m); }
	}

	if (mready) {
		if (mres == 1) {
			bool was = logged_in;
			if (g_pair_cookie[0]) { snprintf(g_set.cookie, sizeof g_set.cookie, "%s", g_pair_cookie); g_pair_cookie[0] = 0; }
			logged_in = true;
			snprintf(g_set.user, sizeof g_set.user, "%s", muser);
			snprintf(g_set.nsfw_mode, sizeof g_set.nsfw_mode, "%s", mmode);
			settings_save();
			set_worker_cookie();
			char m[160];
			snprintf(m, sizeof m, "<span class=ok>Logged in as <b>%s</b>. You can close this page.</span>", muser);
			pair_set_status(m);
			if (!was) {
				snprintf(m, sizeof m, "Logged in as %s", muser);
				toast(m, C_GREEN);
				sfx_play(S_DONE);
				new_search();
			}
		} else {
			if (g_pair_cookie[0]) {
				g_pair_cookie[0] = 0;
				pair_set_status(mres == 0 ? "<span class=bad>Themezer didn't accept that session. Make sure you copied the whole cookie value while logged in.</span>"
				                          : "<span class=bad>Couldn't reach Themezer from the 3DS. Try again.</span>");
				toast(mres == 0 ? "That session wasn't accepted" : "Couldn't check the session", C_RED);
				sfx_play(S_ERROR);
			} else if (mres == 0 && logged_in) {
				logged_in = false;
				set_worker_cookie();
				toast("Your Themezer session expired - pair again", C_AMBER);
			}
		}
		(void)merr;
	}

	// finished downloads -> history + toast
	dl_lock();
	int n;
	DlItem *q = dl_items(&n);
	for (int i = 0; i < n; i++) {
		if (q[i].reported || q[i].state < Q_DONE) continue;
		q[i].reported = true;
		if (q[i].state == Q_DONE) {
			Entry e = { 0 };
			e.kind = q[i].kind;
			snprintf(e.hex, sizeof e.hex, "%s", q[i].hex);
			snprintf(e.name, sizeof e.name, "%s", q[i].name);
			snprintf(e.creator, sizeof e.creator, "%s", q[i].creator);
			snprintf(e.thumb, sizeof e.thumb, "%s", q[i].thumb);
			snprintf(e.path, sizeof e.path, "%s", q[i].path);
			e.time = (u64)time(NULL);
			list_add(&g_hist, &e);
			list_save(&g_hist);
			char m[128];
			snprintf(m, sizeof m, "Downloaded: %s", q[i].name);
			toast(m, C_GREEN);
			sfx_play(S_DONE);
		} else if (q[i].state == Q_FAIL) {
			char m[128];
			snprintf(m, sizeof m, "%s: %s", q[i].name, q[i].msg);
			toast(m, C_RED);
			sfx_play(S_ERROR);
		}
	}
	dl_unlock();
}

// ---------------------------------------------------------------- helpers
static void fmt_count(int v, char *o, size_t cap)
{
	if (v >= 1000000) snprintf(o, cap, "%.1fM", v / 1e6);
	else if (v >= 10000) snprintf(o, cap, "%dk", v / 1000);
	else if (v >= 1000) snprintf(o, cap, "%.1fk", v / 1e3);
	else snprintf(o, cap, "%d", v);
}

static void fmt_bytes(u32 v, char *o, size_t cap)
{
	if (v >= 1024 * 1024) snprintf(o, cap, "%.1f MB", v / 1048576.0);
	else snprintf(o, cap, "%lu KB", (unsigned long)(v / 1024));
}

static u32 kind_col(int k) { return k == K_THEME ? C_GREEN : k == K_SPLASH ? C_PURPLE : C_PINK; }

static Entry entry_of(const Item *it)
{
	Entry e = { 0 };
	e.kind = it->kind;
	snprintf(e.hex, sizeof e.hex, "%s", it->hex);
	snprintf(e.name, sizeof e.name, "%s", it->name);
	snprintf(e.creator, sizeof e.creator, "%s", it->creator);
	snprintf(e.thumb, sizeof e.thumb, "%s", it->thumb);
	e.time = (u64)time(NULL);
	return e;
}

static void toggle_fav(const Item *it)
{
	int i = list_find(&g_favs, it->kind, it->hex);
	if (i >= 0) { list_remove(&g_favs, i); toast("Removed from favorites", C_DIM); sfx_play(S_BACK); }
	else { Entry e = entry_of(it); list_add(&g_favs, &e); toast("Added to favorites", C_PINK); sfx_play(S_TOGGLE); }
	list_save(&g_favs);
}

static void enqueue(const Item *it)
{
	if (dl_add(it->kind, it->hex, it->name, it->creator, it->thumb, it->dl)) {
		char m[128];
		int p = dl_pending();
		if (p > 1) snprintf(m, sizeof m, "Queued (%d in line): %s", p, it->name);
		else snprintf(m, sizeof m, "Downloading: %s", it->name);
		toast(m, C_GREEN);
		sfx_play(S_QUEUE);
	} else {
		toast(dl_is_queued(it->kind, it->hex) ? "Already in the download queue" : "Download queue is full", C_AMBER);
		sfx_play(S_ERROR);
	}
}

// download state of an item: -1 none, else Q_* (and progress)
static int dl_state_of(int k, const char *hex, float *frac)
{
	int st = -1;
	dl_lock();
	int n;
	DlItem *q = dl_items(&n);
	for (int i = 0; i < n; i++) {
		if (q[i].kind != k || strcmp(q[i].hex, hex)) continue;
		st = q[i].state;
		if (frac) *frac = q[i].total ? (float)q[i].now / q[i].total : -1;
	}
	dl_unlock();
	return st;
}

static void open_detail_item(const Item *it, int from)
{
	det = *it;
	det.tpx = (Pixels){ 0 };
	det_loading = false;
	detail_from = from;
	mode = M_DETAIL;
	if (is_plaza_hex(it->hex) && it->mstate != 2) request_single(it->kind, it->hex);
	sfx_play(S_OPEN);
	if (autotest) at_log("detail %s", det.name);
}

static void open_detail_id(int k, const char *hex, const char *name, int from)
{
	memset(&det, 0, sizeof det);
	det.kind = k;
	snprintf(det.hex, sizeof det.hex, "%s", hex);
	snprintf(det.name, sizeof det.name, "%s", name);
	detail_from = from;
	mode = M_DETAIL;
	request_single(k, hex);
	sfx_play(S_OPEN);
}

static void keyboard_search(void)
{
	SwkbdState kb;
	char out[128];
	swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, sizeof out - 1);
	char hint[64];
	snprintf(hint, sizeof hint, "Search %s (blank = everything)", KIND_NAME[kind]);
	swkbdSetHintText(&kb, hint);
	swkbdSetInitialText(&kb, filt[kind].query);
	if (swkbdInputText(&kb, out, sizeof out) == SWKBD_BUTTON_CONFIRM) {
		snprintf(filt[kind].query, sizeof filt[kind].query, "%s", out);
		if (out[0] && filt[kind].sort == SORT_TRENDING) filt[kind].sort = SORT_RELEVANCE;
		if (!out[0] && filt[kind].sort == SORT_RELEVANCE) filt[kind].sort = SORT_TRENDING;
		sfx_play(S_SELECT);
		new_search();
	}
}

static void keyboard_cookie(void)
{
	static char out[2048];
	SwkbdState kb;
	swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, sizeof out - 1);
	swkbdSetHintText(&kb, "connect.sid cookie value (s%3A...)");
	if (swkbdInputText(&kb, out, sizeof out) == SWKBD_BUTTON_CONFIRM && (pair_tidy(out), out[0])) {
		snprintf(g_pair_cookie, sizeof g_pair_cookie, "%s", out);
		request_me(out);
		toast("Checking your session...", C_DIM);
	}
}

// ================================================================ drawing: shared parts
static void top_header(const char *crumb)
{
	rect_grad_v(0, 0, 400, 24, rgba(0x000000, 0x50), rgba(0x000000, 0x00));
	logo(6, 2, 0.9f);
	float x = 108;
	text(x, 5, 0.5f, C_DIM2, 0, "/");
	text_fit(x + 9, 5, 0.5f, C_DIM, 0, 160, crumb);
	// right side: downloads + account
	int n, act = -1, waiting = 0;
	float frac = 0;
	dl_lock();
	DlItem *q = dl_items(&n);
	for (int i = 0; i < n; i++) {
		if (q[i].state == Q_ACTIVE || q[i].state == Q_SAVING) { act = i; frac = q[i].total ? (float)q[i].now / q[i].total : -1; }
		if (q[i].state == Q_WAIT) waiting++;
	}
	dl_unlock();
	float rx = 394;
	char m[48];
	if (logged_in) {
		snprintf(m, sizeof m, "%s", g_set.user);
		float w = text_w(0.45f, m);
		if (w > 70) w = 70;
		rx -= w;
		text_fit(rx, 6, 0.45f, C_GREEN_L, 0, 70, m);
		icon(I_USER, rx - 8, 11, 10, C_GREEN_L);
		rx -= 20;
	}
	if (act >= 0 || waiting) {
		snprintf(m, sizeof m, "%d", waiting + (act >= 0));
		float w = 58;
		rx -= w;
		rrect(rx, 4, w, 16, 8, C_CARD2);
		icon(I_DOWNLOAD, rx + 9, 12, 9, C_GREEN_L);
		progress_bar(rx + 17, 10, 24, 4, frac, C_GREEN, frac < 0);
		text(rx + 45, 4, 0.42f, C_TEXT, 0, m);
	}
}

static void draw_toast(float y)
{
	float age = g_time - toast_t;
	if (age < 0 || age > 3.2f) return;
	float k = age < 0.25f ? age / 0.25f : age > 2.8f ? (3.2f - age) / 0.4f : 1;
	float s = 0.46f, w = text_w(s, toast_msg) + 24;
	if (w > 380) w = 380;
	float x = 200 - w / 2, yy = y + (1 - k) * 20;
	u8 a = (u8)(k * 235);
	rrect(x, yy, w, 20, 10, rgba(P_CARD, a));
	rrect(x, yy, 6, 20, 3, (toast_col & 0x00ffffff) | ((u32)a << 24));
	text_fit(x + 14, yy + 3, s, (C_TEXT & 0x00ffffff) | ((u32)a << 24), 0, w - 20, toast_msg);
}

// Preview + name/creator/stats/tags for an item, on the top screen.
static void draw_item_info(const Item *it, bool with_desc)
{
	float px = 8, py = 28;
	rrect(px - 2, py - 2, PV_W + 4, PV_H + 4, 8, C_CARD);
	if (pv_tex.ok && !strcmp(pv_shown, it->sd[0] ? it->sd : it->thumb)) {
		float a = (g_time - pv_tex.born) / 0.25f;
		gtex_draw_fit(&pv_tex, px, py, PV_W, PV_H, a > 1 ? 1 : a);
	} else if (it->sd[0] || it->thumb[0]) {
		spinner(px + PV_W / 2, py + PV_H / 2, 12, C_GREEN);
	}
	float x = px + PV_W + 12, w = 400 - x - 8, y = 30;
	char m[96];
	rrect(x, y, text_w(0.42f, KIND_ONE[it->kind]) + 10, 14, 7, rgba(kind_col(it->kind) & 0xffffff, 0x40));
	text(x + 5, y + 1.5f, 0.42f, kind_col(it->kind), 0, KIND_ONE[it->kind]);
	if (it->hex[0]) { snprintf(m, sizeof m, "#%s", it->hex); text(x + text_w(0.42f, KIND_ONE[it->kind]) + 16, y + 1.5f, 0.42f, C_DIM2, 0, m); }
	y += 18;
	int nl = text_wrap(x, y, 0.62f, C_TEXT, w, 2, it->name[0] ? it->name : "...");
	y += nl * 18.6f + 2;
	if (it->creator[0]) {
		snprintf(m, sizeof m, "by %s", it->creator);
		text_fit(x, y, 0.48f, C_GREEN_L, 0, w, m);
		y += 17;
	}
	// stats
	if (it->hex[0] && (it->downloads || it->saves || it->creator[0])) {
		fmt_count(it->downloads, m, sizeof m);
		icon(I_DOWNLOAD, x + 5, y + 7, 9, C_DIM);
		text(x + 13, y, 0.46f, C_TEXT, 0, m);
		float sx = x + 18 + text_w(0.46f, m) + 6;
		fmt_count(it->saves, m, sizeof m);
		icon(I_HEART, sx + 5, y + 7, 10, C_PINK);
		text(sx + 14, y, 0.46f, C_TEXT, 0, m);
		sx += 20 + text_w(0.46f, m) + 6;
		if (it->kind == K_BADGE) {
			snprintf(m, sizeof m, "%d badges", it->badges);
			text(sx, y, 0.46f, C_DIM, 0, m);
		}
		y += 18;
	}
	// feature chips
	float cx = x, cw;
	#define CHIP(cond, label, bg, fg) if (cond) { chip(cx, y, label, bg, fg, &cw); cx += cw + 4; if (cx > x + w - 40) { cx = x; y += 17; } }
	CHIP(it->nsfw, "NSFW", rgba(0x7f1d1d, 255), rgba(0xfecaca, 255));
	CHIP(it->ai, "AI", rgba(0x3b0764, 255), rgba(0xe9d5ff, 255));
	CHIP(it->bgm, "BGM", rgba(P_ACC_DARK, 255), C_GREEN_L);
	CHIP(it->sfx, "SFX", C_CARD2, C_TEXT);
	CHIP(it->cursor, "Cursor", C_CARD2, C_TEXT);
	CHIP(it->folders, "Folders", C_CARD2, C_TEXT);
	CHIP(it->gamecard, "Gamecard", C_CARD2, C_TEXT);
	CHIP(list_find(&g_hist, it->kind, it->hex) >= 0, "Downloaded", rgba(P_ACC_DARK, 255), C_GREEN_L);
	CHIP(list_find(&g_favs, it->kind, it->hex) >= 0, "Favorite", rgba(0x831843, 255), rgba(0xfbcfe8, 255));
	if (cx > x) y += 18;
	// tags
	if (it->tags[0]) {
		y += 2;
		y += 15 * text_wrap(x, y, 0.42f, C_DIM, w, with_desc ? 2 : 3, it->tags);
	}
	if (with_desc && it->desc[0] && y < 210) {
		y += 4;
		rect(x, y, w, 1, C_LINE);
		y += 5;
		text_wrap(x, y, 0.42f, C_DIM, w, (int)((236 - y) / 12.6f), it->desc);
	}
}

// ================================================================ BROWSE
#ifdef PLAZA
static void switch_source(void)
{
	src = src == SRC_TZ ? SRC_TP : SRC_TZ;
	for (int k = 0; k < K_COUNT; k++) page[k] = 1;
	sel = 0;
	grid_slide = src == SRC_TP ? 60 : -60;
	sfx_play(S_TAB);
	toast(src == SRC_TP ? "Theme Plaza (experimental)" : "Themezer", src == SRC_TP ? C_PINK : C_GREEN);
	request_search();
}
#endif

#ifdef PLAZA
static Rect B_TAB[K_COUNT] = { { 2, 2, 66, 24 }, { 70, 2, 66, 24 }, { 138, 2, 76, 24 } };
static Rect B_SRC = { 216, 2, 54, 24 };
#else
static Rect B_TAB[K_COUNT] = { { 2, 2, 82, 24 }, { 86, 2, 82, 24 }, { 170, 2, 98, 24 } };
#endif
static Rect B_MENU = { 272, 2, 46, 24 };
static Rect B_SEARCH = { 2, 210, 60, 28 }, B_FILTER = { 64, 210, 60, 28 }, B_PREV = { 126, 210, 30, 28 },
	B_NEXT = { 218, 210, 30, 28 }, B_QUEUE = { 250, 210, 68, 28 };

static void draw_top_browse(void)
{
	background(400, 240);
	char crumb[64];
#ifdef PLAZA
	snprintf(crumb, sizeof crumb, "%s  /  %s", SRC_NAME[src], KIND_NAME[kind]);
#else
	snprintf(crumb, sizeof crumb, "3DS/2DS  /  %s", KIND_NAME[kind]);
#endif
	top_header(crumb);
	if (nitems && sel < nitems) {
		draw_item_info(&items[sel], false);
	} else if (loading) {
		spinner(200, 130, 16, C_GREEN);
		text(200, 156, 0.5f, C_DIM, C2D_AlignCenter, "Loading...");
	} else {
		icon(I_SEARCH, 200, 110, 30, C_DIM2);
		text(200, 134, 0.6f, C_TEXT, C2D_AlignCenter, ui_err[0] ? "Something went wrong" : "No results");
		text_wrap(60, 156, 0.45f, C_DIM, 280, 3, ui_err[0] ? ui_err : "Try another search or loosen the filters.");
	}
	draw_toast(214);
}

static void draw_bottom_browse(void)
{
	background(320, 240);
	// tabs with a sliding green pill
	float target = B_TAB[kind].x;
	tab_x += (target - tab_x) * 0.3f;
	rrect(0, 0, 320, 28, 0, rgba(P_BG, 0xc0));
	rrect(tab_x, 2, B_TAB[kind].w, 24, 12, C_GREEN);
	for (int k = 0; k < K_COUNT; k++)
		{
#ifdef PLAZA
			static const char *SHORT[K_COUNT] = { "Themes", "Splashes", "Badges" };
			const char *lab = SHORT[k];
#else
			const char *lab = KIND_NAME[k];
#endif
			text_fit(B_TAB[k].x + B_TAB[k].w / 2, 6, 0.5f, k == kind ? C_TEXT : C_DIM, C2D_AlignCenter, B_TAB[k].w - 6, lab);
		}
#ifdef PLAZA
	// source switch: Themezer <-> Theme Plaza
	rrect(B_SRC.x, B_SRC.y, B_SRC.w, B_SRC.h, 12, src == SRC_TP ? rgba(0x9d174d, 255) : rgba(P_ACC_DARK, 255));
	rframe(B_SRC.x, B_SRC.y, B_SRC.w, B_SRC.h, 12, 1.2f, src == SRC_TP ? C_PINK : C_GREEN, 0);
	text(B_SRC.x + B_SRC.w / 2, 6, 0.46f, C_TEXT, C2D_AlignCenter, src == SRC_TP ? "Plaza" : "TZ");
#endif
	rrect(B_MENU.x, B_MENU.y, B_MENU.w, B_MENU.h, 12, C_CARD2);
	icon(I_MENU, B_MENU.x + B_MENU.w / 2, B_MENU.y + 12, 12, C_TEXT);

	// card grid
	grid_slide *= 0.78f;
	if (nitems) {
		int c = sel % COLS, r = sel / COLS;
		float tx = c * CELL_W, ty = GRID_Y + r * CELL_H;
		sel_x += (tx - sel_x) * 0.35f;
		sel_y += (ty - sel_y) * 0.35f;
	}
	for (int i = 0; i < nitems && i < PER_PAGE; i++) {
		float x = (i % COLS) * CELL_W + grid_slide, y = GRID_Y + (i / COLS) * CELL_H;
		rrect(x + 3, y + 2, CELL_W - 6, CELL_H - 4, 8, C_CARD);
		if (thumbs[i].ok) {
			float a = (g_time - thumbs[i].born) / 0.3f;
			gtex_draw_fit(&thumbs[i], x + 4, y + 4, CELL_W - 8, CELL_H - 8, a > 1 ? 1 : a);
		} else if (items[i].tstate == T_FAIL) {
			text(x + CELL_W / 2, y + CELL_H / 2 - 8, 0.42f, C_DIM2, C2D_AlignCenter, "no preview");
		} else {
			// shimmer placeholder
			float sh = 0.5f + 0.5f * sinf(g_time * 4 + i * 0.7f);
			rrect(x + 8, y + 8, CELL_W - 16, CELL_H - 16, 6, mix_col(C_CARD, C_CARD2, sh));
		}
		// corner markers
		if (items[i].nsfw) { rrect(x + 6, y + 5, 26, 12, 6, rgba(0xb91c1c, 0xe0)); text(x + 9, y + 5.5f, 0.36f, C_TEXT, 0, "18+"); }
		if (list_find(&g_hist, items[i].kind, items[i].hex) >= 0) { circle(x + CELL_W - 12, y + 11, 6, C_GREEN); icon(I_CHECK, x + CELL_W - 12, y + 11, 7, C_TEXT); }
		else if (dl_state_of(items[i].kind, items[i].hex, NULL) >= 0 && dl_state_of(items[i].kind, items[i].hex, NULL) <= Q_SAVING) {
			circle(x + CELL_W - 12, y + 11, 6, C_CARD2); icon(I_DOWNLOAD, x + CELL_W - 12, y + 11, 7, C_GREEN_L);
		}
		if (list_find(&g_favs, items[i].kind, items[i].hex) >= 0) { circle(x + CELL_W - 12, y + CELL_H - 13, 6, rgba(P_CARD, 0xd0)); icon(I_HEART, x + CELL_W - 12, y + CELL_H - 13, 8, C_PINK); }
	}
	if (nitems) {
		float pulse = 0.5f + 0.5f * sinf(g_time * 5);
		rframe(sel_x + 1, sel_y, CELL_W - 2, CELL_H, 9, 2.5f, mix_col(C_GREEN, C_GREEN_L, pulse), 0);
	}
	if (loading) {
		rrect(110, GRID_Y + 70, 100, 36, 12, rgba(P_BG, 0xe0));
		spinner(132, GRID_Y + 88, 9, C_GREEN);
		text(148, GRID_Y + 80, 0.48f, C_TEXT, 0, "Loading");
	} else if (!nitems) {
		text(160, GRID_Y + 70, 0.55f, C_DIM, C2D_AlignCenter, ui_err[0] ? "Couldn't load" : "Nothing here");
		if (ui_err[0]) text(160, GRID_Y + 92, 0.45f, C_DIM2, C2D_AlignCenter, G_A " retry");
	}

	// bottom bar
	rect_grad_v(0, 204, 320, 36, rgba(P_BG, 0x00), rgba(P_BG, 0xf0));
	button(B_SEARCH, I_SEARCH, filt[kind].query[0] ? "Edit" : "Find", filt[kind].query[0] ? 2 : 0);
	bool active = filters_active(&filt[kind]);
	if (src == SRC_TP) {
		static const char *const lab[PLZ_SORT_COUNT] = { "New", "Top", "Liked" };
		button(B_FILTER, I_FILTER, lab[plz_sort[kind]], 2);
	} else
		button(B_FILTER, I_FILTER, "Filter", active ? 2 : 0);
	button(B_PREV, I_BACK, NULL, page[kind] > 1 ? 0 : 3);
	button(B_NEXT, -1, NULL, page[kind] < pages ? 0 : 3);
	icon(I_PLAY, B_NEXT.x + 16, B_NEXT.y + 14, 10, page[kind] < pages ? C_TEXT : C_DIM2);
	char m[32];
	snprintf(m, sizeof m, "%d/%d", page[kind], pages ? pages : 1);
	text_fit(187, 212, 0.46f, C_TEXT, C2D_AlignCenter, 58, m);
	fmt_count(total, m, sizeof m);
	char m2[40];
	if (src == SRC_TP && plz_sort[kind] != PLZ_NEWEST && !filt[kind].query[0])
		snprintf(m2, sizeof m2, "top %s", m);
	else
		snprintf(m2, sizeof m2, "%s found", m);
	text_fit(187, 225, 0.36f, C_DIM, C2D_AlignCenter, 60, m2);
	int p = dl_pending();
	snprintf(m, sizeof m, p ? "%d" : "Queue", p);
	button(B_QUEUE, I_DOWNLOAD, m, p ? 2 : 0);
}

// ================================================================ DETAIL
static Rect B_D_BACK = { 2, 2, 64, 24 };
static Rect B_D_DL = { 10, 34, 300, 46 };
static Rect B_D_FAV = { 10, 88, 146, 38 }, B_D_BGM = { 164, 88, 146, 38 };
static Rect B_D_FULL = { 10, 132, 146, 38 }, B_D_SFX = { 164, 132, 146, 38 };

static void draw_top_detail(void)
{
	background(400, 240);
	char crumb[96];
	snprintf(crumb, sizeof crumb, "%s  /  %s", KIND_NAME[det.kind], det.name);
	top_header(crumb);
	if (det_loading && !det.downloads && !det.thumb[0]) {
		spinner(200, 130, 16, C_GREEN);
		text(200, 156, 0.5f, C_DIM, C2D_AlignCenter, "Loading...");
	} else {
		draw_item_info(&det, true);
	}
	draw_toast(214);
}

static void draw_bottom_detail(void)
{
	background(320, 240);
	button(B_D_BACK, I_BACK, "Back", 0);
	text_fit(76, 6, 0.48f, C_DIM, 0, 236, det.name);
	float frac = 0;
	int st = dl_state_of(det.kind, det.hex, &frac);
	char m[96];
	if (st == Q_ACTIVE || st == Q_SAVING) {
		rrect(B_D_DL.x, B_D_DL.y, B_D_DL.w, B_D_DL.h, 12, C_CARD2);
		snprintf(m, sizeof m, st == Q_SAVING ? "Saving to SD..." : frac >= 0 ? "Downloading  %d%%" : "Downloading...", (int)(frac * 100));
		text(B_D_DL.x + B_D_DL.w / 2, B_D_DL.y + 6, 0.52f, C_TEXT, C2D_AlignCenter, m);
		progress_bar(B_D_DL.x + 14, B_D_DL.y + 28, B_D_DL.w - 28, 8, frac, C_GREEN, frac < 0 || st == Q_SAVING);
	} else if (st == Q_WAIT) {
		button(B_D_DL, I_CLOCK, "Waiting in queue...", 2);
	} else {
		bool have = list_find(&g_hist, det.kind, det.hex) >= 0;
		button(B_D_DL, have ? I_CHECK : I_DOWNLOAD, det_loading ? "Loading..." : have ? "Downloaded - get again" : "Download", det_loading ? 3 : have ? 2 : 1);
	}
	bool fav = list_find(&g_favs, det.kind, det.hex) >= 0;
	button(B_D_FAV, fav ? I_HEART : I_HEART_O, fav ? "Favorited" : "Favorite", fav ? 2 : 0);
	if (det.kind == K_THEME) {
		bool on = bgm_state && !strcmp(bgm_hex, det.hex);
		button(B_D_BGM, on ? I_STOP : I_MUSIC, !det.bgm ? "No BGM" : on && bgm_state == 1 ? "Loading..." : on ? "Stop BGM" : "Play BGM",
		       !det.bgm ? 3 : on ? 2 : 0);
		if (on && bgm_state == 2) {
			// little equalizer
			float lv = bgm_level();
			for (int i = 0; i < 5; i++) {
				float h = 4 + 12 * lv * (0.5f + 0.5f * sinf(g_time * (9 + i * 2.3f) + i));
				rrect(B_D_BGM.x + B_D_BGM.w - 34 + i * 5, B_D_BGM.y + 28 - h, 3, h, 1.5f, C_GREEN_L);
			}
		}
	} else {
		button(B_D_BGM, I_MUSIC, "No BGM", 3);
	}
	button(B_D_FULL, I_FULL, "Full preview", 0);
	button(B_D_SFX, I_SOUND, det.kind != K_THEME ? "No sounds" : det.sfx ? "Theme sounds" : "No custom SFX",
	       det.kind == K_THEME && det.sfx ? 0 : 3);

	const char *where = det.kind == K_THEME ? "Saves to /Themes/ for Anemone3DS" :
	                    det.kind == K_SPLASH ? "Saves to /Splashes/ for Anemone3DS" : "Saves to /Badges/<set>/ for Anemone3DS";
	text(160, 178, 0.42f, C_DIM2, C2D_AlignCenter, where);
	rect(0, 214, 320, 26, rgba(P_BG, 0xe0));
	text(160, 219, 0.42f, C_DIM, C2D_AlignCenter,
	     G_A " Get  " G_X " Fav  " G_Y " BGM  " G_L " Sounds  " G_R " Full  " G_B " Back");
}

// ================================================================ FULL PREVIEW
static void draw_top_full(void)
{
	rect(0, 0, 400, 240, C_BG);
	if (full_tex[0].ok) {
		if (det.kind == K_BADGE) gtex_draw_fit(&full_tex[0], 0, 0, 400, 240, 1);
		else gtex_draw_cover(&full_tex[0], 0, 0, 400, 240);
	} else if (full_loading) {
		spinner(200, 120, 16, C_GREEN);
	} else {
		text(200, 112, 0.55f, C_DIM, C2D_AlignCenter, "No top-screen image");
	}
	float age = g_time - full_hint;
	if (age < 3) {
		u8 a = (u8)(age < 2.5f ? 220 : 220 * (3 - age) / 0.5f);
		rrect(6, 216, 164, 18, 9, rgba(P_BG, a));
		text(14, 217, 0.45f, (C_TEXT & 0xffffff) | ((u32)a << 24), 0, G_B " Back   " G_Y " BGM");
	}
}

static void draw_bottom_full(void)
{
	rect(0, 0, 320, 240, C_BG);
	if (full_tex[1].ok) gtex_draw_cover(&full_tex[1], 0, 0, 320, 240);
	else if (full_loading) spinner(160, 120, 14, C_GREEN);
	else {
		background(320, 240);
		text_wrap(16, 80, 0.6f, C_TEXT, 288, 2, det.name);
		text(16, 120, 0.45f, C_DIM, 0, det.kind == K_BADGE ? "Badge set preview on the top screen" : "No bottom-screen image");
	}
}

// ================================================================ THEME SOUNDS
static Rect B_S_BACK = { 2, 2, 64, 24 };
#define SX_TOP 34
#define SX_W 152
#define SX_H 40

static Rect sfx_tile(int i) { return (Rect){ 6 + (i % 2) * (SX_W + 4), SX_TOP + (i / 2) * (SX_H + 4), SX_W, SX_H }; }

static void draw_top_sfx(void)
{
	background(400, 240);
	char crumb[96];
	snprintf(crumb, sizeof crumb, "%s  /  Sounds", det.name);
	top_header(crumb);
	float px = 8, py = 28;
	rrect(px - 2, py - 2, PV_W + 4, PV_H + 4, 8, C_CARD);
	if (pv_tex.ok) gtex_draw_fit(&pv_tex, px, py, PV_W, PV_H, 1);
	float x = px + PV_W + 12, w = 400 - x - 8;
	icon(I_SOUND, x + 8, 38, 14, C_GREEN_L);
	text(x + 20, 30, 0.62f, C_TEXT, 0, "Theme sounds");
	text_wrap(x, 52, 0.45f, C_DIM, w, 2, det.name);
	// ripple + equalizer while a sound plays
	float age = g_time - sfx_last_t, dur = tsfx_seconds(sfx_last);
	float cx = x + w / 2, cy = 120;
	if (sfx_state == 1) {
		spinner(cx, cy, 14, C_GREEN);
		text(cx, cy + 22, 0.45f, C_DIM, C2D_AlignCenter, "Getting the sounds...");
	} else if (sfx_state == 3) {
		icon(I_X, cx, cy, 20, C_RED);
		text_wrap(x, cy + 18, 0.45f, C_DIM, w, 2, sfx_msg[0] ? sfx_msg : "No custom sounds");
	} else if (sfx_state == 2) {
		bool on = sfx_last >= 0 && age < dur + 0.1f;
		for (int k = 0; k < 3 && on; k++) {
			float t = fmodf(age * 1.6f + k * 0.33f, 1.0f);
			float r = 10 + t * 34;
			for (int a = 0; a < 24; a++) {
				float an = a * (float)M_PI / 12;
				circle(cx + cosf(an) * r, cy + sinf(an) * r, 1.4f, rgba(P_ACC_L, (u8)(200 * (1 - t))));
			}
		}
		circle(cx, cy, 12, on ? C_GREEN : C_CARD2);
		icon(I_SOUND, cx, cy, 13, C_TEXT);
		if (sfx_last >= 0) {
			char m[64];
			snprintf(m, sizeof m, "%s  (%.1fs)", TSFX_NAME[sfx_last], dur);
			text(cx, cy + 46, 0.5f, on ? C_GREEN_L : C_DIM, C2D_AlignCenter, m);
		}
		text_wrap(x, 186, 0.4f, C_DIM2, w, 2, "Sound names follow the usual theme-editor order.");
	}
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter, "Try it: " G_DPAD " cursor   " G_A " play selected   " G_X " open folder   " G_Y " close   " G_B " back");
	draw_toast(190);
}

static void draw_bottom_sfx(void)
{
	background(320, 240);
	button(B_S_BACK, I_BACK, "Back", 0);
	text(76, 5, 0.56f, C_TEXT, 0, "Sounds");
	int n = sfx_state == 2 ? tsfx_count() : 0;
	if (!n) {
		text(160, 110, 0.5f, C_DIM, C2D_AlignCenter, sfx_state == 1 ? "Loading..." : "Nothing to play");
		return;
	}
	for (int i = 0; i < n; i++) {
		Rect r = sfx_tile(i);
		bool playing = i == sfx_last && g_time - sfx_last_t < tsfx_seconds(i) + 0.05f;
		bool s = i == sfx_sel;
		rrect(r.x, r.y, r.w, r.h, 10, playing ? rgba(P_ACC_DD, 255) : s ? rgba(P_ACC_DARK, 255) : C_CARD);
		if (s) routline(r.x, r.y, r.w, r.h, 10, 2, C_GREEN);
		circle(r.x + 18, r.y + r.h / 2, 11, playing ? C_GREEN : C_CARD2);
		icon(playing ? I_SOUND : I_PLAY, r.x + 18 + (playing ? 0 : 1), r.y + r.h / 2, 10, C_TEXT);
		text_fit(r.x + 36, r.y + 5, 0.47f, C_TEXT, 0, r.w - 40, TSFX_NAME[i]);
		char m[24];
		snprintf(m, sizeof m, "%.2fs", tsfx_seconds(i));
		text(r.x + 36, r.y + 21, 0.4f, C_DIM, 0, m);
		if (playing) {
			float p = (g_time - sfx_last_t) / tsfx_seconds(i);
			rect(r.x + 36, r.y + r.h - 5, (r.w - 46) * (p > 1 ? 1 : p), 2, C_GREEN_L);
		}
	}
}

// ================================================================ FILTER
enum { R_SEARCH, R_SORT, R_ORDER, R_CREATED, R_TAG, R_COLOR, R_NSFW, R_AI, R_FEAT,
	R_TOPDRAW, R_TOPFRAME, R_BOTDRAW, R_BOTFRAME, R_RESET, R_NROWS };
static int frows[R_NROWS], nfrows, fsel, fscroll;
static bool fchanged;
static Filters fbackup;
#define FR_TOP 32
#define FR_H 26
#define FR_VIS 6
static Rect B_F_DONE = { 236, 2, 82, 24 };

static void build_rows(void)
{
	nfrows = 0;
	for (int r = 0; r < R_NROWS; r++) {
		if (kind != K_THEME && (r == R_FEAT || (r >= R_TOPDRAW && r <= R_BOTFRAME))) continue;
		frows[nfrows++] = r;
	}
	if (fsel >= nfrows) fsel = nfrows - 1;
}

static const char *NSFW_L[3] = { "Hide", "Show", "Only" };
static const char *AI_L[3] = { "Show", "Hide", "Only" };
static const char *ORDER_L[2] = { "Descending", "Ascending" };

static void tags_text(const Filters *f, char *out, size_t cap)
{
	out[0] = 0;
	for (int i = 0; i < f->ntags; i++) {
		size_t l = strlen(out);
		snprintf(out + l, cap - l, "%s%s", i ? ", " : "", f->tag_name[i]);
	}
	if (!out[0]) snprintf(out, cap, "Any");
}

static void feat_text(const Filters *f, char *out, size_t cap)
{
	out[0] = 0;
	for (int i = 0; i < F_COUNT; i++) {
		if (!f->feat[i]) continue;
		size_t l = strlen(out);
		snprintf(out + l, cap - l, "%s%s%s", l ? ", " : "", f->feat[i] == TRI_NO ? "No " : "", FEATURE_LABEL[i]);
	}
	if (!out[0]) snprintf(out, cap, "Any");
}

static void row_text(int r, char *lab, size_t lc, char *val, size_t vc)
{
	Filters *f = &filt[kind];
	switch (r) {
	case R_SEARCH: snprintf(lab, lc, "Search"); snprintf(val, vc, "%s", f->query[0] ? f->query : "-"); break;
	case R_SORT: snprintf(lab, lc, "Sort by"); snprintf(val, vc, "%s", SORT_LABEL[f->sort]); break;
	case R_ORDER: snprintf(lab, lc, "Order"); snprintf(val, vc, "%s", ORDER_L[f->asc]); break;
	case R_CREATED: snprintf(lab, lc, "Created"); snprintf(val, vc, "%s", CREATED_LABEL[f->created]); break;
	case R_TAG: snprintf(lab, lc, f->ntags > 1 ? "Tags (%d)" : "Tags", f->ntags); tags_text(f, val, vc); break;
	case R_COLOR: snprintf(lab, lc, "Color"); snprintf(val, vc, "%s", COLOR_LABEL[f->color]); break;
	case R_NSFW: snprintf(lab, lc, "Adult content"); snprintf(val, vc, "%s", logged_in ? NSFW_L[f->nsfw] : "Log in first"); break;
	case R_AI: snprintf(lab, lc, "AI-generated content"); snprintf(val, vc, "%s", AI_L[f->ai]); break;
	case R_FEAT: snprintf(lab, lc, "Music, cursor & extras"); feat_text(f, val, vc); break;
	case R_TOPDRAW: snprintf(lab, lc, "Top draw type"); snprintf(val, vc, "%s", TOP_DRAW[f->top_draw]); break;
	case R_TOPFRAME: snprintf(lab, lc, "Top frame type"); snprintf(val, vc, "%s", TOP_FRAME[f->top_frame]); break;
	case R_BOTDRAW: snprintf(lab, lc, "Bottom draw type"); snprintf(val, vc, "%s", BOT_DRAW[f->bot_draw]); break;
	case R_BOTFRAME: snprintf(lab, lc, "Bottom frame type"); snprintf(val, vc, "%s", BOT_FRAME[f->bot_frame]); break;
	case R_RESET: snprintf(lab, lc, "Reset all filters"); val[0] = 0; break;
	}
}

static bool row_is_default(const Filters *f, int r)
{
	switch (r) {
	case R_SEARCH: return !f->query[0];
	case R_SORT: return f->sort == 0;
	case R_ORDER: return !f->asc;
	case R_CREATED: return !f->created;
	case R_TAG: return !f->ntags;
	case R_COLOR: return !f->color;
	case R_AI: return !f->ai;
	case R_FEAT: for (int i = 0; i < F_COUNT; i++) if (f->feat[i]) return false; return true;
	case R_TOPDRAW: return !f->top_draw;
	case R_TOPFRAME: return !f->top_frame;
	case R_BOTDRAW: return !f->bot_draw;
	case R_BOTFRAME: return !f->bot_frame;
	default: return true;
	}
}

static bool filters_active(const Filters *f)
{
	for (int r = R_SORT; r < R_RESET; r++)
		if (r != R_NSFW && !row_is_default(f, r)) return true;
	return false;
}

static int cyc(int v, int n, int d) { return ((v + d) % n + n) % n; }

// single-choice rows: value pointer and number of choices
static int *row_choice(int r, int *n)
{
	Filters *f = &filt[kind];
	switch (r) {
	case R_SORT: *n = f->query[0] ? SORT_COUNT : SORT_COUNT - 1; return &f->sort;
	case R_ORDER: *n = 2; return &f->asc;
	case R_CREATED: *n = 5; return &f->created;
	case R_COLOR: *n = NCOLORS; return &f->color;
	case R_NSFW: *n = 3; return &f->nsfw;
	case R_AI: *n = 3; return &f->ai;
	case R_TOPDRAW: *n = 5; return &f->top_draw;
	case R_TOPFRAME: *n = 4; return &f->top_frame;
	case R_BOTDRAW: *n = 4; return &f->bot_draw;
	case R_BOTFRAME: *n = 6; return &f->bot_frame;
	default: return NULL;
	}
}

static const char *choice_label(int r, int i)
{
	switch (r) {
	case R_SORT: return SORT_LABEL[i];
	case R_ORDER: return ORDER_L[i];
	case R_CREATED: return CREATED_LABEL[i];
	case R_COLOR: return COLOR_LABEL[i];
	case R_NSFW: return NSFW_L[i];
	case R_AI: return AI_L[i];
	case R_TOPDRAW: return TOP_DRAW[i];
	case R_TOPFRAME: return TOP_FRAME[i];
	case R_BOTDRAW: return BOT_DRAW[i];
	case R_BOTFRAME: return BOT_FRAME[i];
	default: return "";
	}
}

static void open_pick(int r);

// D-pad left/right on a row: step through its choices without opening the picker
static void row_change(int r, int d)
{
	Filters *f = &filt[kind];
	if (r == R_NSFW && !logged_in) { sfx_play(S_ERROR); toast("Log in (Menu > Account) to see adult content", C_AMBER); return; }
	if (r == R_RESET) { int n = f->nsfw; filters_reset(f); f->nsfw = n; }
	else {
		int n, *v = row_choice(r, &n);
		if (!v) return;
		*v = cyc(*v, n, d);
	}
	fchanged = true;
	sfx_play(S_TOGGLE);
}

// A / tap on a row
static void row_activate(int r)
{
	if (r == R_SEARCH) { want_kb_search = true; return; } // the keyboard opens after this frame
	if (r == R_RESET) { row_change(r, 1); return; }
	if (r == R_NSFW && !logged_in) { row_change(r, 1); return; }
	open_pick(r);
}

static void open_filter(void)
{
	if (src == SRC_TP) {
		// Theme Plaza: the Filter button cycles the sort order
		plz_sort[kind] = plz_sort[kind] == PLZ_DOWNLOADS ? PLZ_LIKES : plz_sort[kind] == PLZ_LIKES ? PLZ_NEWEST : PLZ_DOWNLOADS;
		char m[120];
		if (plz_sort[kind] != PLZ_NEWEST && filt[kind].query[0])
			snprintf(m, sizeof m, "Sort: %s (clear the search to see it)", PLZ_SORT_NAME[plz_sort[kind]]);
		else
			snprintf(m, sizeof m, "Sort: %s", PLZ_SORT_NAME[plz_sort[kind]]);
		toast(m, C_PINK);
		sfx_play(S_TOGGLE);
		new_search();
		return;
	}
	build_rows();
	fbackup = filt[kind];
	fchanged = false;
	mode = M_FILTER;
	sfx_play(S_OPEN);
}

static void close_filter(void)
{
	mode = M_BROWSE;
	sfx_play(S_BACK);
	if (memcmp(&fbackup, &filt[kind], sizeof fbackup)) new_search();
}

static void draw_top_filter(void)
{
	background(400, 240);
	char crumb[64];
	snprintf(crumb, sizeof crumb, "%s  /  Search & Filter", KIND_NAME[kind]);
	top_header(crumb);
	icon(I_FILTER, 22, 44, 16, C_GREEN_L);
	text(36, 34, 0.75f, C_TEXT, 0, "Search & Filter");
	char m[200], c[32];
	fmt_count(total, c, sizeof c);
	snprintf(m, sizeof m, "%s results with the last search", c);
	text(14, 60, 0.46f, C_DIM, 0, m);
	// active filters as chips
	float x = 14, y = 82, w;
	Filters *f = &filt[kind];
	text(14, y, 0.45f, C_DIM2, 0, "Active:");
	x = 62;
	int shown = 0;
	char lab[48], val[200];
	for (int i = 0; i < nfrows; i++) {
		int r = frows[i];
		if (r == R_RESET || r == R_NSFW || row_is_default(f, r)) continue;
		row_text(r, lab, sizeof lab, val, sizeof val);
		snprintf(m, sizeof m, "%s: %s", lab, val);
		float cw = text_w(0.4f, m) + 10;
		if (cw > 376) cw = 376;
		if (x + cw > 390) { x = 14; y += 17; }
		if (y > 180) break;
		chip(x, y, m, rgba(P_ACC_DARK, 255), C_GREEN_L, &w);
		x += w + 4;
		shown++;
	}
	if (!shown) text(62, y, 0.45f, C_DIM, 0, "none - showing everything");
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter,
	     G_DPAD " choose   " G_A " open the choices   " G_L "/" G_R " quick change   " G_B " apply & back");
	draw_toast(190);
}

static void draw_bottom_filter(void)
{
	background(320, 240);
	text(10, 5, 0.58f, C_TEXT, 0, "Filters");
	text(66, 8, 0.42f, C_DIM, 0, KIND_NAME[kind]);
	button(B_F_DONE, I_CHECK, "Apply", 1);
	if (fsel < fscroll) fscroll = fsel;
	if (fsel >= fscroll + FR_VIS + 1) fscroll = fsel - FR_VIS;
	char lab[48], val[200];
	for (int i = fscroll; i < nfrows && i < fscroll + FR_VIS + 1; i++) {
		int r = frows[i];
		float y = FR_TOP + (i - fscroll) * FR_H;
		bool s = i == fsel;
		rrect(4, y, 312, FR_H - 3, 9, s ? rgba(P_ACC_DARK, 255) : C_CARD);
		if (s) rrect(4, y, 4, FR_H - 3, 2, C_GREEN);
		row_text(r, lab, sizeof lab, val, sizeof val);
		text_fit(14, y + 4, 0.47f, r == R_RESET ? C_RED : C_TEXT, 0, 150, lab);
		if (val[0]) {
			float vw = text_w(0.45f, val) + 16;
			if (vw > 150) vw = 150;
			float vx = 310 - vw;
			if (r == R_COLOR && filt[kind].color) {
				circle(vx - 9, y + 11, 6, rgba(COLOR_RGB[filt[kind].color], 255));
			}
			rrect(vx, y + 3, vw, FR_H - 9, 8, s ? C_GREEN_D : C_CARD2);
			text_fit(vx + 8, y + 4.5f, 0.45f, C_TEXT, 0, vw - 14, val);
		}
	}
	// scrollbar
	if (nfrows > FR_VIS + 1) {
		float th = 180.0f * (FR_VIS + 1) / nfrows, ty = FR_TOP + 180.0f * fscroll / nfrows;
		rrect(316, ty, 3, th, 1.5f, C_LINE);
	}
	rect(0, 214, 320, 26, rgba(P_BG, 0xe0));
	text(160, 219, 0.42f, C_DIM, C2D_AlignCenter, "Tap a row to see all its choices");
}

// ---------------------------------------------------------------- choice picker (one filter row)
// Shows every choice of a row at once as chips. Tags and extras take several at a time.
enum { PO_CHOICE, PO_FEAT, PO_TAG_ON, PO_TAG, PO_SEARCH, PO_CLEAR, PO_ALL };
typedef struct { int type, idx, state; char label[64]; u32 dot; float x, y, w; } PickOpt;
#define PK_MAX 80
#define PK_TOP 30
#define PK_BOT 210
#define PK_CH 24
static PickOpt pk[PK_MAX];
static int pk_n, pk_row, pk_sel;
static float pk_scroll, pk_content_h, pk_ty0, pk_scroll0;
static bool pk_touch, pk_dragged;
static char pk_search[TAG_LEN];
static TagOpt pk_tags[64];
static int pk_ntags;
static char pk_err[96];
static float pk_refresh_at = -1;     // tag suggestions follow the chosen tags (after a short pause)
static bool want_kb_tag;

static bool pk_multi(void) { return pk_row == R_TAG || pk_row == R_FEAT; }

static void pk_build(void)
{
	Filters *f = &filt[kind];
	pk_n = 0;
	PickOpt *o;
#define ADD(t, i, st, ...) do { if (pk_n < PK_MAX) { o = &pk[pk_n++]; memset(o, 0, sizeof *o); o->type = t; o->idx = i; o->state = st; snprintf(o->label, sizeof o->label, __VA_ARGS__); } } while (0)
	if (pk_row == R_TAG) {
		ADD(PO_SEARCH, 0, 3, "Search all tags...");
		if (pk_search[0]) ADD(PO_ALL, 0, 3, "Show suggested tags");
		if (f->ntags) ADD(PO_CLEAR, 0, 3, "Clear tags");
		for (int i = 0; i < f->ntags; i++) ADD(PO_TAG_ON, i, 1, "%s", f->tag_name[i]);
		for (int i = 0; i < pk_ntags; i++) {
			bool on = false;
			for (int j = 0; j < f->ntags && !on; j++) on = !strcmp(f->tag_key[j], pk_tags[i].key);
			if (on) continue;
			ADD(PO_TAG, i, 0, "%s", pk_tags[i].name);
		}
	} else if (pk_row == R_FEAT) {
		for (int i = 0; i < F_COUNT; i++) {
			ADD(PO_FEAT, i, f->feat[i] == TRI_YES ? 1 : f->feat[i] == TRI_NO ? 2 : 0, "%s%s",
			    f->feat[i] == TRI_NO ? "No " : "", FEATURE_LABEL[i]);
		}
	} else {
		int n, *v = row_choice(pk_row, &n);
		for (int i = 0; v && i < n; i++) {
			ADD(PO_CHOICE, i, *v == i, "%s", choice_label(pk_row, i));
			if (pk_row == R_COLOR && i) o->dot = rgba(COLOR_RGB[i], 255);
		}
	}
#undef ADD
	// flow layout
	float x = 6, y = 0;
	for (int i = 0; i < pk_n; i++) {
		PickOpt *p = &pk[i];
		float w = text_w(0.5f, p->label) + 20 + (p->dot ? 16 : 0);
		if (w > 300) w = 300;
		if (x + w > 314 && x > 6) { x = 6; y += PK_CH + 5; }
		p->x = x; p->y = y; p->w = w;
		x += w + 5;
	}
	pk_content_h = pk_n ? y + PK_CH : 0;
	if (pk_sel >= pk_n) pk_sel = pk_n ? pk_n - 1 : 0;
}

static void pk_request(void)
{
	request_tags(pk_search);
	pk_refresh_at = -1;
}

static void open_pick(int r)
{
	pk_row = r;
	pk_scroll = 0;
	pk_sel = 0;
	pk_err[0] = 0;
	if (r == R_TAG) {
		pk_search[0] = 0;
		pk_ntags = 0;
		pk_request();
	} else {
		int n, *v = row_choice(r, &n);
		if (v) pk_sel = *v;
	}
	pk_build();
	mode = M_PICK;
	sfx_play(S_OPEN);
}

static void close_pick(void)
{
	mode = M_FILTER;
	sfx_play(S_BACK);
}

static void tag_add(const char *key, const char *name)
{
	Filters *f = &filt[kind];
	for (int j = 0; j < f->ntags; j++) if (!strcmp(f->tag_key[j], key)) return;
	if (f->ntags >= MAX_TAGS) { sfx_play(S_ERROR); toast("That's the most tags at once (8)", C_AMBER); return; }
	snprintf(f->tag_key[f->ntags], TAG_LEN, "%s", key);
	snprintf(f->tag_name[f->ntags], TAG_LEN, "%s", name);
	f->ntags++;
}

static void tag_remove(int i)
{
	Filters *f = &filt[kind];
	if (i < 0 || i >= f->ntags) return;
	for (int j = i; j + 1 < f->ntags; j++) {
		memcpy(f->tag_key[j], f->tag_key[j + 1], TAG_LEN);
		memcpy(f->tag_name[j], f->tag_name[j + 1], TAG_LEN);
	}
	f->ntags--;
	memset(f->tag_key[f->ntags], 0, TAG_LEN);   // keep unused slots zero so filter changes compare cleanly
	memset(f->tag_name[f->ntags], 0, TAG_LEN);
}

static void pk_activate(int i)
{
	if (i < 0 || i >= pk_n) return;
	PickOpt *p = &pk[i];
	Filters *f = &filt[kind];
	switch (p->type) {
	case PO_CHOICE: {
		int n, *v = row_choice(pk_row, &n);
		if (v) *v = p->idx;
		fchanged = true;
		sfx_play(S_SELECT);
		mode = M_FILTER;   // one choice: done
		return;
	}
	case PO_FEAT: f->feat[p->idx] = cyc(f->feat[p->idx], 3, 1); break;
	case PO_TAG_ON: tag_remove(p->idx); pk_refresh_at = g_time + 0.7f; break;
	case PO_TAG: tag_add(pk_tags[p->idx].key, pk_tags[p->idx].name); pk_refresh_at = g_time + 0.7f; break;
	case PO_SEARCH: want_kb_tag = true; sfx_play(S_SELECT); return;
	case PO_ALL: pk_search[0] = 0; pk_scroll = 0; pk_request(); break;
	case PO_CLEAR: while (f->ntags) tag_remove(f->ntags - 1); pk_refresh_at = g_time + 0.3f; break;
	}
	fchanged = true;
	sfx_play(S_TOGGLE);
	pk_build();
}

static void keyboard_tag(void)
{
	SwkbdState kb;
	char out[TAG_LEN];
	swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, sizeof out - 1);
	swkbdSetHintText(&kb, "Find tags, e.g. zelda (blank = suggestions)");
	swkbdSetInitialText(&kb, pk_search);
	if (swkbdInputText(&kb, out, sizeof out) == SWKBD_BUTTON_CONFIRM) {
		snprintf(pk_search, sizeof pk_search, "%s", out);
		pk_scroll = 0;
		pk_sel = 0;
		pk_ntags = 0;
		pk_request();
		pk_build();
		sfx_play(S_SELECT);
	}
}

static void pk_poll(void)
{
	if (pk_row != R_TAG) return;
	LightLock_Lock(&L);
	if (tg_ready) {
		tg_ready = false;
		tg_loading = false;
		pk_ntags = tg_n;
		memcpy(pk_tags, tg_opts, sizeof(TagOpt) * tg_n);
		snprintf(pk_err, sizeof pk_err, "%s", tg_err);
		LightLock_Unlock(&L);
		pk_build();
	} else {
		LightLock_Unlock(&L);
	}
	if (pk_refresh_at > 0 && g_time >= pk_refresh_at && !pk_touch) {
		pk_request();
	}
}

static void pk_keep_visible(void)
{
	if (pk_sel < 0 || pk_sel >= pk_n) return;
	float y = pk[pk_sel].y, h = PK_BOT - PK_TOP;
	if (y - pk_scroll < 0) pk_scroll = y;
	if (y + PK_CH - pk_scroll > h) pk_scroll = y + PK_CH - h;
}

static void pk_clamp(void)
{
	float maxs = pk_content_h - (PK_BOT - PK_TOP) + 4;
	if (pk_scroll > maxs) pk_scroll = maxs;
	if (pk_scroll < 0) pk_scroll = 0;
}

// D-pad up/down: the option in the row above/below that is closest horizontally
static void pk_vert(int d)
{
	if (pk_sel >= pk_n) return;
	float cy = pk[pk_sel].y, cx = pk[pk_sel].x + pk[pk_sel].w / 2, ty = -1;
	for (int i = d > 0 ? pk_sel + 1 : pk_sel - 1; i >= 0 && i < pk_n; i += d)
		if (pk[i].y != cy) { ty = pk[i].y; break; }
	if (ty < 0) return;
	int best = -1;
	float bd = 1e9f;
	for (int i = 0; i < pk_n; i++) {
		if (pk[i].y != ty) continue;
		float dd = fabsf(pk[i].x + pk[i].w / 2 - cx);
		if (dd < bd) { bd = dd; best = i; }
	}
	if (best >= 0) { pk_sel = best; sfx_play(S_MOVE); }
}

static const char *pick_title(void)
{
	static char t[48], v[8];
	row_text(pk_row, t, sizeof t, v, 1);
	return t;
}

static void draw_top_pick(void)
{
	background(400, 240);
	char crumb[96];
	snprintf(crumb, sizeof crumb, "%s  /  Filter  /  %s", KIND_NAME[kind], pick_title());
	top_header(crumb);
	icon(I_FILTER, 22, 44, 16, C_GREEN_L);
	text_fit(36, 34, 0.75f, C_TEXT, 0, 350, pick_title());
	Filters *f = &filt[kind];
	char m[400];
	float y = 62;
	if (pk_row == R_TAG) {
		text(14, y, 0.46f, C_DIM, 0, pk_search[0] ? "Tags matching your search. Tap as many as you like - themes need all of them."
		                                         : "Tags that go with your other filters, most used first. Pick several -");
		if (!pk_search[0]) text(14, y + 15, 0.46f, C_DIM, 0, "results must have all of them. The list adapts to what you pick.");
		y += 38;
		snprintf(m, sizeof m, "Picked (%d/%d): ", f->ntags, MAX_TAGS);
		size_t l = strlen(m);
		if (f->ntags) tags_text(f, m + l, sizeof m - l); else snprintf(m + l, sizeof m - l, "none");
		y += 15 * text_wrap(14, y, 0.48f, C_TEXT, 372, 4, m) + 8;
		if (!logged_in) text_wrap(14, y, 0.42f, C_DIM2, 372, 2, "Log in (Menu > Account) with Adult content set to Show on Themezer to get adult tags too.");
		else if (f->nsfw == 0) text_wrap(14, y, 0.42f, C_DIM2, 372, 2, "Adult tags are hidden. Set the Adult content filter to Show or Only to include them.");
		else text(14, y, 0.42f, C_PINK, 0, f->nsfw == 2 ? "Showing tags from adult content only." : "Adult tags are included.");
	} else if (pk_row == R_FEAT) {
		text(14, y, 0.46f, C_DIM, 0, "Tap once: must have it. Tap again: must NOT have it. Again: any.");
		y += 24;
		feat_text(f, m, sizeof m);
		text(14, y, 0.48f, C_TEXT, 0, "Now: ");
		text_wrap(52, y, 0.48f, C_GREEN_L, 334, 4, m);
	} else {
		text(14, y, 0.46f, C_DIM, 0, "Tap one to pick it.");
	}
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter, pk_row == R_TAG ? G_DPAD " move   " G_A " pick   " G_Y " search tags   " G_X " clear   " G_B " done"
	                                                              : G_DPAD " move   " G_A " pick   " G_B " done");
	draw_toast(190);
}

static Rect B_PK_DONE = { 236, 2, 82, 24 };

static void draw_bottom_pick(void)
{
	background(320, 240);
	pk_clamp();
	for (int i = 0; i < pk_n; i++) {
		PickOpt *p = &pk[i];
		float y = PK_TOP + 2 + p->y - pk_scroll;
		if (y + PK_CH < PK_TOP || y > PK_BOT) continue;
		bool s = i == pk_sel;
		u32 bg = p->state == 1 ? C_GREEN_D : p->state == 2 ? rgba(0x7f1d1d, 255) : C_CARD2;
		if (p->state == 3) bg = C_CARD;
		rrect(p->x, y, p->w, PK_CH, 12, bg);
		if (s) rframe(p->x - 1, y - 1, p->w + 2, PK_CH + 2, 13, 2, C_GREEN_L, bg);
		else if (p->state == 3) rframe(p->x, y, p->w, PK_CH, 12, 1.2f, C_GREEN, bg);
		float tx = p->x + 10;
		if (p->dot) { circle(tx + 5, y + PK_CH / 2, 6, p->dot); tx += 16; }
		u32 fg = p->state == 3 ? C_GREEN_L : C_TEXT;
		text_fit(tx, y + 3.5f, 0.5f, fg, 0, p->x + p->w - tx - 8, p->label);
	}
	if (pk_row == R_TAG && pk_n <= 3) {
		float y = PK_TOP + 2 + pk_content_h + 30 - pk_scroll;
		if (tg_loading) { spinner(140, y + 8, 8, C_GREEN); text(156, y, 0.46f, C_TEXT, 0, "Loading tags"); }
		else text_wrap(14, y, 0.46f, C_DIM, 292, 3, pk_err[0] ? pk_err : pk_search[0] ? "No tags match that." : "No tags here - loosen the other filters.");
	} else if (pk_row == R_TAG && tg_loading) {
		spinner(306, 14, 6, C_GREEN);
	}
	// header over the scrolled chips
	rect(0, 0, 320, PK_TOP - 1, rgba(P_BG, 0xf4));
	text_fit(10, 5, 0.58f, C_TEXT, 0, 220, pick_title());
	button(B_PK_DONE, I_CHECK, "Done", 1);
	// scrollbar
	float vis = PK_BOT - PK_TOP;
	if (pk_content_h > vis) {
		float th = vis * vis / pk_content_h, ty = PK_TOP + vis * pk_scroll / pk_content_h;
		rrect(316, ty, 3, th, 1.5f, C_LINE);
	}
	rect(0, 214, 320, 26, rgba(P_BG, 0xe0));
	text(160, 219, 0.42f, C_DIM, C2D_AlignCenter, pk_multi() ? "Tap to pick several   drag to scroll" : "Tap a choice");
}

static void pick_input(u32 down, u32 rep, u32 held, touchPosition tp)
{
	pk_poll();
	int old = pk_sel;
	if ((rep & KEY_RIGHT) && pk_sel + 1 < pk_n) pk_sel++;
	if ((rep & KEY_LEFT) && pk_sel > 0) pk_sel--;
	if (pk_sel != old) sfx_play(S_MOVE);
	if (rep & KEY_DOWN) pk_vert(1);
	if (rep & KEY_UP) pk_vert(-1);
	if (pk_sel != old) pk_keep_visible();
	if (down & KEY_A) pk_activate(pk_sel);
	if (pk_row == R_TAG && (down & KEY_Y)) want_kb_tag = true;
	if (pk_row == R_TAG && (down & KEY_X) && filt[kind].ntags) {
		for (int i = 0; i < pk_n; i++) if (pk[i].type == PO_CLEAR) { pk_activate(i); break; }
	}
	if (down & KEY_B) { close_pick(); return; }
	// touch: tap picks, drag scrolls
	if (down & KEY_TOUCH) {
		if (hit(B_PK_DONE, tp)) { close_pick(); return; }
		pk_touch = tp.py >= PK_TOP && tp.py < PK_BOT;
		pk_dragged = false;
		pk_ty0 = tp.py;
		pk_scroll0 = pk_scroll;
	} else if ((held & KEY_TOUCH) && pk_touch) {
		if (fabsf(tp.py - pk_ty0) > 6) pk_dragged = true;
		if (pk_dragged) { pk_scroll = pk_scroll0 - (tp.py - pk_ty0); pk_clamp(); }
	}
	static touchPosition prev;
	if (!(held & KEY_TOUCH) && pk_touch) {
		pk_touch = false;
		if (!pk_dragged) {
			float cy = prev.py - PK_TOP - 2 + pk_scroll;
			for (int i = 0; i < pk_n; i++) {
				PickOpt *p = &pk[i];
				if (prev.px >= p->x && prev.px < p->x + p->w && cy >= p->y && cy < p->y + PK_CH) {
					pk_sel = i;
					pk_activate(i);
					break;
				}
			}
		}
	}
	if (held & KEY_TOUCH) prev = tp;
}

// ================================================================ QUEUE
static int qsel, qscroll;
#define Q_TOP 32
#define Q_H 40
#define Q_VIS 4
static Rect B_Q_BACK = { 2, 2, 64, 24 }, B_Q_CLEAR = { 214, 2, 104, 24 };
static Rect B_Q_CANCEL = { 10, 206, 146, 30 }, B_Q_OPEN = { 164, 206, 146, 30 };
static u32 q_last_now;
static u64 q_last_t;
static float q_speed;
static int q_last_id;

static const char *state_word(int st)
{
	switch (st) {
	case Q_WAIT: return "Waiting";
	case Q_ACTIVE: return "Downloading";
	case Q_SAVING: return "Saving";
	case Q_DONE: return "Done";
	case Q_FAIL: return "Failed";
	default: return "Cancelled";
	}
}

static void draw_top_queue(void)
{
	background(400, 240);
	top_header("Download queue");
	icon(I_DOWNLOAD, 22, 44, 16, C_GREEN_L);
	text(36, 34, 0.75f, C_TEXT, 0, "Downloads");
	dl_lock();
	int n;
	DlItem *q = dl_items(&n);
	int act = -1, waiting = 0, done = 0, failed = 0;
	for (int i = 0; i < n; i++) {
		if (q[i].state == Q_ACTIVE || q[i].state == Q_SAVING) act = i;
		else if (q[i].state == Q_WAIT) waiting++;
		else if (q[i].state == Q_DONE) done++;
		else if (q[i].state == Q_FAIL) failed++;
	}
	char m[160], a[32], b[32];
	snprintf(m, sizeof m, "%d waiting  -  %d done%s", waiting, done, failed ? "  -  some failed" : "");
	text(14, 60, 0.46f, C_DIM, 0, m);
	rrect(10, 80, 380, 96, 12, C_CARD);
	if (act >= 0) {
		DlItem *d = &q[act];
		// live speed meter
		u64 now = osGetTime();
		if (d->id != q_last_id) { q_last_id = d->id; q_last_now = 0; q_last_t = now; q_speed = 0; }
		if (now - q_last_t >= 500) {
			float sp = (d->now - q_last_now) * 1000.0f / (now - q_last_t);
			q_speed = q_speed ? q_speed * 0.6f + sp * 0.4f : sp;
			q_last_now = d->now; q_last_t = now;
		}
		text(22, 86, 0.42f, kind_col(d->kind), 0, KIND_ONE[d->kind]);
		text_fit(22, 100, 0.6f, C_TEXT, 0, 356, d->name);
		float frac = d->total ? (float)d->now / d->total : -1;
		progress_bar(22, 126, 356, 10, frac, C_GREEN, frac < 0 || d->state == Q_SAVING);
		fmt_bytes(d->now, a, sizeof a);
		fmt_bytes(d->total, b, sizeof b);
		if (d->state == Q_SAVING) snprintf(m, sizeof m, d->kind == K_BADGE ? "Unpacking badges..." : "Saving to SD card...");
		else if (d->total) {
			char sp[32];
			fmt_bytes((u32)q_speed, sp, sizeof sp);
			int eta = q_speed > 1 ? (int)((d->total - d->now) / q_speed) : -1;
			if (eta >= 0) snprintf(m, sizeof m, "%s / %s   -   %s/s   -   %ds left", a, b, sp, eta);
			else snprintf(m, sizeof m, "%s / %s   -   %s/s", a, b, sp);
		} else snprintf(m, sizeof m, "%s", a);
		text(22, 142, 0.45f, C_DIM, 0, m);
		char path[256];
		dl_target_path(d->kind, d->name, d->hex, path, sizeof path);
		snprintf(m, sizeof m, "-> %s", path + 5);
		text_fit(22, 157, 0.4f, C_DIM2, 0, 356, m);
	} else {
		icon(I_CHECK, 200, 112, 18, C_DIM2);
		text(200, 126, 0.5f, C_DIM, C2D_AlignCenter, n ? "Nothing downloading right now" : "No downloads yet");
		text(200, 144, 0.42f, C_DIM2, C2D_AlignCenter, "Press " G_A " on any item to add it here");
	}
	dl_unlock();
	text(200, 186, 0.42f, C_DIM2, C2D_AlignCenter, "One download at a time - the rest wait their turn so each one is fast.");
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter, G_X " cancel/remove   " G_Y " clear finished   " G_A " open item   " G_B " back");
	draw_toast(190);
}

static void draw_bottom_queue(void)
{
	background(320, 240);
	button(B_Q_BACK, I_BACK, "Back", 0);
	text(76, 5, 0.56f, C_TEXT, 0, "Queue");
	button(B_Q_CLEAR, I_TRASH, "Clear done", 0);
	dl_lock();
	int n;
	DlItem *q = dl_items(&n);
	if (qsel >= n) qsel = n ? n - 1 : 0;
	if (qsel < qscroll) qscroll = qsel;
	if (qsel >= qscroll + Q_VIS) qscroll = qsel - Q_VIS + 1;
	if (!n) text(160, 100, 0.5f, C_DIM, C2D_AlignCenter, "The queue is empty");
	for (int i = qscroll; i < n && i < qscroll + Q_VIS; i++) {
		DlItem *d = &q[i];
		float y = Q_TOP + (i - qscroll) * Q_H;
		bool s = i == qsel;
		rrect(4, y, 312, Q_H - 4, 10, s ? rgba(P_ACC_DARK, 255) : C_CARD);
		rrect(4, y, 4, Q_H - 4, 2, kind_col(d->kind));
		text_fit(14, y + 3, 0.47f, C_TEXT, 0, 200, d->name);
		u32 sc = d->state == Q_DONE ? C_GREEN_L : d->state == Q_FAIL ? C_RED : d->state == Q_CANCELLED ? C_DIM2 : C_AMBER;
		text(306, y + 3, 0.42f, sc, C2D_AlignRight, state_word(d->state));
		if (d->state == Q_ACTIVE || d->state == Q_SAVING) {
			float frac = d->total ? (float)d->now / d->total : -1;
			progress_bar(14, y + 22, 292, 6, frac, C_GREEN, frac < 0 || d->state == Q_SAVING);
		} else {
			text_fit(14, y + 19, 0.4f, C_DIM, 0, 292, d->state == Q_WAIT ? KIND_ONE[d->kind] : d->msg);
		}
	}
	bool can_cancel = n && qsel < n;
	const char *cl = can_cancel && q[qsel].state <= Q_SAVING ? "Cancel" : "Remove";
	dl_unlock();
	button(B_Q_CANCEL, I_X, cl, can_cancel ? 4 : 3);
	button(B_Q_OPEN, I_PLAY, "Open item", can_cancel ? 0 : 3);
}

// ================================================================ MENU
enum { MI_FAVS, MI_HIST, MI_QUEUE, MI_ACCOUNT, MI_THEME, MI_SOUND, MI_SFX, MI_BGM, MI_BADGES, MI_PATREON, MI_ABOUT, MI_EXIT, MI_COUNT };
static Rect B_M_UPD = { 192, 2, 126, 24 };
static int msel, mscroll;
static void open_update(void);
static void open_about_link(int which);
static float at_t0;
#define MN_TOP 28
#define MN_H 26
#define MN_VIS 8

static void draw_top_menu(void)
{
	background(400, 240);
	float bob = sinf(g_time * 2) * 3;
	logo(110, 52 + bob, 2.2f);
	text(200, 112, 0.5f, C_DIM, C2D_AlignCenter, "3DS/2DS Hub  -  themes, splashes & badge sets");
	char m[96];
	snprintf(m, sizeof m, "%d favorites  -  %d downloaded", g_favs.n, g_hist.n);
	text(200, 132, 0.46f, C_GREEN_L, C2D_AlignCenter, m);
	if (msel == MI_THEME) {
		// palette strip
		for (int t = 0; t < UI_THEME_COUNT; t++) {
			float x = 200 + (t - (UI_THEME_COUNT - 1) / 2.0f) * 26;
			bool cur = t == g_ui_theme;
			circle(x, 160, cur ? 10 : 7, ui_theme_accent(t));
			if (cur) ring(x, 160, 13, 1.5f, C_TEXT);
		}
		text(200, 176, 0.44f, C_TEXT, C2D_AlignCenter, ui_theme_name(g_ui_theme));
	} else {
		text(200, 168, 0.4f, C_DIM2, C2D_AlignCenter, APP_TITLE " " APP_VERSION " - unofficial homebrew client");
		text(200, 182, 0.4f, C_DIM2, C2D_AlignCenter, "Not affiliated with Themezer. Content belongs to its creators.");
	}
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter, msel == MI_THEME ? G_DPAD " change theme   " G_A " next   " G_B " back" : G_A " select   " G_Y " updates   " G_B " back   START: exit");
	draw_toast(190);
}

static void draw_bottom_menu(void)
{
	background(320, 240);
	text(10, 5, 0.58f, C_TEXT, 0, "Menu & settings");
	// always-visible update button: theme accent like "Apply"; turns green (and pulses) when a new version is out
	{
		bool avail = g_up.state == UP_AVAILABLE, done = g_up.state == UP_DONE;
		const char *lab = avail ? "Update now!" : done ? "Restart app" : update_busy() ? "Checking..." : "Updates";
		if (avail || done) {
			float pulse = avail ? 0.5f + 0.5f * sinf(g_time * 5) : 0;
			if (avail) rrect(B_M_UPD.x - 2, B_M_UPD.y - 2, B_M_UPD.w + 4, B_M_UPD.h + 4, 14, C2D_Color32(52, 211, 153, (u8)(70 + 110 * pulse)));
			rrect2(B_M_UPD.x, B_M_UPD.y, B_M_UPD.w, B_M_UPD.h, 12, C2D_Color32(52, 211, 153, 255), C2D_Color32(5, 150, 105, 255));
			icon(I_DOWNLOAD, B_M_UPD.x + 14, B_M_UPD.y + 12, 11, C_TEXT);
			text_fit(B_M_UPD.x + 24, B_M_UPD.y + 4, 0.5f, C_TEXT, 0, B_M_UPD.w - 30, lab);
		} else {
			button(B_M_UPD, I_DOWNLOAD, lab, 1);
		}
	}
	static const int ic[MI_COUNT] = { I_HEART, I_CHECK, I_DOWNLOAD, I_USER, I_STAR, I_SOUND, I_SOUND, I_MUSIC, I_BADGE, I_HEART, I_INFO, I_EXIT };
	if (msel < mscroll) mscroll = msel;
	if (msel >= mscroll + MN_VIS) mscroll = msel - MN_VIS + 1;
	for (int i = mscroll; i < MI_COUNT && i < mscroll + MN_VIS; i++) {
		float y = MN_TOP + (i - mscroll) * MN_H;
		bool s = i == msel;
		rrect(4, y, 306, MN_H - 3, 9, s ? rgba(P_ACC_DARK, 255) : C_CARD);
		icon(ic[i], 20, y + 11.5f, 12, i == MI_EXIT ? C_RED : i == MI_BADGES ? C_AMBER : i == MI_PATREON ? C_PINK : s ? C_GREEN_L : C_DIM);
		char lab[64], val[64] = "";
		switch (i) {
		case MI_FAVS: snprintf(lab, sizeof lab, "Favorites"); snprintf(val, sizeof val, "%d", g_favs.n); break;
		case MI_HIST: snprintf(lab, sizeof lab, "Downloaded / installed"); snprintf(val, sizeof val, "%d", g_hist.n); break;
		case MI_QUEUE: snprintf(lab, sizeof lab, "Download queue"); snprintf(val, sizeof val, "%d active", dl_pending()); break;
		case MI_ACCOUNT: snprintf(lab, sizeof lab, "Account / NSFW login"); snprintf(val, sizeof val, "%s", logged_in ? g_set.user : "Not logged in"); break;
		case MI_THEME: snprintf(lab, sizeof lab, "App theme"); snprintf(val, sizeof val, "< %s >", ui_theme_name(g_ui_theme)); break;
		case MI_SOUND: snprintf(lab, sizeof lab, "UI sound style"); snprintf(val, sizeof val, "%s", SFX_VARIANT_NAME[g_set.sound_variant]); break;
		case MI_SFX: snprintf(lab, sizeof lab, "UI sounds"); snprintf(val, sizeof val, "%s", g_set.sound_on ? "On" : "Off"); break;
		case MI_BGM: snprintf(lab, sizeof lab, "Auto-play BGM in details"); snprintf(val, sizeof val, "%s", g_set.autoplay_bgm ? "On" : "Off"); break;
		case MI_BADGES: snprintf(lab, sizeof lab, "Install badges to HOME Menu"); snprintf(val, sizeof val, "Experimental"); break;
		case MI_PATREON: snprintf(lab, sizeof lab, "Support me on Patreon"); snprintf(val, sizeof val, "Thank you!"); break;
		case MI_ABOUT: snprintf(lab, sizeof lab, "About & GitHub"); snprintf(val, sizeof val, "v" APP_VERSION); break;
		default: snprintf(lab, sizeof lab, "Exit"); break;
		}
		if (i == MI_THEME) circle(296, y + 11.5f, 5, C_GREEN);
		text(34, y + 4, 0.48f, i == MI_EXIT ? C_RED : C_TEXT, 0, lab);
		if (val[0]) text_fit(i == MI_THEME ? 286 : 302, y + 5, 0.44f, i == MI_BADGES ? C_AMBER : i == MI_PATREON ? C_PINK : s ? C_GREEN_L : C_DIM, C2D_AlignRight, 120, val);
	}
	// scroll bar
	float th = 8 * MN_H * MN_VIS / (float)MI_COUNT, ty = MN_TOP + (MN_VIS * MN_H - th) * mscroll / (float)(MI_COUNT - MN_VIS);
	rrect(313, MN_TOP, 4, MN_VIS * MN_H - 3, 2, C_CARD);
	rrect(313, ty, 4, th > MN_VIS * MN_H ? MN_VIS * MN_H : th, 2, C_DIM2);
}

static void set_theme(int t)
{
	ui_set_theme(t);
	g_set.ui_theme = g_ui_theme;
	settings_save();
	sfx_play(S_TOGGLE);
}

static void open_badges(void);
static void open_about(void);

static void menu_activate(int i, bool *quit)
{
	switch (i) {
	case MI_FAVS: case MI_HIST: open_list(i == MI_FAVS ? &g_favs : &g_hist); break;
	case MI_QUEUE: mode = M_QUEUE; sfx_play(S_OPEN); break;
	case MI_ACCOUNT: open_account(); break;
	case MI_THEME: set_theme(g_ui_theme + 1); break;
	case MI_SOUND:
		g_set.sound_variant = (g_set.sound_variant + 1) % SV_COUNT;
		sfx_set_variant(g_set.sound_variant);
		sfx_play(S_DONE);
		settings_save();
		break;
	case MI_SFX:
		g_set.sound_on = !g_set.sound_on;
		sfx_set_enabled(g_set.sound_on);
		sfx_play(S_TOGGLE);
		settings_save();
		break;
	case MI_BGM: g_set.autoplay_bgm = !g_set.autoplay_bgm; sfx_play(S_TOGGLE); settings_save(); break;
	case MI_BADGES: open_badges(); break;
	case MI_PATREON: open_about_link(1); break;
	case MI_ABOUT: open_about(); break;
	default: *quit = true; break;
	}
}

// ================================================================ BADGES (experimental HOME Menu install)
static Rect B_B_BACK = { 2, 2, 64, 24 };
static Rect B_B_INSTALL = { 10, 120, 300, 40 }, B_B_RESTORE = { 10, 168, 300, 32 };
static float bdg_armed = -10;
static int bdg_from;

static void open_badges(void)
{
	bdg_from = mode;
	mode = M_BADGES;
	bdg_armed = -10;
	if (!badges_busy() && (g_badge.stage == 5 || g_badge.stage == 6)) g_badge.stage = 0;
	sfx_play(S_OPEN);
}

static void draw_top_badges(void)
{
	background(400, 240);
	top_header("Install badges  (experimental)");
	icon(I_BADGE, 22, 44, 16, C_AMBER);
	text(36, 34, 0.62f, C_TEXT, 0, "Put badge sets on your HOME Menu");
	const char *lines[] = {
		"Every folder in sdmc:/Badges/ becomes one badge set (that's where",
		"this app saves badge downloads). It replaces the badges you have",
		"now - your original badges are backed up the first time and can be",
		"restored here. Restart the console afterwards to see the badges.",
	};
	for (int i = 0; i < 4; i++) text(14, 62 + i * 15, 0.43f, C_DIM, 0, lines[i]);
	int st = g_badge.stage;
	float y = 132;
	if (st >= 1 && st <= 4) {
		spinner(26, y + 12, 9, C_GREEN);
		static const char *nm[] = { "", "Scanning", "Backing up", "Clearing", "Writing" };
		char m[200];
		snprintf(m, sizeof m, "%s: %s", nm[st], g_badge.msg);
		text_fit(44, y + 3, 0.46f, C_TEXT, 0, 340, m);
		float f = g_badge.total ? (float)g_badge.done / g_badge.total : 0;
		progress_bar(44, y + 24, 340, 8, f, C_GREEN, st != 4);
		if (st == 4 && g_badge.total) { snprintf(m, sizeof m, "%d / %d files  -  %d sets", g_badge.done, g_badge.total, g_badge.sets); text(44, y + 38, 0.4f, C_DIM, 0, m); }
	} else if (st == 5) {
		icon(I_CHECK, 26, y + 12, 16, C_GREEN_L);
		text_wrap(44, y + 3, 0.46f, C_GREEN_L, 340, 3, g_badge.msg);
	} else if (st == 6) {
		icon(I_X, 26, y + 12, 16, C_RED);
		text_wrap(44, y + 3, 0.46f, C_RED, 340, 3, g_badge.msg);
	} else {
		text_wrap(14, y, 0.43f, C_AMBER, 372, 3, "This writes HOME Menu data directly. It's experimental: keep the backup, and use Restore if anything looks wrong.");
	}
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter, G_A " install (press twice)   " G_Y " restore backup   " G_B " back");
	draw_toast(190);
}

static void draw_bottom_badges(void)
{
	background(320, 240);
	button(B_B_BACK, I_BACK, "Back", badges_busy() ? 3 : 0);
	text(76, 5, 0.54f, C_TEXT, 0, "Badges");
	chip(240, 6, "Experimental", rgba(0x78350f, 255), rgba(0xfde68a, 255), NULL);
	int nsets = 0, loose = 0;
	static int cnt_sets = -1, cnt_loose;
	static float cnt_t = -10;
	if (g_time - cnt_t > 2 && !badges_busy()) {
		cnt_t = g_time; cnt_sets = 0; cnt_loose = 0;
		DIR *d = opendir("sdmc:/Badges");
		if (d) {
			struct dirent *e;
			while ((e = readdir(d))) {
				if (e->d_name[0] == '.') continue;
				char pth[300];
				struct stat st;
				snprintf(pth, sizeof pth, "sdmc:/Badges/%s", e->d_name);
				if (stat(pth, &st) == 0 && S_ISDIR(st.st_mode)) cnt_sets++;
				else if (strcasestr(e->d_name, ".png")) cnt_loose++;
			}
			closedir(d);
		}
	}
	nsets = cnt_sets; loose = cnt_loose;
	char m[96];
	snprintf(m, sizeof m, "%d set folder%s%s in sdmc:/Badges", nsets < 0 ? 0 : nsets, nsets == 1 ? "" : "s", loose ? " + loose PNGs" : "");
	text(160, 44, 0.48f, C_TEXT, C2D_AlignCenter, m);
	text(160, 66, 0.42f, C_DIM, C2D_AlignCenter, badges_have_backup() ? "Original badges are backed up" : "No backup yet (made automatically)");
	text(160, 84, 0.4f, C_DIM2, C2D_AlignCenter, "Max 100 sets / 1000 badges");
	bool busy = badges_busy();
	bool armed = g_time - bdg_armed < 3;
	button(B_B_INSTALL, I_BADGE, busy ? "Working..." : armed ? "Sure? Tap again to install" : "Install badges", busy ? 3 : 1);
	button(B_B_RESTORE, I_BACK, "Restore original badges", busy || !badges_have_backup() ? 3 : 0);
}

static void badges_input(u32 down, touchPosition tp)
{
	bool busy = badges_busy();
	bool t = down & KEY_TOUCH;
	if (!busy && ((down & KEY_B) || (t && hit(B_B_BACK, tp)))) { mode = M_MENU; sfx_play(S_BACK); return; }
	if (busy) return;
	if ((down & KEY_A) || (t && hit(B_B_INSTALL, tp))) {
		if (g_time - bdg_armed < 3) { bdg_armed = -10; badges_start_install(); sfx_play(S_SELECT); }
		else { bdg_armed = g_time; sfx_play(S_TOGGLE); }
	}
	if (((down & KEY_Y) || (t && hit(B_B_RESTORE, tp))) && badges_have_backup()) { badges_start_restore(); sfx_play(S_SELECT); }
}

// ================================================================ ABOUT
static Rect B_AB_BACK = { 2, 2, 64, 24 };
static Rect B_AB_WEB = { 132, 128, 180, 44 };
static Rect B_AB_GH = { 126, 2, 92, 24 }, B_AB_PT = { 222, 2, 96, 24 };

// draws a QR code with its white quiet zone; s = pixels per module
static void draw_qr(const uint8_t *m, int n, float x, float y, float s)
{
	float tot = (n + 8) * s;
	rrect(x, y, tot, tot, 6, C2D_Color32(255, 255, 255, 255));
	u32 dark = C2D_Color32(16, 16, 24, 255);
	for (int r = 0; r < n; r++)
		for (int c = 0; c < n;) {
			if (!m[r * QR_MAX + c]) { c++; continue; }
			int e = c;
			while (e < n && m[r * QR_MAX + e]) e++;
			rect(x + (4 + c) * s, y + (4 + r) * s, (e - c) * s, s, dark);
			c = e;
		}
}

// About shows two links: 0 = GitHub, 1 = Patreon (each with its own QR code)
static const char *const ABOUT_URL[2] = { GITHUB_URL, PATREON_URL };
static uint8_t about_qr[2][QR_MAX * QR_MAX];
static int about_qr_n[2] = { -1, -1 };
static int about_link;

static void open_about_link(int which)
{
	mode = M_ABOUT;
	sfx_play(S_OPEN);
	about_link = which;
	for (int i = 0; i < 2; i++)
		if (about_qr_n[i] < 0) {
			char u[128];
			snprintf(u, sizeof u, "https://%s", ABOUT_URL[i]);
			about_qr_n[i] = qr_encode(u, about_qr[i]);
		}
}

static void open_about(void) { open_about_link(0); }

// opens a page in the 3DS Internet Browser (the app is suspended and resumes when it closes)
static void open_in_browser(const char *url)
{
	static char buf[0x400];
	memset(buf, 0, sizeof buf);
	snprintf(buf, sizeof buf, "%s", url);
	aptLaunchSystemApplet(APPID_WEB, buf, sizeof buf, 0);
}

static const u32 PATREON_COL = 0xff4d42ff; // Patreon coral (ABGR)

static void draw_top_about(void)
{
	background(400, 240);
	float bob = sinf(g_time * 2) * 3;
	logo(150, 22 + bob, 1.6f);
	text(200, 60, 0.72f, C_TEXT, C2D_AlignCenter, APP_TITLE);
	text(200, 82, 0.46f, C_DIM, C2D_AlignCenter, "Version " APP_VERSION "  -  " APP_FLAVOR);
	rrect(30, 102, 340, 40, 12, about_link == 0 ? rgba(P_ACC_DARK, 255) : C_CARD);
	icon(I_LINK, 50, 122, 13, C_GREEN_L);
	text(66, 105, 0.4f, C_DIM, 0, "Source code, updates & issues:");
	text(66, 121, 0.5f, C_GREEN_L, 0, GITHUB_URL);
	rrect(30, 148, 340, 40, 12, about_link == 1 ? C2D_Color32(110, 30, 34, 255) : C_CARD);
	icon(I_HEART, 50, 168, 13, PATREON_COL);
	text(66, 151, 0.4f, C_DIM, 0, "Like the app? Support me on Patreon:");
	text(66, 167, 0.5f, PATREON_COL, 0, PATREON_URL);
	text(200, 194, 0.38f, C_DIM2, C2D_AlignCenter, "Content from themezer.net" APP_EXTRA_CREDIT ". Unofficial, all items belong to their creators.");
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter, G_L G_R " GitHub / Patreon   " G_A " open in 3DS browser   " G_B " back");
}

static void draw_bottom_about(void)
{
	background(320, 240);
	button(B_AB_BACK, I_BACK, "Back", 0);
	// link chips
	rrect(B_AB_GH.x, B_AB_GH.y, B_AB_GH.w, B_AB_GH.h, 12, about_link == 0 ? C_GREEN : C_CARD2);
	icon(I_LINK, B_AB_GH.x + 16, B_AB_GH.y + 12, 10, C_TEXT);
	text(B_AB_GH.x + 28, B_AB_GH.y + 5, 0.46f, C_TEXT, 0, "GitHub");
	rrect(B_AB_PT.x, B_AB_PT.y, B_AB_PT.w, B_AB_PT.h, 12, about_link == 1 ? PATREON_COL : C_CARD2);
	icon(I_HEART, B_AB_PT.x + 16, B_AB_PT.y + 12, 10, C_TEXT);
	text(B_AB_PT.x + 28, B_AB_PT.y + 5, 0.46f, C_TEXT, 0, "Patreon");

	int l = about_link;
	if (about_qr_n[l] > 0) draw_qr(about_qr[l], about_qr_n[l], 10, 36, 3);
	u32 col = l ? PATREON_COL : C_GREEN_L;
	text(222, 40, 0.46f, C_TEXT, C2D_AlignCenter, l ? "Support me on Patreon" : "Source code & updates");
	text(222, 58, 0.4f, C_DIM, C2D_AlignCenter, "Scan with your phone or:");
	if (l) text(222, 86, 0.46f, col, C2D_AlignCenter, PATREON_URL);
	else {
		text(222, 80, 0.42f, col, C2D_AlignCenter, "github.com/ronokopl/");
		text(222, 96, 0.42f, col, C2D_AlignCenter, "ThemezerBrowser-3DS");
	}
	if (l) {
		rrect2(B_AB_WEB.x, B_AB_WEB.y, B_AB_WEB.w, B_AB_WEB.h, 12, C2D_Color32(255, 110, 100, 255), C2D_Color32(214, 50, 44, 255));
		icon(I_HEART, B_AB_WEB.x + 22, B_AB_WEB.y + 22, 16, C_TEXT);
		text_fit(B_AB_WEB.x + 38, B_AB_WEB.y + 13, 0.52f, C_TEXT, 0, B_AB_WEB.w - 44, "Open in 3DS browser");
	} else
		button(B_AB_WEB, I_LINK, "Open in 3DS browser", 1);
	text(160, 186, 0.4f, C_DIM, C2D_AlignCenter, "Made with devkitPro, citro2d, libcurl, jansson,");
	text(160, 200, 0.4f, C_DIM, C2D_AlignCenter, "libjpeg-turbo, libpng & Tremor.");
	char m[64];
	snprintf(m, sizeof m, "Picture cache: %.1f MB", cache_used() / 1048576.0f);
	text(160, 220, 0.38f, C_DIM2, C2D_AlignCenter, m);
}

// ================================================================ UPDATE
static Rect B_U_BACK = { 2, 2, 64, 24 };
static Rect B_U_MAIN = { 10, 150, 300, 40 }, B_U_ALT = { 10, 196, 300, 34 };

static void open_update(void)
{
	mode = M_UPDATE;
	sfx_play(S_OPEN);
	if (!update_busy() && g_up.state != UP_AVAILABLE && g_up.state != UP_DONE) update_check();
}

#define UP_NOTE_LINES 8
static int up_scroll, up_lines;

static void draw_top_update(void)
{
	background(400, 240);
	top_header("Update");
	icon(I_DOWNLOAD, 22, 44, 16, C_GREEN_L);
	text(36, 34, 0.75f, C_TEXT, 0, "App update");
	char m[160];
	snprintf(m, sizeof m, "This app: %s (%s)%s%s", APP_VERSION, g_up.is_cia ? "CIA" : "3dsx",
	         g_up.latest[0] ? "   -   Newest on GitHub: " : "", g_up.latest);
	text(14, 60, 0.46f, C_DIM, 0, m);
	if (g_up.notes[0] && (g_up.state == UP_AVAILABLE || g_up.state == UP_DOWNLOADING || g_up.state == UP_INSTALLING || g_up.state == UP_DONE)) {
		rrect(10, 80, 380, 130, 12, C_CARD);
		text(20, 85, 0.44f, C_GREEN_L, 0, "What's new");
		int total_l = text_wrap_ex(20, 102, 0.4f, C_TEXT, 356, UP_NOTE_LINES, up_scroll, g_up.notes);
		up_lines = total_l;
		if (up_scroll > total_l - UP_NOTE_LINES) up_scroll = total_l > UP_NOTE_LINES ? total_l - UP_NOTE_LINES : 0;
		if (total_l > UP_NOTE_LINES) {
			float vis = 100, th = vis * UP_NOTE_LINES / total_l, ty = 104 + vis * up_scroll / total_l;
			rrect(382, ty, 3, th, 1.5f, C_LINE);
			text(380, 85, 0.38f, C_DIM, C2D_AlignRight, G_DPAD " scroll");
		}
	} else {
		text_wrap(14, 86, 0.44f, C_DIM2, 372, 6,
		          "Updates come from the app's GitHub releases. The new version is downloaded and installed "
		          "right here, no FTP or FBI needed. Your settings, favorites and downloads stay as they are.");
	}
	draw_toast(214);
}

static void draw_bottom_update(void)
{
	background(320, 240);
	bool busy = update_busy();
	if (!(g_up.state == UP_INSTALLING)) button(B_U_BACK, I_BACK, "Back", 0);
	text(76, 5, 0.54f, C_TEXT, 0, "Update");
	int st = g_up.state;
	u32 col = st == UP_ERROR ? C_RED : st == UP_DONE || st == UP_LATEST ? C_GREEN_L : C_TEXT;
	if (busy && (st == UP_CHECKING || st == UP_DOWNLOADING || st == UP_INSTALLING)) spinner(160, 52, 12, C_GREEN);
	else icon(st == UP_ERROR ? I_X : st == UP_AVAILABLE ? I_DOWNLOAD : I_CHECK, 160, 52, 22, col);
	text_wrap(14, 74, 0.46f, col, 292, 3, g_up.msg[0] ? g_up.msg : "Checking...");
	if (st == UP_DOWNLOADING || st == UP_INSTALLING) {
		float f = g_up.total ? (float)g_up.now / g_up.total : 0;
		progress_bar(14, 118, 292, 10, f, C_GREEN, g_up.total == 0);
		char m[64];
		snprintf(m, sizeof m, "%.1f / %.1f MB", g_up.now / 1048576.0f, g_up.total / 1048576.0f);
		text(160, 132, 0.4f, C_DIM, C2D_AlignCenter, m);
		if (st == UP_DOWNLOADING) button(B_U_ALT, I_X, "Cancel", 0);
		else text(160, 200, 0.42f, C_AMBER, C2D_AlignCenter, "Don't turn off your 3DS");
	} else if (st == UP_AVAILABLE) {
		button(B_U_MAIN, I_DOWNLOAD, "Download & install", 1);
	} else if (st == UP_DONE) {
		button(B_U_MAIN, I_PLAY, g_up.is_cia ? "Restart the app now" : "Close the app now", 1);
		text(160, 204, 0.4f, C_DIM, C2D_AlignCenter, g_up.is_cia ? "The new version starts when this one closes." : "Start it again from the Homebrew Launcher.");
	} else if (!busy) {
		button(B_U_ALT, I_CHECK, "Check again", 0);
	}
}

// returns true when the app should close (restart into the new version)
static bool update_input(u32 down, touchPosition tp)
{
	bool t = down & KEY_TOUCH;
	int st = g_up.state;
	u32 rp = hidKeysDownRepeat();
	if (rp & KEY_DOWN) { if (up_scroll < up_lines - UP_NOTE_LINES) up_scroll++; }
	if ((rp & KEY_UP) && up_scroll > 0) up_scroll--;
	if (st == UP_INSTALLING) return false;
	if ((down & KEY_B) || (t && hit(B_U_BACK, tp))) {
		if (st == UP_DOWNLOADING) update_cancel();
		mode = M_MENU; sfx_play(S_BACK);
		return false;
	}
	if (st == UP_DOWNLOADING && ((down & KEY_A) || (t && hit(B_U_ALT, tp)))) { update_cancel(); sfx_play(S_BACK); }
	else if (st == UP_AVAILABLE && ((down & KEY_A) || (t && hit(B_U_MAIN, tp)))) { update_install(); sfx_play(S_SELECT); }
	else if (st == UP_DONE && ((down & KEY_A) || (t && hit(B_U_MAIN, tp)))) { sfx_play(S_SELECT); update_relaunch_on_exit(); return true; }
	else if (!update_busy() && (st == UP_ERROR || st == UP_LATEST) && ((down & KEY_A) || (t && hit(B_U_ALT, tp)))) { update_check(); sfx_play(S_SELECT); }
	return false;
}

// ================================================================ LISTS (favorites / history)
static List *cur_list;
static int lsel, lscroll;
static float del_armed = -10;
static int del_idx = -1;
#define L_TOP 30
#define L_H 34
#define L_VIS 5
static Rect B_L_BACK = { 2, 2, 64, 24 };
static Rect B_L_OPEN = { 10, 206, 146, 30 }, B_L_DEL = { 164, 206, 146, 30 };

void open_list(List *l)
{
	cur_list = l;
	lsel = lscroll = 0;
	del_idx = -1;
	mode = M_LIST;
	sfx_play(S_OPEN);
}

static void list_delete(int i)
{
	if (!cur_list || i < 0 || i >= cur_list->n) return;
	if (cur_list == &g_hist) {
		if (del_idx != i || g_time - del_armed > 3) {
			del_idx = i; del_armed = g_time;
			toast("Press again to delete the file(s) from the SD card", C_AMBER);
			sfx_play(S_TOGGLE);
			return;
		}
		char path[256];
		snprintf(path, sizeof path, "%s", cur_list->e[i].path);
		if (path[0]) rm_tree(path);
		toast("Deleted from the SD card", C_DIM);
	} else {
		toast("Removed from favorites", C_DIM);
	}
	del_idx = -1;
	list_remove(cur_list, i);
	list_save(cur_list);
	if (lsel >= cur_list->n && lsel) lsel--;
	sfx_play(S_BACK);
}

static void draw_top_list(void)
{
	background(400, 240);
	bool hist = cur_list == &g_hist;
	top_header(hist ? "Downloaded" : "Favorites");
	if (!cur_list->n) {
		icon(hist ? I_DOWNLOAD : I_HEART, 200, 100, 30, C_DIM2);
		text(200, 124, 0.6f, C_TEXT, C2D_AlignCenter, hist ? "Nothing downloaded yet" : "No favorites yet");
		text(200, 146, 0.45f, C_DIM, C2D_AlignCenter, hist ? "Downloads show up here once they finish." : "Press " G_X " on any item to favorite it.");
	} else {
		Entry *e = &cur_list->e[lsel];
		Item it;
		memset(&it, 0, sizeof it);
		it.kind = e->kind;
		snprintf(it.hex, sizeof it.hex, "%s", e->hex);
		snprintf(it.name, sizeof it.name, "%s", e->name);
		snprintf(it.creator, sizeof it.creator, "%s", e->creator);
		snprintf(it.thumb, sizeof it.thumb, "%s", e->thumb);
		draw_item_info(&it, false);
		char m[300];
		float x = 8 + PV_W + 12;
		if (e->time) {
			time_t t = (time_t)e->time;
			struct tm *tm = localtime(&t);
			char d[40];
			strftime(d, sizeof d, "%Y-%m-%d %H:%M", tm);
			snprintf(m, sizeof m, "%s %s", hist ? "Downloaded" : "Added", d);
			text(x, 150, 0.42f, C_DIM, 0, m);
		}
		if (hist && e->path[0]) {
			snprintf(m, sizeof m, "%s", e->path + 5);
			text_wrap(x, 166, 0.4f, C_DIM2, 400 - x - 8, 3, m);
		}
	}
	rect(0, 214, 400, 26, rgba(P_BG, 0xe0));
	text(200, 219, 0.42f, C_DIM, C2D_AlignCenter,
	     hist ? G_A " details   " G_X " delete from SD   " G_B " back" : G_A " details   " G_X " remove   " G_B " back");
	draw_toast(190);
}

static void draw_bottom_list(void)
{
	background(320, 240);
	bool hist = cur_list == &g_hist;
	button(B_L_BACK, I_BACK, "Back", 0);
	char m[64];
	snprintf(m, sizeof m, "%s (%d)", hist ? "Downloaded" : "Favorites", cur_list->n);
	text(76, 5, 0.54f, C_TEXT, 0, m);
	if (lsel < lscroll) lscroll = lsel;
	if (lsel >= lscroll + L_VIS) lscroll = lsel - L_VIS + 1;
	for (int i = lscroll; i < cur_list->n && i < lscroll + L_VIS; i++) {
		Entry *e = &cur_list->e[i];
		float y = L_TOP + (i - lscroll) * L_H;
		bool s = i == lsel;
		rrect(4, y, 312, L_H - 4, 10, s ? rgba(P_ACC_DARK, 255) : C_CARD);
		rrect(4, y, 4, L_H - 4, 2, kind_col(e->kind));
		text_fit(14, y + 2, 0.47f, C_TEXT, 0, 290, e->name);
		snprintf(m, sizeof m, "%s%s%s", KIND_ONE[e->kind], e->creator[0] ? "  -  by " : "", e->creator);
		text_fit(14, y + 16, 0.4f, C_DIM, 0, 290, m);
	}
	bool any = cur_list->n > 0;
	button(B_L_OPEN, I_PLAY, "Details", any ? 0 : 3);
	bool armed = del_idx == lsel && g_time - del_armed < 3;
	button(B_L_DEL, hist ? I_TRASH : I_X, hist ? (armed ? "Sure? Tap again" : "Delete") : "Remove", any ? 4 : 3);
}

// ================================================================ ACCOUNT (pairing)
static Rect B_A_BACK = { 2, 2, 64, 24 };
static Rect B_A_TYPE = { 10, 176, 300, 30 }, B_A_OUT = { 10, 170, 300, 30 };
static char my_ip[32], pair_url[64];
static bool pair_ok;
static uint8_t pair_qr[QR_MAX * QR_MAX];
static int pair_qr_n;

void open_account(void)
{
	mode = M_ACCOUNT;
	net_local_ip(my_ip, sizeof my_ip);
	snprintf(pair_url, sizeof pair_url, "http://%s:%d", my_ip, PAIR_PORT);
	pair_qr_n = strcmp(my_ip, "0.0.0.0") ? qr_encode(pair_url, pair_qr) : 0;
	pair_ok = logged_in ? false : pair_start();
	sfx_play(S_OPEN);
}

static void close_account(void)
{
	pair_stop();
	mode = M_MENU;
	sfx_play(S_BACK);
}

static void draw_top_account(void)
{
	background(400, 240);
	top_header("Account");
	icon(I_USER, 22, 44, 16, C_GREEN_L);
	text(36, 34, 0.75f, C_TEXT, 0, logged_in ? "Logged in" : "Log in with your phone or PC");
	if (logged_in) {
		char m[96];
		snprintf(m, sizeof m, "Hi, %s!", g_set.user);
		text(14, 66, 0.6f, C_GREEN_L, 0, m);
		snprintf(m, sizeof m, "Adult content setting on your account: %s", g_set.nsfw_mode[0] ? g_set.nsfw_mode : "?");
		text(14, 92, 0.46f, C_TEXT, 0, m);
		text_wrap(14, 112, 0.44f, C_DIM, 372, 4,
		          "NSFW items now show up in every tab. Use Filter > Adult content to hide them or show only them. "
		          "If none appear, set Adult content to Shown in your account settings on themezer.net.");
	} else {
		text_wrap(14, 58, 0.44f, C_DIM, 372, 2,
		          "Themezer's login has a captcha the 3DS can't solve, so you log in once on your phone or PC "
		          "and send the login to your 3DS.");
		rrect(14, 92, 372, 58, 12, C_CARD);
		text(26, 97, 0.44f, C_DIM, 0, "Scan the QR code below, or open on the same Wi-Fi:");
		text(200, 114, 0.85f, C_GREEN_L, C2D_AlignCenter, pair_url);
		text_wrap(14, 156, 0.4f, C_DIM2, 372, 4,
		          "This is your own 3DS's address on your home network, so it's different for everyone. "
		          "Type it with http:// (not https). If the page won't open: check both devices are on the same Wi-Fi "
		          "(not mobile data or a guest network), and keep this screen open.");
	}
	draw_toast(214);
}

static void draw_bottom_account(void)
{
	background(320, 240);
	button(B_A_BACK, I_BACK, "Back", 0);
	text(76, 5, 0.56f, C_TEXT, 0, "Account");
	if (logged_in) {
		icon(I_USER, 160, 70, 34, C_GREEN_L);
		text(160, 96, 0.65f, C_TEXT, C2D_AlignCenter, g_set.user);
		text(160, 120, 0.45f, C_DIM, C2D_AlignCenter, "Session saved on this 3DS");
		button(B_A_OUT, I_EXIT, "Log out", 4);
	} else {
		if (pair_qr_n > 0) draw_qr(pair_qr, pair_qr_n, 8, 32, 4);
		float cx = pair_qr_n > 0 ? 8 + (pair_qr_n + 8) * 4 + (320 - 8 - (pair_qr_n + 8) * 4) / 2 : 160;
		float mw = pair_qr_n > 0 ? 320 - 16 - (pair_qr_n + 8) * 4 : 300;
		if (pair_ok) {
			spinner(cx, 60, 14, C_GREEN);
			text_fit(cx, 82, 0.48f, C_TEXT, C2D_AlignCenter, mw, g_pair_cookie[0] ? "Checking..." : "Waiting for your");
			text_fit(cx, 100, 0.48f, C_TEXT, C2D_AlignCenter, mw, g_pair_cookie[0] ? "" : "phone or PC");
			text_fit(cx, 128, 0.4f, C_DIM, C2D_AlignCenter, mw, "Keep this screen open");
		} else {
			icon(I_X, cx, 60, 24, C_RED);
			text_fit(cx, 82, 0.46f, C_TEXT, C2D_AlignCenter, mw, "Pairing server");
			text_fit(cx, 100, 0.46f, C_TEXT, C2D_AlignCenter, mw, "didn't start");
			text_fit(cx, 128, 0.4f, C_DIM, C2D_AlignCenter, mw, "Is Wi-Fi on?");
		}
		button(B_A_TYPE, -1, "Type the cookie on the 3DS instead", 0);
		text(160, 214, 0.38f, C_DIM2, C2D_AlignCenter, "connect.sid value from themezer.net");
	}
}

// ================================================================ self-test (only when APP_DIR/autotest exists)
static void at_log(const char *fmt, const char *a)
{
	FILE *f = fopen(APP_DIR "/autotest_log.txt", "a");
	if (!f) return;
	fprintf(f, fmt, a);
	fputc('\n', f);
	fclose(f);
}

static void at_dump(const char *name)
{
	static const gfxScreen_t scr[2] = { GFX_TOP, GFX_BOTTOM };
	static const char *suffix[2] = { "top", "bottom" };
	for (int i = 0; i < 2; i++) {
		u16 w, h;
		u8 *fb = gfxGetFramebuffer(scr[i], GFX_LEFT, &w, &h);
		GSPGPU_InvalidateDataCache(fb, (u32)w * h * 3);
		char path[128];
		snprintf(path, sizeof path, APP_DIR "/shot_%s_%s.raw", name, suffix[i]);
		FILE *f = fopen(path, "wb");
		if (!f) continue;
		fwrite(&w, 2, 1, f);
		fwrite(&h, 2, 1, f);
		fwrite(fb, 1, (size_t)w * h * 3, f);
		fclose(f);
	}
	at_log("dumped %s", name);
}

// ================================================================ main
int main(int argc, char **argv)
{
	gfxInitDefault();
	romfsInit();
	osSetSpeedupEnable(true);
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2);
	C2D_Init(16384);
	C2D_Prepare();
	C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
	C3D_RenderTarget *bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
	ui_init();

	store_init();
	ui_set_theme(g_set.ui_theme);
	bool snd = sfx_init();
	sfx_set_variant(g_set.sound_variant);
	sfx_set_enabled(g_set.sound_on);
	for (int k = 0; k < K_COUNT; k++) { filters_reset(&filt[k]); filt[k].nsfw = 1; }

	LightLock_Init(&L);
	LightLock_Init(&plz_lk);
	LightEvent_Init(&wake, RESET_ONESHOT);
	bool net_ok = net_init(&quitting);
	conn = net_conn_new();
	conn2 = net_conn_new();
	LightEvent_Init(&wake2, RESET_ONESHOT);
	cache_init(12u << 20);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	Thread th = threadCreate(worker, NULL, 128 * 1024, prio + 1, 1, false);
	if (!th) th = threadCreate(worker, NULL, 128 * 1024, prio + 1, -2, false);
	Thread th2 = threadCreate(worker2, NULL, 128 * 1024, prio + 1, -2, false);
	dl_start();
	update_init(argc > 0 ? argv[0] : NULL);

	autotest = access(APP_DIR "/autotest", F_OK) == 0;
	if (autotest) {
		gfxSetDoubleBuffering(GFX_TOP, false);
		gfxSetDoubleBuffering(GFX_BOTTOM, false);
		remove(APP_DIR "/autotest_log.txt");
		at_log("autotest start net=%s", net_ok ? "ok" : "FAIL");
		at_log("sound=%s", snd ? "ok" : "no dsp");
	}

	if (g_set.cookie[0]) {
		logged_in = true; // optimistic; the check below confirms it
		set_worker_cookie();
		request_me(g_set.cookie);
	}
	if (net_ok) request_search();
	if (net_ok && !autotest) update_check(); // quiet check; the menu shows "New version!"
	else snprintf(ui_err, sizeof ui_err, "Network init failed - is Wi-Fi on?");
	tab_x = B_TAB[kind].x;

	hidSetRepeatParameters(16, 5);
	int at_step = 0, at_frames = 0;
	bool quit = false;
	u64 t_start = osGetTime();
	int prev_sel = -1;
	touchPosition last_tp = { 0 };

	while (!quit && aptMainLoop()) {
		g_time = (osGetTime() - t_start) / 1000.0f;
		hidScanInput();
		u32 down = hidKeysDown(), rep = hidKeysDownRepeat(), held = hidKeysHeld();
		touchPosition tp;
		hidTouchRead(&tp);
		if (held & KEY_TOUCH) last_tp = tp;
		(void)last_tp;
		bool want_search = false, want_cookie = false;

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

		// ---------------- self-test script
		if (autotest) {
			at_frames++;
			bool thumbs_done = !loading;
			for (int i = 0; i < nitems; i++) if (items[i].tstate != T_SHOWN && items[i].tstate != T_FAIL) thumbs_done = false;
			bool settled = thumbs_done && !pv_loading;
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_pair", F_OK) == 0) at_step = 100;
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_update", F_OK) == 0) at_step = 200;
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_shots", F_OK) == 0) at_step = 300;
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_history", F_OK) == 0) at_step = 310;
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_ui", F_OK) == 0) at_step = 320;
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_pick", F_OK) == 0) at_step = 330;
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_notes", F_OK) == 0) at_step = 340;
#ifdef PLAZA
			if (at_step == 0 && at_frames == 1 && access(APP_DIR "/autotest_plaza", F_OK) == 0) { switch_source(); at_step = 18; at_frames = 0; }
#endif
			switch (at_step) {
			case 300: // README screenshot: most-downloaded splash screens
				if (at_frames == 2) { mode = M_BROWSE; kind = K_SPLASH; filters_reset(&filt[kind]); filt[kind].nsfw = 1; filt[kind].sort = SORT_DOWNLOADS; new_search(); }
				if (at_frames == 60 * 6 && nitems > 3) sel = 3;
				if (at_frames > 60 * 8 && settled && pv_tex.ok && !strcmp(pv_shown, pv_want)) { at_dump("splashes"); at_log("done%s", ""); quit = true; }
				if (at_frames > 60 * 90) { at_dump("splashes"); at_log("done%s", ""); quit = true; }
				break;
			case 310: // README screenshot: history filled with popular themes, a splash and a badge set
			case 311: case 312: case 313: {
				static const int kinds[3] = { K_SPLASH, K_BADGE, K_THEME };
				if (at_frames == 2) { mode = M_BROWSE; kind = kinds[at_step - 310 < 3 ? at_step - 310 : 2]; filters_reset(&filt[kind]); filt[kind].nsfw = 1; filt[kind].sort = SORT_DOWNLOADS; new_search(); }
				if (at_step < 313 && at_frames > 60 * 5 && !loading && nitems) {
					int n = at_step == 312 ? 5 : 1;
					for (int i = 0; i < n && i < nitems; i++) enqueue(&items[at_step == 310 ? 3 : i]);
					at_step++; at_frames = 0;
				}
				if (at_step == 313 && at_frames > 60 * 3 && dl_pending() == 0) { open_list(&g_hist); lsel = 0; at_step = 314; at_frames = 0; }
				if (at_frames > 60 * 120) { at_log("history timeout%s", ""); at_log("done%s", ""); quit = true; }
				break;
			}
			case 314:
				if (at_frames > 60 * 3 && pv_tex.ok && !strcmp(pv_shown, pv_want)) { at_dump("history"); at_log("done%s", ""); quit = true; }
				if (at_frames > 60 * 30) { at_dump("history"); at_log("done%s", ""); quit = true; }
				break;
			case 320: // menu + About screenshots
				if (at_frames == 2) { mode = M_MENU; msel = 0; }
				if (at_frames == 60 * 4) at_dump("menu");
				if (at_frames == 60 * 4 + 5) open_about_link(1);
				if (at_frames == 60 * 5) { at_dump("about_patreon"); about_link = 0; }
				if (at_frames == 60 * 5 + 20) { at_dump("about_github"); at_log("done%s", ""); quit = true; }
				break;
			case 330: // filter pickers: tags (pick two), extras, color, then the filtered results
				if (at_frames == 2) { mode = M_BROWSE; kind = K_THEME; filters_reset(&filt[kind]); filt[kind].nsfw = 1; new_search(); }
				if (at_frames == 60 * 3) { open_filter(); fsel = 4; }
				if (at_frames == 60 * 3 + 10) at_dump("pk_filter");
				if (at_frames == 60 * 3 + 12) row_activate(R_TAG);
				if (at_frames == 60 * 8) { at_dump("pk_tags"); at_log("tags loaded: %s", pk_err); pk_activate(3); }
				if (at_frames == 60 * 8 + 2) { for (int i = 0; i < pk_n; i++) if (pk[i].type == PO_TAG) { pk_activate(i); break; } }
				if (at_frames == 60 * 12) { pk_sel = 6; at_dump("pk_tags2"); close_pick(); }
				if (at_frames == 60 * 12 + 5) { fsel = 8; row_activate(R_FEAT); pk_activate(0); pk_activate(4); pk_activate(4); }
				if (at_frames == 60 * 13) { at_dump("pk_feat"); close_pick(); row_activate(R_COLOR); }
				if (at_frames == 60 * 14) { at_dump("pk_color"); pk_activate(6); }
				if (at_frames == 60 * 14 + 5) { at_dump("pk_filter2"); filt[kind].color = 0; close_filter(); }
				if (at_frames == 60 * 22) { char m[160]; snprintf(m, sizeof m, "%d results, %d tags", total, filt[kind].ntags); at_log("filtered: %s", m); at_dump("pk_results"); }
				if (at_frames == 60 * 22 + 5) { mode = M_MENU; msel = 0; }
				if (at_frames == 60 * 23) { at_dump("pk_menu"); g_up.state = UP_AVAILABLE; }
				if (at_frames == 60 * 23 + 20) { at_dump("pk_menu_avail"); at_log("done%s", ""); quit = true; }
				break;
			case 340: // release notes on the update screen (needs a build that reports an older version)
				if (at_frames == 2) open_update();
				if (at_frames == 60 * 8) { at_log("update: %s", g_up.msg); at_log("notes: %s", g_up.notes); at_dump("notes"); }
				if (at_frames == 60 * 8 + 2) up_scroll = 99;
				if (at_frames == 60 * 8 + 10) { at_dump("notes_end"); at_log("done%s", ""); quit = true; }
				break;
			case 200: // updater: GitHub check, then install a .cia from the SD card
				if (at_frames == 2) open_update();
				if (at_frames > 30 && !update_busy() && at_t0 == 0) {
					at_log("update check: %s", g_up.msg); at_dump("update"); at_t0 = 1;
					update_install_file(APP_DIR "/test.cia");
				}
				if (at_t0 == 1 && at_frames > 60 && !update_busy() && g_up.state != UP_CHECKING) {
					at_log("update install: %s", g_up.msg); at_dump("update_done"); at_log("done%s", ""); quit = true;
				}
				if (at_frames > 60 * 120) { at_log("update timeout: %s", g_up.msg); at_log("done%s", ""); quit = true; }
				break;
			case 100: // pairing test: keep the account screen open; a host script talks to port 8080
				if (at_frames == 2) { open_account(); at_log("pair url %s", pair_url); at_log("pair server %s", pair_ok ? "up" : "FAILED"); }
				if (at_frames == 120) { at_dump("account"); open_about(); }
				if (at_frames == 150) { at_dump("about"); open_account(); }
				if (at_frames > 60 * 90) { at_log("done%s", ""); quit = true; }
				break;
			case 0: if ((settled && at_frames > 30) || at_frames > 60 * 60) { at_dump("browse"); sel = 5; at_step++; at_frames = 0; } break;
			case 1: if ((!pv_loading && at_frames > 40) || at_frames > 60 * 20) { at_dump("browse_sel"); open_filter(); filt[kind].feat[F_BGM] = TRI_YES; fsel = 2; at_step++; at_frames = 0; } break;
			case 2: if (at_frames > 10) { at_dump("filter"); close_filter(); at_step++; at_frames = 0; } break;
			case 3: if ((settled && at_frames > 30) || at_frames > 60 * 40) { at_dump("filtered"); if (nitems) { open_detail_item(&items[0], M_BROWSE); toggle_bgm(&det); } at_step++; at_frames = 0; } break;
			case 4: if ((bgm_state == 2 && at_frames > 90) || at_frames > 60 * 30) { at_log("bgm_state=%s", bgm_state == 2 ? "playing" : "not playing"); at_dump("detail"); if (det.sfx) { open_sfx(); at_step = 40; at_frames = 0; break; } enqueue(&det); if (nitems > 1) enqueue(&items[1]); if (nitems > 2) enqueue(&items[2]); mode = M_QUEUE; at_step++; at_frames = 0; } break;
			case 40: if ((sfx_state >= 2 && at_frames > 20) || at_frames > 60 * 30) { sfx_sel = 1; play_theme_sfx(1); at_dump("sfx"); mode = M_DETAIL; enqueue(&det); if (nitems > 1) enqueue(&items[1]); if (nitems > 2) enqueue(&items[2]); mode = M_QUEUE; at_step = 5; at_frames = 0; } break;
			case 5: if (at_frames > 60 * 3) { at_dump("queue_mid"); at_step++; at_frames = 0; } break;
			case 6: if (dl_pending() == 0 || at_frames > 60 * 120) { at_dump("queue_done"); mode = M_DETAIL; open_full(); at_step++; at_frames = 0; } break;
			case 7: if ((!full_loading && at_frames > 30) || at_frames > 60 * 30) { at_dump("full"); stop_bgm(); mode = M_BROWSE; kind = K_BADGE; new_search(); at_step++; at_frames = 0; } break;
			case 8: if ((settled && at_frames > 30) || at_frames > 60 * 40) { at_dump("badges"); if (nitems) enqueue(&items[0]); kind = K_SPLASH; new_search(); at_step++; at_frames = 0; } break;
			case 9: if ((settled && at_frames > 30 && dl_pending() == 0) || at_frames > 60 * 60) { at_dump("splashes"); if (nitems) enqueue(&items[0]); at_step++; at_frames = 0; } break;
			case 10: if ((dl_pending() == 0 && at_frames > 30) || at_frames > 60 * 60) { mode = M_MENU; at_step++; at_frames = 0; } break;
			case 11: if (at_frames > 10) { at_dump("menu"); open_list(&g_hist); at_step++; at_frames = 0; } break;
			case 12: if (at_frames > 60) { at_dump("history"); open_account(); at_step++; at_frames = 0; } break;
			case 13: if (at_frames > 20) { at_dump("account"); pair_stop(); mode = M_MENU; msel = MI_THEME; ui_set_theme(2); at_step++; at_frames = 0; } break;
			case 14: if (at_frames > 10) { at_dump("menu_theme"); ui_set_theme(g_set.ui_theme); open_about(); at_step++; at_frames = 0; } break;
			case 15: if (at_frames > 10) { at_dump("about"); open_badges(); badges_start_install(); at_step++; at_frames = 0; } break;
			case 16: if ((!badges_busy() && at_frames > 30) || at_frames > 60 * 120) { at_log("badges: %s", g_badge.msg); at_dump("badges"); at_step++; at_frames = 0; } break;
			case 17: { // browse speed check: next page should come from the prefetch cache
				if (at_frames == 1) { mode = M_BROWSE; kind = K_THEME; filters_reset(&filt[kind]); filt[kind].nsfw = 1; new_search(); }
				if (at_frames == 60 * 20) { page[kind]++; request_search(); at_t0 = g_time; }
				if (at_frames > 60 * 20 && !loading && at_t0 > 0) {
					bool thumbs = true;
					for (int i = 0; i < nitems; i++) if (items[i].tstate != T_SHOWN && items[i].tstate != T_FAIL) thumbs = false;
					if (thumbs) {
						char m[96]; snprintf(m, sizeof m, "page 2 with thumbnails in %.2fs (cache %.1f MB)", g_time - at_t0, cache_used() / 1048576.0f); at_log("%s", m); at_dump("page2");
#ifdef PLAZA
						switch_source(); at_step = 18; at_frames = 0; at_t0 = 0;
#else
						at_log("done%s", ""); quit = true;
#endif
					}
				}
				if (at_frames > 60 * 60 && at_step == 17) { at_log("page2 timeout%s", ""); at_log("done%s", ""); quit = true; }
				break;
			}
#ifdef PLAZA
			case 18: {   // Theme Plaza grid: results + thumbnails + names
				bool ok = !loading && nitems > 0;
				for (int i = 0; i < nitems; i++) if ((items[i].tstate != T_SHOWN && items[i].tstate != T_FAIL) || items[i].mstate < 2) ok = false;
				if (ok || at_frames > 60 * 60) {
					char m[200]; snprintf(m, sizeof m, "plaza n=%d pages=%d err=%s first=%s by %s", nitems, pages, ui_err, nitems ? items[0].name : "-", nitems ? items[0].creator : "-");
					at_log("%s", m); sel = 1; at_dump("plaza"); at_step++; at_frames = 0;
				}
				break;
			}
			case 19: if (at_frames == 30 && nitems > 1) open_detail_item(&items[1], M_BROWSE);
				if (at_frames > 30 && ((!det_loading && !pv_loading && at_frames > 90) || at_frames > 60 * 30)) { at_log("plaza detail %s", det.name); at_dump("plaza_detail"); open_full(); at_step++; at_frames = 0; }
				break;
			case 20: if ((!full_loading && at_frames > 30) || at_frames > 60 * 30) { at_dump("plaza_full"); mode = M_DETAIL; toggle_bgm(&det); at_step++; at_frames = 0; } break;
			case 21: if ((bgm_state != 1 && at_frames > 30) || at_frames > 60 * 30) { at_log("plaza bgm %s", bgm_state == 2 ? "playing" : "none"); stop_bgm(); enqueue(&det); at_step++; at_frames = 0; } break;
			case 22: if ((dl_pending() == 0 && at_frames > 30) || at_frames > 60 * 90) { char p[256]; dl_target_path(det.kind, det.name, det.hex, p, sizeof p); at_log("plaza saved %s", access(p, F_OK) == 0 ? p : "MISSING"); at_log("done%s", ""); quit = true; } break;
#endif
			}
		}

		// ---------------- input
		if (mode == M_UPDATE && g_up.state == UP_INSTALLING) down &= ~(KEY_START | KEY_SELECT);
		{
			static bool told;
			if (!told && g_up.state == UP_AVAILABLE && mode != M_UPDATE) {
				char m[96];
				snprintf(m, sizeof m, "Version %s is out! START > Updates", g_up.latest);
				toast(m, C_GREEN);
				told = true;
			}
		}
		if (down & KEY_START) {
			if (mode == M_MENU) quit = true;
			else if (mode != M_ACCOUNT && !(mode == M_BADGES && badges_busy())) { menu_from = mode == M_FULL ? M_DETAIL : mode; mode = M_MENU; sfx_play(S_OPEN); }
		}
		if ((down & KEY_SELECT) && mode != M_QUEUE && mode != M_ACCOUNT) { mode = M_QUEUE; sfx_play(S_OPEN); down &= ~KEY_SELECT; }

		switch (mode) {
		case M_BROWSE: {
			int old = sel;
			if (nitems) {
				if ((rep & KEY_RIGHT) && sel + 1 < nitems) sel++;
				if ((rep & KEY_LEFT) && sel > 0) sel--;
				if ((rep & KEY_DOWN) && sel + COLS < nitems) sel += COLS;
				if ((rep & KEY_UP) && sel - COLS >= 0) sel -= COLS;
				if (down & KEY_A) open_detail_item(&items[sel], M_BROWSE);
				if (down & KEY_X) toggle_fav(&items[sel]);
			} else if ((down & KEY_A) && ui_err[0]) request_search();
			if (sel != old) sfx_play(S_MOVE);
			int nk = kind;
			if (down & KEY_ZL) nk = (kind + K_COUNT - 1) % K_COUNT;
			if (down & KEY_ZR) nk = (kind + 1) % K_COUNT;
			if ((down & KEY_L) && page[kind] > 1) { page[kind]--; sel = 0; grid_slide = -60; sfx_play(S_PAGE); request_search(); }
			if ((down & KEY_R) && page[kind] < pages) { page[kind]++; sel = 0; grid_slide = 60; sfx_play(S_PAGE); request_search(); }
			if (down & KEY_Y) want_search = true;
			if (down & KEY_B) open_filter();
			if (down & KEY_TOUCH) {
				for (int k = 0; k < K_COUNT; k++) if (hit(B_TAB[k], tp)) nk = k;
#ifdef PLAZA
				if (hit(B_SRC, tp)) switch_source();
				else
#endif
				if (hit(B_MENU, tp)) { menu_from = M_BROWSE; mode = M_MENU; sfx_play(S_OPEN); }
				else if (hit(B_SEARCH, tp)) want_search = true;
				else if (hit(B_FILTER, tp)) open_filter();
				else if (hit(B_PREV, tp) && page[kind] > 1) { page[kind]--; sel = 0; grid_slide = -60; sfx_play(S_PAGE); request_search(); }
				else if (hit(B_NEXT, tp) && page[kind] < pages) { page[kind]++; sel = 0; grid_slide = 60; sfx_play(S_PAGE); request_search(); }
				else if (hit(B_QUEUE, tp)) { mode = M_QUEUE; sfx_play(S_OPEN); }
				else if (tp.py >= GRID_Y && tp.py < GRID_Y + ROWS * CELL_H) {
					int i = (tp.py - GRID_Y) / CELL_H * COLS + tp.px / CELL_W;
					if (i < nitems) {
						if (i == sel) open_detail_item(&items[i], M_BROWSE);
						else { sel = i; sfx_play(S_MOVE); }
					}
				}
			}
			if (nk != kind) {
				kind = nk;
				sfx_play(S_TAB);
				sel = 0;
				request_search();
			}
			break;
		}
		case M_DETAIL: {
			bool ready = !det_loading && det.dl[0];
			if (down & KEY_B) { mode = detail_from; sfx_play(S_BACK); if (bgm_state) stop_bgm(); }
			if (mode != M_DETAIL && sfx_state) { tsfx_clear(); sfx_state = 0; sfx_hex[0] = 0; }
			else {
				if ((down & KEY_A) && ready) {
					int st = dl_state_of(det.kind, det.hex, NULL);
					if (st < 0 || st >= Q_DONE) enqueue(&det); else { mode = M_QUEUE; sfx_play(S_OPEN); }
				}
				if ((down & KEY_X) && det.hex[0] && ready) toggle_fav(&det);
				if ((down & KEY_Y) && det.kind == K_THEME && ready) toggle_bgm(&det);
				if ((down & KEY_R) && ready) open_full();
				if ((down & KEY_L) && ready && det.kind == K_THEME && det.sfx) open_sfx();
				if (down & KEY_TOUCH) {
					if (hit(B_D_BACK, tp)) { mode = detail_from; sfx_play(S_BACK); if (bgm_state) stop_bgm(); }
					else if (hit(B_D_DL, tp) && ready) {
						int st = dl_state_of(det.kind, det.hex, NULL);
						if (st < 0 || st >= Q_DONE) enqueue(&det); else { mode = M_QUEUE; sfx_play(S_OPEN); }
					}
					else if (hit(B_D_FAV, tp) && ready) toggle_fav(&det);
					else if (hit(B_D_BGM, tp) && det.kind == K_THEME && ready) toggle_bgm(&det);
					else if (hit(B_D_FULL, tp) && ready) open_full();
					else if (hit(B_D_SFX, tp) && ready && det.kind == K_THEME && det.sfx) open_sfx();
				}
				// auto-play BGM once the details arrive
				static char auto_hex[12];
				if (g_set.autoplay_bgm && ready && det.bgm && strcmp(auto_hex, det.hex)) {
					snprintf(auto_hex, sizeof auto_hex, "%s", det.hex);
					if (!(bgm_state && !strcmp(bgm_hex, det.hex))) toggle_bgm(&det);
				}
			}
			break;
		}
		case M_SFX: {
			int n = sfx_state == 2 ? tsfx_count() : 0;
			int old = sfx_sel;
			if (n) {
				if ((rep & KEY_RIGHT) && sfx_sel + 1 < n) sfx_sel++;
				if ((rep & KEY_LEFT) && sfx_sel > 0) sfx_sel--;
				if ((rep & KEY_DOWN) && sfx_sel + 2 < n) sfx_sel += 2;
				if ((rep & KEY_UP) && sfx_sel >= 2) sfx_sel -= 2;
				if (sfx_sel != old) play_theme_sfx(0);           // moving plays the theme's cursor sound
				if (down & KEY_A) play_theme_sfx(sfx_sel);
				if (down & KEY_X) play_theme_sfx(2 < n ? 2 : n - 1);
				if (down & KEY_Y) play_theme_sfx(3 < n ? 3 : n - 1);
			}
			if ((down & KEY_B) || ((down & KEY_TOUCH) && hit(B_S_BACK, tp))) { mode = M_DETAIL; sfx_play(S_BACK); }
			else if (down & KEY_TOUCH) {
				for (int i = 0; i < n; i++) if (hit(sfx_tile(i), tp)) { sfx_sel = i; play_theme_sfx(i); }
			}
			break;
		}
		case M_FULL:
			if (down & (KEY_B | KEY_A | KEY_TOUCH)) { mode = M_DETAIL; sfx_play(S_BACK); }
			if ((down & KEY_Y) && det.kind == K_THEME) toggle_bgm(&det);
			if (down & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) full_hint = g_time;
			break;
		case M_FILTER: {
			int old = fsel;
			if ((rep & KEY_DOWN) && fsel + 1 < nfrows) fsel++;
			if ((rep & KEY_UP) && fsel > 0) fsel--;
			if (fsel != old) sfx_play(S_MOVE);
			if (down & KEY_A) row_activate(frows[fsel]);
			if (rep & (KEY_RIGHT | KEY_R)) row_change(frows[fsel], +1);
			if (rep & (KEY_LEFT | KEY_L)) row_change(frows[fsel], -1);
			if ((down & KEY_Y) && frows[fsel] == R_SEARCH) want_search = true;
			if (down & KEY_B) close_filter();
			if (down & KEY_TOUCH) {
				if (hit(B_F_DONE, tp)) close_filter();
				else if (tp.py >= FR_TOP && tp.py < FR_TOP + (FR_VIS + 1) * FR_H) {
					int i = fscroll + (tp.py - FR_TOP) / FR_H;
					if (i < nfrows) { fsel = i; row_activate(frows[i]); }
				}
			}
			break;
		}
		case M_PICK: pick_input(down, rep, held, tp); break;
		case M_QUEUE: {
			int n;
			dl_lock();
			DlItem *q = dl_items(&n);
			int qs = qsel < n ? qsel : -1;
			DlItem cur = qs >= 0 ? q[qs] : (DlItem){ 0 };
			dl_unlock();
			int old = qsel;
			if ((rep & KEY_DOWN) && qsel + 1 < n) qsel++;
			if ((rep & KEY_UP) && qsel > 0) qsel--;
			if (qsel != old) sfx_play(S_MOVE);
			bool do_cancel = (down & KEY_X) || ((down & KEY_TOUCH) && hit(B_Q_CANCEL, tp));
			bool do_open = (down & KEY_A) || ((down & KEY_TOUCH) && hit(B_Q_OPEN, tp));
			if (do_cancel && qs >= 0) { dl_cancel(qs); sfx_play(S_BACK); }
			if (do_open && qs >= 0) open_detail_id(cur.kind, cur.hex, cur.name, M_QUEUE);
			if ((down & KEY_Y) || ((down & KEY_TOUCH) && hit(B_Q_CLEAR, tp))) { dl_clear_finished(); sfx_play(S_TOGGLE); }
			if ((down & KEY_B) || ((down & KEY_TOUCH) && hit(B_Q_BACK, tp))) { mode = M_BROWSE; sfx_play(S_BACK); }
			if ((down & KEY_TOUCH) && tp.py >= Q_TOP && tp.py < Q_TOP + Q_VIS * Q_H) {
				int i = qscroll + (tp.py - Q_TOP) / Q_H;
				if (i < n) { qsel = i; sfx_play(S_MOVE); }
			}
			break;
		}
		case M_MENU: {
			int old = msel;
			if ((rep & KEY_DOWN) && msel + 1 < MI_COUNT) msel++;
			if ((rep & KEY_UP) && msel > 0) msel--;
			if (msel != old) sfx_play(S_MOVE);
			if (msel == MI_THEME && (rep & KEY_RIGHT)) set_theme(g_ui_theme + 1);
			if (msel == MI_THEME && (rep & KEY_LEFT)) set_theme(g_ui_theme - 1);
			if (down & KEY_A) menu_activate(msel, &quit);
			if (down & KEY_B) { mode = menu_from == M_MENU || menu_from == M_ACCOUNT || menu_from == M_LIST ? M_BROWSE : menu_from; sfx_play(S_BACK); }
			// touch: drag the list (or the scroll bar) to scroll, tap an item to open it
			static bool m_touch, m_drag, m_bar;
			static int m_y0, m_scroll0;
			const int maxs = MI_COUNT - MN_VIS > 0 ? MI_COUNT - MN_VIS : 0;
			if ((down & KEY_Y) || ((down & KEY_TOUCH) && hit(B_M_UPD, tp))) { sfx_play(S_SELECT); open_update(); break; }
			if ((down & KEY_TOUCH) && tp.py >= MN_TOP) {
				m_touch = true; m_drag = false; m_bar = tp.px >= 306;
				m_y0 = tp.py; m_scroll0 = mscroll;
			}
			if (m_touch && (held & KEY_TOUCH)) {
				int ns = mscroll;
				if (m_bar) {
					float f = (tp.py - MN_TOP) / (float)(MN_VIS * MN_H);
					ns = (int)(f * maxs + 0.5f);
					m_drag = true;
				} else {
					int dy = tp.py - m_y0;
					if (abs(dy) > 6) m_drag = true;
					if (m_drag) ns = m_scroll0 - (int)lroundf(dy / (float)MN_H);
				}
				if (ns < 0) ns = 0;
				if (ns > maxs) ns = maxs;
				if (ns != mscroll) {
					mscroll = ns;
					// keep the highlight on screen so the list doesn't jump back
					if (msel < mscroll) msel = mscroll;
					if (msel >= mscroll + MN_VIS) msel = mscroll + MN_VIS - 1;
					sfx_play(S_MOVE);
				}
			}
			if (m_touch && !(held & KEY_TOUCH)) {
				m_touch = false;
				if (!m_drag && !m_bar && m_y0 < MN_TOP + MN_VIS * MN_H) {
					int i = mscroll + (m_y0 - MN_TOP) / MN_H;
					if (i < MI_COUNT) { msel = i; menu_activate(msel, &quit); }
				}
			}
			break;
		}
		case M_BADGES: badges_input(down, tp); break;
		case M_UPDATE: if (update_input(down, tp)) quit = true; break;
		case M_ABOUT:
			if ((down & KEY_B) || ((down & KEY_TOUCH) && hit(B_AB_BACK, tp))) { mode = M_MENU; sfx_play(S_BACK); }
			else if ((down & KEY_A) || ((down & KEY_TOUCH) && hit(B_AB_WEB, tp))) {
				char u[128];
				snprintf(u, sizeof u, "https://%s", ABOUT_URL[about_link]);
				sfx_play(S_SELECT);
				open_in_browser(u);
			} else if ((down & (KEY_L | KEY_R | KEY_LEFT | KEY_RIGHT)) || ((down & KEY_TOUCH) && (hit(B_AB_GH, tp) || hit(B_AB_PT, tp)))) {
				int nl = (down & KEY_TOUCH) ? hit(B_AB_PT, tp) : !about_link;
				if (nl != about_link) { about_link = nl; sfx_play(S_MOVE); }
			}
			break;
		case M_LIST: {
			int old = lsel;
			if ((rep & KEY_DOWN) && lsel + 1 < cur_list->n) lsel++;
			if ((rep & KEY_UP) && lsel > 0) lsel--;
			if (lsel != old) sfx_play(S_MOVE);
			bool any = cur_list->n > 0;
			if (any && ((down & KEY_A) || ((down & KEY_TOUCH) && hit(B_L_OPEN, tp))))
				open_detail_id(cur_list->e[lsel].kind, cur_list->e[lsel].hex, cur_list->e[lsel].name, M_LIST);
			else if (any && ((down & KEY_X) || ((down & KEY_TOUCH) && hit(B_L_DEL, tp)))) list_delete(lsel);
			else if ((down & KEY_B) || ((down & KEY_TOUCH) && hit(B_L_BACK, tp))) { mode = M_MENU; sfx_play(S_BACK); }
			else if ((down & KEY_TOUCH) && tp.py >= L_TOP && tp.py < L_TOP + L_VIS * L_H) {
				int i = lscroll + (tp.py - L_TOP) / L_H;
				if (i < cur_list->n) {
					if (i == lsel) open_detail_id(cur_list->e[i].kind, cur_list->e[i].hex, cur_list->e[i].name, M_LIST);
					else { lsel = i; sfx_play(S_MOVE); }
				}
			}
			break;
		}
		case M_ACCOUNT: {
			if ((down & KEY_B) || ((down & KEY_TOUCH) && hit(B_A_BACK, tp))) close_account();
			else if (logged_in && (down & KEY_TOUCH) && hit(B_A_OUT, tp)) {
				logged_in = false;
				g_set.cookie[0] = g_set.user[0] = g_set.nsfw_mode[0] = 0;
				settings_save();
				set_worker_cookie();
				toast("Logged out", C_DIM);
				sfx_play(S_BACK);
				pair_ok = pair_start();
				new_search();
			} else if (!logged_in && ((down & KEY_Y) || ((down & KEY_TOUCH) && hit(B_A_TYPE, tp)))) want_cookie = true;
			static char got[2048];
			if (!logged_in && pair_poll(got, sizeof got)) {
				snprintf(g_pair_cookie, sizeof g_pair_cookie, "%s", got);
				request_me(got);
				sfx_play(S_SELECT);
				toast("Session received - checking...", C_DIM);
			}
			if (logged_in && pair_running()) {
				// keep answering the browser's status polls for a moment after success
				static char dummy[8];
				pair_poll(dummy, sizeof dummy);
			}
			break;
		}
		}

		// preview of the selected grid item (after the cursor rests briefly)
		if (mode == M_BROWSE && nitems && sel < nitems) {
			// restart the short rest timer whenever the wanted picture changes:
			// a new cursor position, but also a new page with the same cursor
			static char pv_last[sizeof pv_want];
			const char *u = items[sel].sd[0] ? items[sel].sd : items[sel].thumb;
			if (sel != prev_sel || strcmp(u, pv_last)) {
				prev_sel = sel; pv_idle = 0;
				snprintf(pv_last, sizeof pv_last, "%s", u);
			}
			if (++pv_idle == 2) request_preview(u);
		} else if ((mode == M_DETAIL || mode == M_SFX) && (det.sd[0] || det.thumb[0])) {
			request_preview(det.sd[0] ? det.sd : det.thumb);
		} else if (mode == M_LIST && cur_list->n) {
			request_preview(cur_list->e[lsel].thumb);
		}
		if (mode != M_BROWSE) prev_sel = -1;

		sync_with_worker();
		ui_begin_frame();
		C2D_TargetClear(top, C_BG);
		C2D_TargetClear(bot, C_BG);
		C2D_SceneBegin(top);
		switch (mode) {
		case M_DETAIL: draw_top_detail(); break;
		case M_FULL: draw_top_full(); break;
		case M_FILTER: draw_top_filter(); break;
		case M_PICK: draw_top_pick(); break;
		case M_QUEUE: draw_top_queue(); break;
		case M_MENU: draw_top_menu(); break;
		case M_LIST: draw_top_list(); break;
		case M_ACCOUNT: draw_top_account(); break;
		case M_SFX: draw_top_sfx(); break;
		case M_BADGES: draw_top_badges(); break;
		case M_ABOUT: draw_top_about(); break;
		case M_UPDATE: draw_top_update(); break;
		default: draw_top_browse(); break;
		}
		C2D_SceneBegin(bot);
		switch (mode) {
		case M_DETAIL: draw_bottom_detail(); break;
		case M_FULL: draw_bottom_full(); break;
		case M_FILTER: draw_bottom_filter(); break;
		case M_PICK: draw_bottom_pick(); break;
		case M_QUEUE: draw_bottom_queue(); break;
		case M_MENU: draw_bottom_menu(); break;
		case M_LIST: draw_bottom_list(); break;
		case M_ACCOUNT: draw_bottom_account(); break;
		case M_SFX: draw_bottom_sfx(); break;
		case M_BADGES: draw_bottom_badges(); break;
		case M_ABOUT: draw_bottom_about(); break;
		case M_UPDATE: draw_bottom_update(); break;
		default: draw_bottom_browse(); break;
		}
		C3D_FrameEnd(0);

		if (want_kb_search) { want_search = true; want_kb_search = false; }
		if (want_search) { if (mode == M_FILTER) { mode = M_BROWSE; keyboard_search(); } else keyboard_search(); }
		if (want_kb_tag) { want_kb_tag = false; keyboard_tag(); }
		if (want_cookie) keyboard_cookie();
	}

	quitting = true;
	pair_stop();
	update_exit();
	LightLock_Lock(&L);
	s_gen++; one_gen++; tg_gen++; pv_gen++; fl_gen++; bg_gen++; sx_gen++; view_gen++; pf_gen++;
	LightLock_Unlock(&L);
	kick();
	if (th) { threadJoin(th, U64_MAX); threadFree(th); }
	if (th2) { threadJoin(th2, U64_MAX); threadFree(th2); }
	net_conn_free(conn2);
	cache_exit();
	dl_stop();
	sfx_exit();
	net_conn_free(conn);
	net_exit();

	for (int i = 0; i < PER_PAGE; i++) gtex_free(&thumbs[i]);
	gtex_free(&pv_tex);
	gtex_free(&full_tex[0]);
	gtex_free(&full_tex[1]);
	api_free_items(items, nitems);
	api_free_items(s_items, s_n);
	img_free(&pv_px);
	free(bg_data);
	ui_exit();
	C2D_Fini();
	C3D_Fini();
	romfsExit();
	gfxExit();
	return 0;
}
