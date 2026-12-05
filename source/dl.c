// Download queue worker. Saves where Anemone3DS looks:
//   themes   -> sdmc:/Themes/<name> (Themezer-<id>).zip
//   splashes -> sdmc:/Splashes/<name> (Themezer-<id>).zip
//   badges   -> sdmc:/Badges/<name>/*.png   (one folder per set = one badge set, with _seticon.png)
#include "dl.h"
#include "api.h"
#include "net.h"
#include <dirent.h>
#include <minizip/unzip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define APP_DIR "sdmc:/3ds/ThemezerBrowser"
#define TMP_FILE APP_DIR "/download.tmp"

static LightLock L;
static LightEvent wake;
static volatile bool quit;
static Thread th;
static DlItem q[DL_MAX];
static int nq, next_id = 1;
static char cookie[2048];
// progress of the active download lives here (array entries can move while it runs)
static int active_id;
static volatile u32 a_now, a_total, a_speed;
static volatile bool a_cancel;

static int find_id(int id)
{
	for (int i = 0; i < nq; i++) if (q[i].id == id) return i;
	return -1;
}

void dl_lock(void) { LightLock_Lock(&L); }
void dl_unlock(void) { LightLock_Unlock(&L); }
DlItem *dl_items(int *count)
{
	int i = find_id(active_id);
	if (i >= 0 && q[i].state == Q_ACTIVE) { q[i].now = a_now; q[i].total = a_total; q[i].speed = a_speed; }
	*count = nq;
	return q;
}

void dl_set_cookie(const char *c)
{
	LightLock_Lock(&L);
	snprintf(cookie, sizeof cookie, "%s", c ? c : "");
	LightLock_Unlock(&L);
}

static void safe_name(char *dst, size_t cap, const char *src)
{
	size_t o = 0;
	for (; *src && o + 1 < cap && o < 60; src++) {
		unsigned char c = *src;
		if (c < 32 || strchr("<>:\"/\\|?*", c)) c = '_';
		dst[o++] = c;
	}
	while (o > 0 && ((unsigned char)dst[o - 1] & 0xC0) == 0x80) o--;
	if (o > 0 && ((unsigned char)dst[o - 1] & 0xC0) == 0xC0) o--;
	while (o > 0 && (dst[o - 1] == ' ' || dst[o - 1] == '.')) o--;
	dst[o] = 0;
	if (!o) snprintf(dst, cap, "Untitled");
}

void dl_target_path(int kind, const char *name, const char *hex, char *out, size_t cap)
{
	char sn[80];
	safe_name(sn, sizeof sn, name);
	const char *site = hex[0] == 'P' ? "ThemePlaza" : "Themezer", *id = hex[0] == 'P' ? hex + 1 : hex;
	if (kind == K_THEME) snprintf(out, cap, "sdmc:/Themes/%s (%s-%s).zip", sn, site, id);
	else if (kind == K_SPLASH) snprintf(out, cap, "sdmc:/Splashes/%s (%s-%s).zip", sn, site, id);
	else snprintf(out, cap, "sdmc:/Badges/%s", sn);
}

bool rm_tree(const char *path)
{
	struct stat st;
	if (stat(path, &st) != 0) return true;
	if (!S_ISDIR(st.st_mode)) return remove(path) == 0;
	DIR *d = opendir(path);
	if (d) {
		struct dirent *e;
		char sub[512];
		while ((e = readdir(d))) {
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
			rm_tree(sub);
		}
		closedir(d);
	}
	return rmdir(path) == 0;
}

// Extracts every image in the zip straight into dir (no subfolders: Anemone makes one set per folder).
static int extract_badges(const char *zip, const char *dir, char *err, size_t errlen)
{
	unzFile uz = unzOpen64(zip);
	if (!uz) { snprintf(err, errlen, "Not a valid zip"); return -1; }
	rm_tree(dir);
	mkdir(dir, 0777);
	int count = 0;
	char name[256], out[512];
	u8 *buf = malloc(64 * 1024);
	int rc = unzGoToFirstFile(uz);
	while (rc == UNZ_OK && buf) {
		unz_file_info64 fi;
		if (unzGetCurrentFileInfo64(uz, &fi, name, sizeof name, NULL, 0, NULL, 0) == UNZ_OK) {
			size_t l = strlen(name);
			const char *base = strrchr(name, '/');
			base = base ? base + 1 : name;
			bool png = l > 4 && !strcasecmp(name + l - 4, ".png");
			if (png && base[0] && fi.uncompressed_size < 4 * 1024 * 1024 && unzOpenCurrentFile(uz) == UNZ_OK) {
				snprintf(out, sizeof out, "%s/%s", dir, base);
				FILE *f = fopen(out, "wb");
				int n;
				while (f && (n = unzReadCurrentFile(uz, buf, 64 * 1024)) > 0) fwrite(buf, 1, n, f);
				if (f) { fclose(f); count++; }
				unzCloseCurrentFile(uz);
			}
		}
		rc = unzGoToNextFile(uz);
	}
	free(buf);
	unzClose(uz);
	if (!count) { snprintf(err, errlen, "No badge images in the download"); rm_tree(dir); return -1; }
	return count;
}

// Checks a theme/splash zip has what Anemone3DS needs.
static bool zip_has(const char *zip, const char *want1, const char *want2)
{
	unzFile uz = unzOpen64(zip);
	if (!uz) return false;
	bool ok = unzLocateFile(uz, want1, 2) == UNZ_OK || (want2 && unzLocateFile(uz, want2, 2) == UNZ_OK);
	unzClose(uz);
	return ok;
}

static void finish(int id, int state, const char *msg, const char *path)
{
	LightLock_Lock(&L);
	int i = find_id(id);
	if (i < 0) { LightLock_Unlock(&L); return; }
	q[i].now = a_now; q[i].total = a_total; q[i].speed = a_speed;
	q[i].state = state;
	snprintf(q[i].msg, sizeof q[i].msg, "%s", msg);
	if (path) snprintf(q[i].path, sizeof q[i].path, "%s", path);
	LightLock_Unlock(&L);
}

static void worker(void *arg)
{
	(void)arg;
	NetConn *c = net_conn_new();
	char err[96];
	static char ck[2048];
	while (!quit) {
		LightLock_Lock(&L);
		int i = -1;
		for (int k = 0; k < nq; k++) if (q[k].state == Q_WAIT) { i = k; break; }
		if (i < 0) {
			LightLock_Unlock(&L);
			LightEvent_WaitTimeout(&wake, 500 * 1000 * 1000LL);
			continue;
		}
		DlItem it = q[i];
		int id = it.id;
		q[i].state = Q_ACTIVE;
		active_id = id;
		a_now = a_total = a_speed = 0;
		a_cancel = false;
		snprintf(ck, sizeof ck, "%s", cookie);
		LightLock_Unlock(&L);

		mkdir(APP_DIR, 0777);
		FILE *f = fopen(TMP_FILE, "wb");
		if (!f) { finish(id, Q_FAIL, "Can't write to the SD card", NULL); continue; }
		setvbuf(f, NULL, _IOFBF, 64 * 1024);

		NetReq r = { .url = it.url, .cookie = ck, .file = f, .now = &a_now, .total = &a_total,
		             .cancel = &a_cancel, .err = err, .errlen = sizeof err };
		u64 t0 = osGetTime();
		int code = net_do(c, &r);
		fclose(f);
		u64 dt = osGetTime() - t0;
		if (dt && a_now) a_speed = (u32)((u64)a_now * 1000 / dt);

		if (a_cancel) { remove(TMP_FILE); finish(id, Q_CANCELLED, "Cancelled", NULL); continue; }
		if (code != 200) {
			remove(TMP_FILE);
			char m[96];
			if (code == 401 || code == 403) snprintf(m, sizeof m, "Not allowed (HTTP %d) - log in?", code);
			else if (code > 0) snprintf(m, sizeof m, "Download failed (HTTP %d)", code);
			else snprintf(m, sizeof m, "%s", err);
			finish(id, Q_FAIL, m, NULL);
			continue;
		}

		LightLock_Lock(&L);
		if ((i = find_id(id)) >= 0) q[i].state = Q_SAVING;
		LightLock_Unlock(&L);
		char path[256];
		dl_target_path(it.kind, it.name, it.hex, path, sizeof path);
		if (it.kind == K_BADGE) {
			mkdir("sdmc:/Badges", 0777);
			int n = extract_badges(TMP_FILE, path, err, sizeof err);
			remove(TMP_FILE);
			if (n < 0) { finish(id, Q_FAIL, err, NULL); continue; }
			char m[80];
			snprintf(m, sizeof m, "%d badges ready for Anemone3DS", n);
			finish(id, Q_DONE, m, path);
		} else {
			bool ok = it.kind == K_THEME ? zip_has(TMP_FILE, "body_LZ.bin", NULL)
			                             : zip_has(TMP_FILE, "splash.bin", "splashbottom.bin");
			if (!ok) { remove(TMP_FILE); finish(id, Q_FAIL, "Download isn't a valid 3DS zip", NULL); continue; }
			mkdir(it.kind == K_THEME ? "sdmc:/Themes" : "sdmc:/Splashes", 0777);
			remove(path);
			if (rename(TMP_FILE, path) != 0) { remove(TMP_FILE); finish(id, Q_FAIL, "Couldn't save the file", NULL); continue; }
			finish(id, Q_DONE, it.kind == K_THEME ? "Saved - open Anemone3DS to apply" : "Saved - pick it in Anemone3DS", path);
		}
	}
	net_conn_free(c);
}

void dl_start(void)
{
	LightLock_Init(&L);
	LightEvent_Init(&wake, RESET_ONESHOT);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	th = threadCreate(worker, NULL, 64 * 1024, prio + 2, 1, false);
	if (!th) th = threadCreate(worker, NULL, 64 * 1024, prio + 2, -2, false);
}

void dl_stop(void)
{
	quit = true;
	LightLock_Lock(&L);
	a_cancel = true;
	LightLock_Unlock(&L);
	LightEvent_Signal(&wake);
	if (th) { threadJoin(th, U64_MAX); threadFree(th); }
	remove(TMP_FILE);
}

bool dl_is_queued(int kind, const char *hex)
{
	bool r = false;
	LightLock_Lock(&L);
	for (int i = 0; i < nq; i++)
		if (q[i].kind == kind && !strcmp(q[i].hex, hex) && q[i].state <= Q_SAVING) r = true;
	LightLock_Unlock(&L);
	return r;
}

static void drop(int i)
{
	memmove(&q[i], &q[i + 1], (nq - i - 1) * sizeof *q);
	nq--;
}

bool dl_add(int kind, const char *hex, const char *name, const char *creator, const char *thumb, const char *url)
{
	LightLock_Lock(&L);
	for (int i = 0; i < nq; i++) {
		if (q[i].kind == kind && !strcmp(q[i].hex, hex) && q[i].state <= Q_SAVING) { LightLock_Unlock(&L); return false; }
	}
	// make room by forgetting the oldest finished entries
	for (int i = 0; nq >= DL_MAX && i < nq;) {
		if (q[i].state >= Q_DONE) drop(i); else i++;
	}
	if (nq >= DL_MAX) { LightLock_Unlock(&L); return false; }
	// a finished entry of the same item is replaced by the new one
	for (int i = 0; i < nq; i++) if (q[i].kind == kind && !strcmp(q[i].hex, hex)) { drop(i); break; }
	DlItem *d = &q[nq++];
	memset(d, 0, sizeof *d);
	d->id = next_id++;
	d->kind = kind;
	snprintf(d->hex, sizeof d->hex, "%s", hex);
	snprintf(d->name, sizeof d->name, "%s", name);
	snprintf(d->creator, sizeof d->creator, "%s", creator);
	snprintf(d->thumb, sizeof d->thumb, "%s", thumb);
	snprintf(d->url, sizeof d->url, "%s", url);
	d->state = Q_WAIT;
	snprintf(d->msg, sizeof d->msg, "Waiting in queue");
	LightLock_Unlock(&L);
	LightEvent_Signal(&wake);
	return true;
}

void dl_cancel(int i)
{
	LightLock_Lock(&L);
	if (i >= 0 && i < nq) {
		if (q[i].state == Q_ACTIVE) a_cancel = true;
		else if (q[i].state != Q_SAVING) drop(i);
	}
	LightLock_Unlock(&L);
}

void dl_clear_finished(void)
{
	LightLock_Lock(&L);
	for (int i = 0; i < nq;) {
		if (q[i].state >= Q_DONE) drop(i); else i++;
	}
	LightLock_Unlock(&L);
}

int dl_pending(void)
{
	int n = 0;
	LightLock_Lock(&L);
	for (int i = 0; i < nq; i++) if (q[i].state <= Q_SAVING) n++;
	LightLock_Unlock(&L);
	return n;
}
