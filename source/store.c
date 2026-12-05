// Settings, local favorites and install history, as small text files on the SD card.
#include "store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SETTINGS_FILE APP_DIR "/settings.txt"

List g_favs = { NULL, 0, APP_DIR "/favorites.tsv" };
List g_hist = { NULL, 0, APP_DIR "/installed.tsv" };
Settings g_set = { .sound_variant = 0, .sound_on = true, .autoplay_bgm = false };

static void field(char **p, char *dst, size_t cap)
{
	char *s = *p, *t = strchr(s, '\t');
	size_t n = t ? (size_t)(t - s) : strcspn(s, "\r\n");
	if (n >= cap) n = cap - 1;
	memcpy(dst, s, n);
	dst[n] = 0;
	*p = t ? t + 1 : s + strlen(s);
}

static void clean(char *s) { for (; *s; s++) if (*s == '\t' || *s == '\n' || *s == '\r') *s = ' '; }

static void list_load(List *l)
{
	l->e = calloc(LIST_MAX, sizeof(Entry));
	l->n = 0;
	FILE *f = fopen(l->file, "r");
	if (!f || !l->e) { if (f) fclose(f); return; }
	char line[1024], tmp[32];
	while (l->n < LIST_MAX && fgets(line, sizeof line, f)) {
		Entry *e = &l->e[l->n];
		char *p = line;
		field(&p, tmp, sizeof tmp); e->kind = atoi(tmp);
		field(&p, e->hex, sizeof e->hex);
		field(&p, e->name, sizeof e->name);
		field(&p, e->creator, sizeof e->creator);
		field(&p, e->thumb, sizeof e->thumb);
		field(&p, e->path, sizeof e->path);
		field(&p, tmp, sizeof tmp); e->time = strtoull(tmp, NULL, 10);
		if (e->hex[0] && e->kind >= 0 && e->kind < 3) l->n++;
	}
	fclose(f);
}

void list_save(List *l)
{
	mkdir(APP_DIR, 0777);
	FILE *f = fopen(l->file, "w");
	if (!f) return;
	for (int i = 0; i < l->n; i++) {
		Entry *e = &l->e[i];
		fprintf(f, "%d\t%s\t%s\t%s\t%s\t%s\t%llu\n", e->kind, e->hex, e->name, e->creator, e->thumb, e->path,
		        (unsigned long long)e->time);
	}
	fclose(f);
}

int list_find(List *l, int kind, const char *hex)
{
	for (int i = 0; i < l->n; i++) if (l->e[i].kind == kind && !strcmp(l->e[i].hex, hex)) return i;
	return -1;
}

void list_remove(List *l, int i)
{
	if (i < 0 || i >= l->n) return;
	memmove(&l->e[i], &l->e[i + 1], (l->n - i - 1) * sizeof(Entry));
	l->n--;
}

void list_add(List *l, const Entry *e)
{
	if (!l->e) return;
	list_remove(l, list_find(l, e->kind, e->hex));
	if (l->n >= LIST_MAX) l->n = LIST_MAX - 1;
	memmove(&l->e[1], &l->e[0], l->n * sizeof(Entry));
	l->e[0] = *e;
	clean(l->e[0].name); clean(l->e[0].creator);
	l->n++;
}

void settings_save(void)
{
	mkdir(APP_DIR, 0777);
	FILE *f = fopen(SETTINGS_FILE, "w");
	if (!f) return;
	fprintf(f, "sound_variant=%d\nsound_on=%d\nautoplay_bgm=%d\nui_theme=%d\ncookie=%s\nuser=%s\nnsfw_mode=%s\n",
	        g_set.sound_variant, g_set.sound_on, g_set.autoplay_bgm, g_set.ui_theme, g_set.cookie, g_set.user, g_set.nsfw_mode);
	fclose(f);
}

static void settings_load(void)
{
	FILE *f = fopen(SETTINGS_FILE, "r");
	if (!f) return;
	static char line[2200];
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *v = strchr(line, '=');
		if (!v) continue;
		*v++ = 0;
		if (!strcmp(line, "sound_variant")) g_set.sound_variant = atoi(v) % 3;
		else if (!strcmp(line, "sound_on")) g_set.sound_on = atoi(v) != 0;
		else if (!strcmp(line, "ui_theme")) g_set.ui_theme = atoi(v);
		else if (!strcmp(line, "autoplay_bgm")) g_set.autoplay_bgm = atoi(v) != 0;
		else if (!strcmp(line, "cookie")) snprintf(g_set.cookie, sizeof g_set.cookie, "%s", v);
		else if (!strcmp(line, "user")) snprintf(g_set.user, sizeof g_set.user, "%s", v);
		else if (!strcmp(line, "nsfw_mode")) snprintf(g_set.nsfw_mode, sizeof g_set.nsfw_mode, "%s", v);
	}
	fclose(f);
}

void store_init(void)
{
	mkdir(APP_DIR, 0777);
	settings_load();
	list_load(&g_favs);
	list_load(&g_hist);
}
