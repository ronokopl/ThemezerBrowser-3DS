#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

// Thread-safe in-memory cache of downloaded bytes (pictures, search results), least recently used goes first.
void cache_init(size_t budget_bytes);
void cache_exit(void);
// Copies the bytes for key into a new malloc'd buffer. max_age_s 0 = any age.
bool cache_get(const char *key, u8 **data, size_t *len, u32 max_age_s);
bool cache_has(const char *key, u32 max_age_s);
void cache_put(const char *key, const u8 *data, size_t len);
void cache_clear(void);
size_t cache_used(void);
