#include "cache.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct Ent {
	struct Ent *prev, *next;   // most recent at head
	u32 hash, born;
	char *key;
	u8 *data;
	size_t len;
} Ent;

static LightLock lk;
static Ent *head, *tail;
static size_t used, budget;

static u32 hash(const char *s)
{
	u32 h = 2166136261u;
	while (*s) h = (h ^ (u8)*s++) * 16777619u;
	return h;
}

static void unlink_e(Ent *e)
{
	if (e->prev) e->prev->next = e->next; else head = e->next;
	if (e->next) e->next->prev = e->prev; else tail = e->prev;
	e->prev = e->next = NULL;
}

static void push_front(Ent *e)
{
	e->next = head;
	if (head) head->prev = e;
	head = e;
	if (!tail) tail = e;
}

static void drop(Ent *e)
{
	unlink_e(e);
	used -= e->len + strlen(e->key);
	free(e->key); free(e->data); free(e);
}

static Ent *find(const char *key)
{
	u32 h = hash(key);
	for (Ent *e = head; e; e = e->next)
		if (e->hash == h && !strcmp(e->key, key)) return e;
	return NULL;
}

void cache_init(size_t b) { LightLock_Init(&lk); budget = b; }

void cache_clear(void)
{
	LightLock_Lock(&lk);
	while (head) drop(head);
	LightLock_Unlock(&lk);
}

void cache_exit(void) { cache_clear(); }

static bool fresh(Ent *e, u32 max_age) { return !max_age || (u32)time(NULL) - e->born <= max_age; }

bool cache_get(const char *key, u8 **data, size_t *len, u32 max_age_s)
{
	bool ok = false;
	LightLock_Lock(&lk);
	Ent *e = find(key);
	if (e && fresh(e, max_age_s)) {
		u8 *d = malloc(e->len + 1);
		if (d) {
			memcpy(d, e->data, e->len);
			d[e->len] = 0;
			*data = d; *len = e->len;
			unlink_e(e); push_front(e);
			ok = true;
		}
	}
	LightLock_Unlock(&lk);
	return ok;
}

bool cache_has(const char *key, u32 max_age_s)
{
	LightLock_Lock(&lk);
	Ent *e = find(key);
	bool ok = e && fresh(e, max_age_s);
	LightLock_Unlock(&lk);
	return ok;
}

void cache_put(const char *key, const u8 *data, size_t len)
{
	if (!len || len > budget / 4) return;
	Ent *n = calloc(1, sizeof *n);
	char *k = strdup(key);
	u8 *d = malloc(len);
	if (!n || !k || !d) { free(n); free(k); free(d); return; }
	memcpy(d, data, len);
	n->key = k; n->data = d; n->len = len; n->hash = hash(key); n->born = (u32)time(NULL);
	LightLock_Lock(&lk);
	Ent *old = find(key);
	if (old) drop(old);
	while (tail && used + len + strlen(key) > budget) drop(tail);
	push_front(n);
	used += len + strlen(key);
	LightLock_Unlock(&lk);
}

size_t cache_used(void) { return used; }
