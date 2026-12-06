#include "update.h"
#include "net.h"
#include "store.h"
#include "version.h"
#include <jansson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define UPDATE_API "https://api.github.com/repos/ronokopl/ThemezerBrowser-3DS/releases/latest"
#ifdef PLAZA
#define ASSET_BASE "ThemezerPlaza"
#else
#define ASSET_BASE "ThemezerBrowser"
#endif
#define TMP_PATH APP_DIR "/update.tmp"

Update g_up;

static char self_path[256];
static char cur_ver[24];
static char asset_url[512];
static u32 asset_size;
static NetConn *conn;
static volatile bool cancel;
static volatile bool running;
static int job; // 1 check, 2 download+install, 3 install local file
static char local_file[256];

static void set_msg(int state, const char *m)
{
	snprintf(g_up.msg, sizeof g_up.msg, "%s", m);
	g_up.state = state;
}

// "v1.2.3" -> comparable number
static long ver_num(const char *v)
{
	while (*v && (*v < '0' || *v > '9')) v++;
	long a = 0, b = 0, c = 0;
	sscanf(v, "%ld.%ld.%ld", &a, &b, &c);
	return a * 1000000 + b * 1000 + c;
}

// GitHub release notes are markdown: keep the words, drop the markup.
// "**bold**" -> "bold", "[text](url)" -> "text", images and badge links vanish, "- " bullets stay.
static void md_plain(const char *in, char *out, size_t cap)
{
	size_t o = 0;
	const char *p = in;
	bool line_start = true;
	while (*p && o + 4 < cap) {
		if (*p == '\r') { p++; continue; }
		if (line_start) {
			while (*p == ' ') p++;
			while (*p == '#') p++;                       // headings
			while (*p == ' ') p++;
			if ((*p == '-' || *p == '*' || *p == '+') && p[1] == ' ') { out[o++] = '-'; out[o++] = ' '; p += 2; }
			line_start = false;
		}
		if (p[0] == '[' && p[1] == '!' && p[2] == '[') {     // [![alt](img)](link): a badge, skip it
			const char *e = strstr(p, ")](");
			e = e ? strchr(e + 3, ')') : NULL;
			if (e) { p = e + 1; continue; }
		}
		if (p[0] == '!' && p[1] == '[') {                   // ![alt](img)
			const char *e = strstr(p, "](");
			e = e ? strchr(e + 2, ')') : NULL;
			if (e) { p = e + 1; continue; }
		}
		if (p[0] == '[') {                                  // [text](url) -> text
			const char *m = strstr(p, "](");
			const char *nl = strchr(p, '\n');
			const char *e = m ? strchr(m + 2, ')') : NULL;
			if (m && e && (!nl || m < nl)) {
				size_t n = (size_t)(m - p - 1);
				if (o + n + 4 >= cap) break;
				memcpy(out + o, p + 1, n);
				o += n;
				p = e + 1;
				continue;
			}
		}
		if (*p == '*' || *p == '_' || *p == '`') {          // emphasis / code marks
			if (*p == '_' && o && out[o - 1] != ' ' && out[o - 1] != '\n' && p[1] && p[1] != ' ') { out[o++] = *p++; continue; }
			p++;
			continue;
		}
		if (*p == '\n') {
			// collapse runs of blank lines into one
			if (o >= 2 && out[o - 1] == '\n' && out[o - 2] == '\n') { p++; line_start = true; continue; }
			if (o == 0) { p++; line_start = true; continue; }
			out[o++] = '\n';
			p++;
			line_start = true;
			continue;
		}
		// "→" isn't in every font: write ">" instead
		if ((unsigned char)p[0] == 0xE2 && (unsigned char)p[1] == 0x86 && (unsigned char)p[2] == 0x92) { out[o++] = '>'; p += 3; continue; }
		out[o++] = *p++;
	}
	while (o && (out[o - 1] == '\n' || out[o - 1] == ' ')) o--;
	// don't cut a UTF-8 sequence in half
	while (o > 0 && ((unsigned char)out[o - 1] & 0xC0) == 0x80) o--;
	if (o > 0 && ((unsigned char)out[o - 1] & 0xC0) == 0xC0) o--;
	out[o] = 0;
}

static void do_check(void)
{
	set_msg(UP_CHECKING, "Checking for updates...");
	Buf b = { 0 };
	char err[160] = "";
	NetReq r = { .url = UPDATE_API, .out = &b, .cancel = &cancel, .err = err, .errlen = sizeof err };
	int code = net_do(conn, &r);
	if (code == 404) { free(b.data); set_msg(UP_ERROR, "No releases found (is the GitHub repo public?)"); return; }
	if (code == 403) { free(b.data); set_msg(UP_ERROR, "GitHub says: too many checks. Try again in an hour."); return; }
	if (code != 200) {
		char m[200];
		if (code > 0) snprintf(m, sizeof m, "GitHub answered HTTP %d", code);
		else snprintf(m, sizeof m, "Couldn't reach GitHub: %s", err);
		free(b.data);
		set_msg(UP_ERROR, m);
		return;
	}
	json_error_t je;
	json_t *root = json_loadb((const char *)b.data, b.len, 0, &je);
	free(b.data);
	if (!root) { set_msg(UP_ERROR, "GitHub sent something unexpected"); return; }
	const char *tag = json_string_value(json_object_get(root, "tag_name"));
	const char *body = json_string_value(json_object_get(root, "body"));
	snprintf(g_up.latest, sizeof g_up.latest, "%s", tag ? (tag[0] == 'v' ? tag + 1 : tag) : "?");
	md_plain(body ? body : "", g_up.notes, sizeof g_up.notes);

	char want[48];
	snprintf(want, sizeof want, ASSET_BASE "%s", g_up.is_cia ? ".cia" : ".3dsx");
	asset_url[0] = 0;
	asset_size = 0;
	json_t *assets = json_object_get(root, "assets");
	size_t i;
	json_t *a;
	json_array_foreach(assets, i, a) {
		const char *n = json_string_value(json_object_get(a, "name"));
		const char *u = json_string_value(json_object_get(a, "browser_download_url"));
		if (n && u && !strcmp(n, want)) {
			snprintf(asset_url, sizeof asset_url, "%s", u);
			asset_size = (u32)json_integer_value(json_object_get(a, "size"));
		}
	}
	json_decref(root);

	if (!tag) { set_msg(UP_ERROR, "GitHub sent something unexpected"); return; }
	if (ver_num(tag) <= ver_num(cur_ver)) {
		char m[96];
		snprintf(m, sizeof m, "You have the latest version (%s).", cur_ver);
		set_msg(UP_LATEST, m);
		return;
	}
	if (!asset_url[0]) {
		char m[120];
		snprintf(m, sizeof m, "Version %s is out, but it has no %s file.", g_up.latest, want);
		set_msg(UP_ERROR, m);
		return;
	}
	char m[96];
	snprintf(m, sizeof m, "Version %s is available (you have %s).", g_up.latest, cur_ver);
	set_msg(UP_AVAILABLE, m);
}

static bool install_cia_inner(FILE *f, u32 size);

static bool install_cia(const char *path)
{
	set_msg(UP_INSTALLING, "Installing...");
	FILE *f = fopen(path, "rb");
	if (!f) { set_msg(UP_ERROR, "Couldn't open the downloaded file"); return false; }
	fseek(f, 0, SEEK_END);
	u32 size = (u32)ftell(f);
	fseek(f, 0, SEEK_SET);
	g_up.now = 0;
	g_up.total = size;

	aptSetHomeAllowed(false);
	bool r = install_cia_inner(f, size);
	aptSetHomeAllowed(true);
	return r;
}

static bool install_cia_inner(FILE *f, u32 size)
{
	if (R_FAILED(amInit())) { fclose(f); set_msg(UP_ERROR, "Couldn't start the installer (am)"); return false; }
	Handle h;
	Result rc = AM_StartCiaInstall(MEDIATYPE_SD, &h);
	if (R_FAILED(rc)) {
		fclose(f);
		amExit();
		char m[96];
		snprintf(m, sizeof m, "Install couldn't start (0x%08lX)", (unsigned long)rc);
		set_msg(UP_ERROR, m);
		return false;
	}
	const u32 CH = 128 * 1024;
	u8 *buf = malloc(CH);
	u64 off = 0;
	bool ok = buf != NULL;
	while (ok && off < size) {
		size_t n = fread(buf, 1, CH, f);
		if (n == 0) { ok = false; break; }
		u32 w = 0;
		rc = FSFILE_Write(h, &w, off, buf, n, 0);
		if (R_FAILED(rc) || w != n) ok = false;
		off += n;
		g_up.now = (u32)off;
	}
	free(buf);
	fclose(f);
	if (!ok) {
		AM_CancelCIAInstall(h);
		amExit();
		char m[96];
		snprintf(m, sizeof m, "Install failed while writing (0x%08lX)", (unsigned long)rc);
		set_msg(UP_ERROR, m);
		return false;
	}
	rc = AM_FinishCiaInstall(h);
	amExit();
	if (R_FAILED(rc)) {
		char m[96];
		snprintf(m, sizeof m, "Install couldn't finish (0x%08lX)", (unsigned long)rc);
		set_msg(UP_ERROR, m);
		return false;
	}
	return true;
}

static void do_install(void)
{
	set_msg(UP_DOWNLOADING, "Downloading...");
	g_up.now = 0;
	g_up.total = asset_size;
	FILE *f = fopen(TMP_PATH, "wb");
	if (!f) { set_msg(UP_ERROR, "Couldn't write to the SD card"); return; }
	char err[160] = "";
	NetReq r = { .url = asset_url, .file = f, .now = &g_up.now, .total = &g_up.total, .cancel = &cancel, .err = err, .errlen = sizeof err };
	int code = net_do(conn, &r);
	fclose(f);
	if (cancel) { remove(TMP_PATH); set_msg(UP_AVAILABLE, "Update cancelled."); return; }
	if (code != 200) {
		remove(TMP_PATH);
		char m[200];
		if (code > 0) snprintf(m, sizeof m, "Download failed: HTTP %d", code);
		else snprintf(m, sizeof m, "Download failed: %s", err);
		set_msg(UP_ERROR, m);
		return;
	}
	if (g_up.is_cia) {
		bool ok = install_cia(TMP_PATH);
		remove(TMP_PATH);
		if (!ok) return;
	} else {
		// swap the .3dsx next to the running one
		char old[270];
		snprintf(old, sizeof old, "%s.old", self_path);
		remove(old);
		rename(self_path, old);
		if (rename(TMP_PATH, self_path) != 0) {
			rename(old, self_path);
			remove(TMP_PATH);
			set_msg(UP_ERROR, "Couldn't replace the .3dsx file");
			return;
		}
		remove(old);
	}
	char m[96];
	snprintf(m, sizeof m, "Version %s is installed!", g_up.latest);
	set_msg(UP_DONE, m);
}

static void thread_main(void *arg)
{
	(void)arg;
	if (job == 1) do_check();
	else if (job == 2) do_install();
	else if (job == 3) {
		if (install_cia(local_file)) set_msg(UP_DONE, "Installed from the SD card!");
	}
	running = false;
}

static void start(int j)
{
	if (running) return;
	if (!conn) conn = net_conn_new();
	cancel = false;
	job = j;
	running = true;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	if (!threadCreate(thread_main, NULL, 64 * 1024, prio + 1, -2, true)) {
		running = false;
		set_msg(UP_ERROR, "Couldn't start the updater");
	}
}

void update_init(const char *self3dsx)
{
	memset(&g_up, 0, sizeof g_up);
	g_up.is_cia = !envIsHomebrew();
	snprintf(self_path, sizeof self_path, "%s", self3dsx && self3dsx[0] ? self3dsx : "sdmc:/3ds/" ASSET_BASE ".3dsx");
	snprintf(cur_ver, sizeof cur_ver, "%s", APP_VERSION);
	remove(TMP_PATH);
}

void update_exit(void)
{
	cancel = true;
	while (running) svcSleepThread(10 * 1000 * 1000LL);
	if (conn) net_conn_free(conn);
	conn = NULL;
}

void update_check(void) { start(1); }
void update_install(void) { if (g_up.state == UP_AVAILABLE) start(2); }
void update_cancel(void) { cancel = true; }
bool update_busy(void) { return running; }

void update_install_file(const char *path)
{
	snprintf(local_file, sizeof local_file, "%s", path);
	start(3);
}

void update_relaunch_on_exit(void)
{
	u64 id = 0;
	if (g_up.is_cia && R_SUCCEEDED(APT_GetProgramID(&id)) && id) aptSetChainloader(id, MEDIATYPE_SD);
}
