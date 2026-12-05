// EXPERIMENTAL badge installer: writes sdmc:/Badges/<set>/*.png into the HOME Menu badge extdata (0x14D1).
// Layout follows the publicly documented format used by Anemone3DS / GYTB / ABE; this is an independent
// implementation with extra limits (100 sets, 1000 badges) and a first-run backup + restore.
#include "badges.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "image.h"
#include "store.h"

BadgeJob g_badge;

#define BADGE_DIR "sdmc:/Badges"
#define BACKUP_DIR APP_DIR "/badge_backup"
#define DATA_SIZE 0xF4DF80
#define MNG_SIZE 0xD4A8
#define MAX_SETS 100
#define MAX_BADGES 1000

#define OFF_SETNAME 0x000000
#define OFF_BADGENAME 0x035E80
#define OFF_SETICON 0x250F80
#define OFF_IMG64 0x318F80
#define OFF_IMG32 0xCDCF80
#define NAME_SLOT 0x8A
#define NAME_ENTRY (NAME_SLOT * 16)

#define MNG_SETCOUNT 0x04
#define MNG_BADGECOUNT 0x08
#define MNG_SELSET 0x10
#define MNG_TOTALQTY 0x18
#define MNG_NNID 0x1C
#define MNG_BADGEBITS 0x358
#define MNG_SETBITS 0x3D8
#define MNG_BADGES 0x3E8
#define MNG_SETS 0xA028
#define MNG_PLACE 0xB2E8

static Thread th;
static volatile bool running;

static void put16(u8 *p, u16 v) { p[0] = v; p[1] = v >> 8; }
static void put32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static u32 get32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

static void fail(const char *m)
{
	snprintf(g_badge.msg, sizeof g_badge.msg, "%s", m);
	g_badge.stage = 6;
}

// Morton order inside 8x8 tiles, tiles row-major (tiles_per_row = width / 8)
static int tile_idx(int x, int y, int tiles_per_row)
{
	return (y / 8) * tiles_per_row * 64 + (x / 8) * 64 + ((y >> 2) & 1) * 32 + ((x >> 2) & 1) * 16 +
	       ((y >> 1) & 1) * 8 + ((x >> 1) & 1) * 4 + (y & 1) * 2 + (x & 1);
}

// Pixels are A,B,G,R in memory
static inline void px_rgba(u32 p, int *r, int *g, int *b, int *a) { *a = p & 255; *b = (p >> 8) & 255; *g = (p >> 16) & 255; *r = p >> 24; }
static inline u16 to565(int r, int g, int b) { return (u16)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

static Result open_extdata(FS_Archive *arc)
{
	u32 path[3] = { MEDIATYPE_SD, 0x000014D1, 0 };
	FS_Path p = { PATH_BINARY, sizeof path, path };
	Result r = FSUSER_OpenArchive(arc, ARCHIVE_EXTDATA, p);
	if (R_FAILED(r)) {
		FS_ExtSaveDataInfo info = { .mediaType = MEDIATYPE_SD, .saveId = 0x000014D1 };
		static u8 smdh[0x36C0];
		if (R_SUCCEEDED(FSUSER_CreateExtSaveData(info, 1000, 1000, U64_MAX, sizeof smdh, smdh)))
			r = FSUSER_OpenArchive(arc, ARCHIVE_EXTDATA, p);
	}
	return r;
}

static Result open_file(FS_Archive arc, const char *name, u32 size, Handle *h)
{
	FS_Path p = fsMakePath(PATH_ASCII, name);
	Result r = FSUSER_OpenFile(h, arc, p, FS_OPEN_READ | FS_OPEN_WRITE, 0);
	if (R_FAILED(r)) {
		FSUSER_CreateFile(arc, p, 0, size);
		r = FSUSER_OpenFile(h, arc, p, FS_OPEN_READ | FS_OPEN_WRITE, 0);
	}
	return r;
}

static bool wr(Handle h, u32 off, const void *buf, u32 len)
{
	u32 n = 0;
	return R_SUCCEEDED(FSFILE_Write(h, &n, off, buf, len, 0)) && n == len;
}

bool badges_have_backup(void)
{
	struct stat st;
	return stat(BACKUP_DIR "/BadgeMngFile.dat", &st) == 0 && st.st_size == MNG_SIZE &&
	       stat(BACKUP_DIR "/BadgeData.dat", &st) == 0 && st.st_size == DATA_SIZE;
}

// extdata file -> SD
static bool backup_file(Handle h, const char *dst, u32 size, u8 *buf, u32 chunk)
{
	FILE *f = fopen(dst, "wb");
	if (!f) return false;
	bool ok = true;
	for (u32 o = 0; o < size && ok; o += chunk) {
		u32 n = 0, want = size - o < chunk ? size - o : chunk;
		ok = R_SUCCEEDED(FSFILE_Read(h, &n, o, buf, want)) && n == want && fwrite(buf, 1, n, f) == n;
	}
	fclose(f);
	if (!ok) remove(dst);
	return ok;
}

// SD -> extdata file
static bool restore_file(Handle h, const char *src, u32 size, u8 *buf, u32 chunk)
{
	FILE *f = fopen(src, "rb");
	if (!f) return false;
	bool ok = true;
	for (u32 o = 0; o < size && ok; o += chunk) {
		u32 want = size - o < chunk ? size - o : chunk;
		ok = fread(buf, 1, want, f) == want && wr(h, o, buf, want);
		g_badge.done = o / 1024; g_badge.total = size / 1024;
	}
	fclose(f);
	return ok;
}

typedef struct { char name[128]; char path[300]; bool root; } SetDir;

static bool is_png(const char *n)
{
	size_t l = strlen(n);
	return l > 4 && !strcasecmp(n + l - 4, ".png");
}

static int cmp_str(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

// sorted list of PNG file names in dir (caller frees)
static char **list_pngs(const char *dir, int *n)
{
	*n = 0;
	DIR *d = opendir(dir);
	if (!d) return NULL;
	char **v = NULL;
	int cap = 0;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.' || !is_png(e->d_name)) continue;
		if (*n == cap) { cap = cap ? cap * 2 : 32; char **nv = realloc(v, cap * sizeof *v); if (!nv) break; v = nv; }
		v[(*n)++] = strdup(e->d_name);
	}
	closedir(d);
	if (*n) qsort(v, *n, sizeof *v, cmp_str);
	return v;
}

static void free_list(char **v, int n) { for (int i = 0; i < n; i++) free(v[i]); free(v); }

static bool read_file(const char *path, u8 **data, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	long l = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (l <= 0 || l > 8 << 20) { fclose(f); return false; }
	*data = malloc(l);
	bool ok = *data && fread(*data, 1, l, f) == (size_t)l;
	fclose(f);
	if (!ok) { free(*data); *data = NULL; return false; }
	*len = l;
	return true;
}

static void write_name(u8 *slot16, const char *utf8)
{
	u16 w[70];
	memset(w, 0, sizeof w);
	ssize_t n = utf8_to_utf16(w, (const u8 *)utf8, 69);
	if (n < 0) n = 0;
	if (n > 69) n = 69;
	w[n] = 0;
	memset(slot16, 0, NAME_ENTRY);
	for (int lang = 0; lang < 16; lang++)
		for (int i = 0; i < 69; i++) put16(slot16 + lang * NAME_SLOT + i * 2, w[i]);
}

// one 64x64 badge cut from a sheet at (ox, oy) -> 64 + 32 px RGB565 + A4
static void encode_badge(const Pixels *p, int ox, int oy, u8 *img64, u8 *img32)
{
	memset(img64, 0, 0x2800);
	memset(img32, 0, 0xA00);
	static int R[64][64], G[64][64], B[64][64], A[64][64];
	for (int y = 0; y < 64; y++)
		for (int x = 0; x < 64; x++) {
			px_rgba(p->px[(oy + y) * p->w + ox + x], &R[y][x], &G[y][x], &B[y][x], &A[y][x]);
			int i = tile_idx(x, y, 8);
			put16(img64 + i * 2, to565(R[y][x], G[y][x], B[y][x]));
			img64[0x2000 + i / 2] |= (A[y][x] >> 4) << (4 * (x & 1));
		}
	for (int y = 0; y < 32; y++)
		for (int x = 0; x < 32; x++) {
			int r = 0, g = 0, b = 0, a = 0;
			for (int k = 0; k < 4; k++) {
				int yy = y * 2 + (k >> 1), xx = x * 2 + (k & 1);
				r += R[yy][xx]; g += G[yy][xx]; b += B[yy][xx]; a += A[yy][xx];
			}
			int i = tile_idx(x, y, 4);
			put16(img32 + i * 2, to565(r / 4, g / 4, b / 4));
			img32[0x800 + i / 2] |= ((a / 4) >> 4) << (4 * (x & 1));
		}
}

// 48x48 set icon (RGB565, no alpha: blended over white) in a 64x64 tiled space
static void encode_icon(const Pixels *p, int ox, int oy, int size, u8 *out)
{
	memset(out, 0xFF, 0x2000);
	for (int y = 0; y < 48; y++)
		for (int x = 0; x < 48; x++) {
			int sx = ox + x * size / 48, sy = oy + y * size / 48;
			int r, g, b, a;
			px_rgba(p->px[sy * p->w + sx], &r, &g, &b, &a);
			r = (r * a + 255 * (255 - a)) / 255;
			g = (g * a + 255 * (255 - a)) / 255;
			b = (b * a + 255 * (255 - a)) / 255;
			put16(out + tile_idx(x, y, 8) * 2, to565(r, g, b));
		}
}

static void install_thread(void *arg)
{
	(void)arg;
	FS_Archive arc = 0;
	Handle hd = 0, hm = 0;
	u8 *mng = NULL, *old = NULL, *buf = NULL;
	SetDir *sets = NULL;
	const u32 CH = 0x10000;

	g_badge.stage = 1;
	g_badge.done = g_badge.total = g_badge.sets = 0;
	snprintf(g_badge.msg, sizeof g_badge.msg, "Looking at %s ...", BADGE_DIR);

	// ---- scan sdmc:/Badges: every folder is a set, loose PNGs go to "Other Badges"
	sets = calloc(MAX_SETS, sizeof *sets);
	if (!sets) { fail("Out of memory"); goto out; }
	int nsets = 0, nfiles = 0;
	DIR *d = opendir(BADGE_DIR);
	if (!d) { fail("No sdmc:/Badges folder. Download some badge sets first."); goto out; }
	struct dirent *e;
	bool loose = false;
	while ((e = readdir(d)) && nsets < MAX_SETS) {
		if (e->d_name[0] == '.') continue;
		char path[300];
		snprintf(path, sizeof path, "%s/%s", BADGE_DIR, e->d_name);
		struct stat st;
		if (stat(path, &st)) continue;
		if (S_ISDIR(st.st_mode)) {
			int n;
			char **v = list_pngs(path, &n);
			int real = 0;
			for (int i = 0; i < n; i++) if (strncasecmp(v[i], "_seticon", 8)) real++;
			free_list(v, n);
			if (!real) continue;
			snprintf(sets[nsets].name, sizeof sets[nsets].name, "%s", e->d_name);
			snprintf(sets[nsets].path, sizeof sets[nsets].path, "%s", path);
			nsets++;
			nfiles += real;
		} else if (is_png(e->d_name)) {
			loose = true;
			nfiles++;
		}
	}
	closedir(d);
	if (loose && nsets < MAX_SETS) {
		snprintf(sets[nsets].name, sizeof sets[nsets].name, "Other Badges");
		snprintf(sets[nsets].path, sizeof sets[nsets].path, "%s", BADGE_DIR);
		sets[nsets].root = true;
		nsets++;
	}
	if (!nsets) { fail("No badge PNGs found in sdmc:/Badges/"); goto out; }
	g_badge.total = nfiles;

	// ---- open HOME Menu badge data
	if (R_FAILED(open_extdata(&arc))) { fail("Couldn't open the HOME Menu badge data (extdata 14D1)"); goto out; }
	if (R_FAILED(open_file(arc, "/BadgeData.dat", DATA_SIZE, &hd)) || R_FAILED(open_file(arc, "/BadgeMngFile.dat", MNG_SIZE, &hm))) {
		fail("Couldn't open the badge files (HOME Menu may have them locked)");
		goto out;
	}
	u64 sz = 0;
	FSFILE_GetSize(hd, &sz);
	if (sz < DATA_SIZE) FSFILE_SetSize(hd, DATA_SIZE);
	buf = malloc(CH);
	old = calloc(1, MNG_SIZE);
	mng = calloc(1, MNG_SIZE);
	if (!buf || !old || !mng) { fail("Out of memory"); goto out; }
	u32 got = 0;
	FSFILE_GetSize(hm, &sz);
	bool have_old = sz == MNG_SIZE && R_SUCCEEDED(FSFILE_Read(hm, &got, 0, old, MNG_SIZE)) && got == MNG_SIZE;

	// ---- first run: back up the original files
	if (!badges_have_backup() && have_old) {
		g_badge.stage = 2;
		snprintf(g_badge.msg, sizeof g_badge.msg, "Backing up your current badges ...");
		mkdir(BACKUP_DIR, 0777);
		if (!backup_file(hm, BACKUP_DIR "/BadgeMngFile.dat", MNG_SIZE, buf, CH) ||
		    !backup_file(hd, BACKUP_DIR "/BadgeData.dat", DATA_SIZE, buf, CH)) {
			fail("Backup failed (is the SD card full?). Nothing was changed.");
			goto out;
		}
	}

	// ---- clear BadgeData
	g_badge.stage = 3;
	snprintf(g_badge.msg, sizeof g_badge.msg, "Clearing old badge data ...");
	memset(buf, 0, CH);
	for (u32 o = 0; o < DATA_SIZE; o += CH)
		if (!wr(hd, o, buf, DATA_SIZE - o < CH ? DATA_SIZE - o : CH)) { fail("Write failed while clearing"); goto out; }

	// ---- write badges
	g_badge.stage = 4;
	static u8 img64[0x2800], img32[0xA00], icon[0x2000], names[NAME_ENTRY];
	int nb = 0, used_sets = 0;
	for (int s = 0; s < nsets && nb < MAX_BADGES; s++) {
		int n;
		char **files = list_pngs(sets[s].path, &n);
		int first = nb, set_id = used_sets + 1;
		bool icon_done = false;
		snprintf(g_badge.msg, sizeof g_badge.msg, "%s", sets[s].name);
		// custom set icon
		for (int i = 0; i < n; i++) {
			if (strncasecmp(files[i], "_seticon", 8)) continue;
			char path[600];
			snprintf(path, sizeof path, "%s/%s", sets[s].path, files[i]);
			u8 *data; size_t len;
			Pixels p = { 0 };
			if (read_file(path, &data, &len)) {
				if (img_decode(data, len, 1024, &p) && p.w >= 48 && p.h >= 48) {
					encode_icon(&p, 0, 0, p.w < p.h ? p.w : p.h, icon);
					icon_done = true;
				}
				img_free(&p);
				free(data);
			}
		}
		for (int i = 0; i < n && nb < MAX_BADGES; i++) {
			if (!strncasecmp(files[i], "_seticon", 8)) continue;
			char path[600];
			snprintf(path, sizeof path, "%s/%s", sets[s].path, files[i]);
			u8 *data; size_t len;
			Pixels p = { 0 };
			if (!read_file(path, &data, &len)) { g_badge.done++; continue; }
			bool ok = img_decode(data, len, 1024, &p);
			free(data);
			if (ok && p.w % 64 == 0 && p.h % 64 == 0 && p.w <= 768 && p.h <= 384) {
				char nm[128];
				snprintf(nm, sizeof nm, "%s", files[i]);
				char *dot = strchr(nm, '.');
				if (dot) *dot = 0;
				write_name(names, nm);
				int cols = p.w / 64, rows = p.h / 64;
				for (int c = 0; c < cols && nb < MAX_BADGES; c++)
					for (int r = 0; r < rows && nb < MAX_BADGES; r++) {
						encode_badge(&p, c * 64, r * 64, img64, img32);
						if (!icon_done) { encode_icon(&p, c * 64, r * 64, 64, icon); icon_done = true; }
						if (!wr(hd, OFF_BADGENAME + nb * NAME_ENTRY, names, NAME_ENTRY) ||
						    !wr(hd, OFF_IMG64 + nb * 0x2800, img64, 0x2800) ||
						    !wr(hd, OFF_IMG32 + nb * 0xA00, img32, 0xA00)) {
							img_free(&p); free_list(files, n);
							fail("Write failed");
							goto out;
						}
						u8 *b = mng + MNG_BADGES + nb * 0x28;
						put32(b + 0x04, nb + 1);          // badge id
						put32(b + 0x08, set_id);
						put16(b + 0x0C, nb);              // index
						put16(b + 0x12, 0xFFFF);          // quantity
						memset(b + 0x18, 0xFF, 16);       // no shortcut
						mng[MNG_BADGEBITS + nb / 8] |= 1 << (nb % 8);
						nb++;
					}
			}
			img_free(&p);
			g_badge.done++;
		}
		free_list(files, n);
		int count = nb - first;
		if (!count) continue;
		write_name(names, sets[s].name);
		if (!wr(hd, OFF_SETNAME + used_sets * NAME_ENTRY, names, NAME_ENTRY) || !wr(hd, OFF_SETICON + used_sets * 0x2000, icon, 0x2000)) {
			fail("Write failed");
			goto out;
		}
		u8 *se = mng + MNG_SETS + used_sets * 0x30;
		memset(se, 0xFF, 8);
		put16(se + 0x0C, 0x2710);
		put32(se + 0x10, set_id);
		put32(se + 0x14, used_sets);
		put32(se + 0x18, 0xFFFFFFFF);
		put32(se + 0x1C, count);
		put32(se + 0x20, 0xFFFF * count);
		put32(se + 0x24, first);
		mng[MNG_SETBITS + used_sets / 8] |= 1 << (used_sets % 8);
		used_sets++;
		g_badge.sets = used_sets;
	}
	if (!nb) { fail("None of the PNGs were usable (badges must be 64x64, or sheets of 64x64 tiles)"); goto out; }
	for (int s = used_sets; s < MAX_SETS; s++) {
		u8 *se = mng + MNG_SETS + s * 0x30;
		memset(se, 0xFF, 8);
		put16(se + 0x0C, 0x2710);
		memset(se + 0x10, 0xFF, 12);
		memset(se + 0x24, 0xFF, 4);
	}
	put32(mng + MNG_SETCOUNT, used_sets);
	put32(mng + MNG_BADGECOUNT, nb);
	put32(mng + MNG_SELSET, 0xFFFFFFFF);
	put32(mng + MNG_TOTALQTY, 0xFFFF * nb);
	if (have_old) {
		put32(mng + MNG_NNID, get32(old + MNG_NNID));                 // keep the console's account id
		memcpy(mng + MNG_PLACE, old + MNG_PLACE, MNG_SIZE - MNG_PLACE); // keep badges placed on HOME Menu
	}
	FSFILE_Flush(hd);
	u32 n = 0;
	if (R_FAILED(FSFILE_Write(hm, &n, 0, mng, MNG_SIZE, FS_WRITE_FLUSH)) || n != MNG_SIZE) { fail("Couldn't write BadgeMngFile.dat"); goto out; }
	g_badge.stage = 5;
	snprintf(g_badge.msg, sizeof g_badge.msg, "Installed %d badges in %d sets. Restart the console to see them.", nb, used_sets);

out:
	if (hd) FSFILE_Close(hd);
	if (hm) FSFILE_Close(hm);
	if (arc) FSUSER_CloseArchive(arc);
	free(mng); free(old); free(buf); free(sets);
	running = false;
}

static void restore_thread(void *arg)
{
	(void)arg;
	FS_Archive arc = 0;
	Handle hd = 0, hm = 0;
	u8 *buf = malloc(0x10000);
	g_badge.stage = 4;
	g_badge.done = 0; g_badge.total = 1;
	snprintf(g_badge.msg, sizeof g_badge.msg, "Restoring your original badges ...");
	if (!buf || !badges_have_backup()) { fail("No backup found"); goto out; }
	if (R_FAILED(open_extdata(&arc)) || R_FAILED(open_file(arc, "/BadgeData.dat", DATA_SIZE, &hd)) ||
	    R_FAILED(open_file(arc, "/BadgeMngFile.dat", MNG_SIZE, &hm))) { fail("Couldn't open the HOME Menu badge data"); goto out; }
	if (!restore_file(hd, BACKUP_DIR "/BadgeData.dat", DATA_SIZE, buf, 0x10000)) { fail("Restore of BadgeData.dat failed"); goto out; }
	FSFILE_Flush(hd);
	if (!restore_file(hm, BACKUP_DIR "/BadgeMngFile.dat", MNG_SIZE, buf, 0x10000)) { fail("Restore of BadgeMngFile.dat failed"); goto out; }
	FSFILE_Flush(hm);
	g_badge.stage = 5;
	snprintf(g_badge.msg, sizeof g_badge.msg, "Original badges restored. Restart the console to see them.");
out:
	if (hd) FSFILE_Close(hd);
	if (hm) FSFILE_Close(hm);
	if (arc) FSUSER_CloseArchive(arc);
	free(buf);
	running = false;
}

bool badges_busy(void) { return running; }

static void start(ThreadFunc fn)
{
	if (running) return;
	if (th) { threadJoin(th, U64_MAX); threadFree(th); th = NULL; }
	running = true;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	th = threadCreate(fn, NULL, 64 * 1024, prio + 2, -2, false);
	if (!th) { running = false; fail("Couldn't start the installer"); }
}

void badges_start_install(void) { start(install_thread); }
void badges_start_restore(void) { start(restore_thread); }
