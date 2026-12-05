#pragma once
#include <3ds.h>
#include <stdbool.h>

// Sequential download queue: one item downloads at a time, the rest wait their turn.
enum { Q_WAIT, Q_ACTIVE, Q_SAVING, Q_DONE, Q_FAIL, Q_CANCELLED };

#define DL_MAX 48

typedef struct {
	int id;
	int kind;
	char hex[12];
	char name[96];
	char creator[48];
	char thumb[300];
	char url[128];
	volatile int state;
	volatile u32 now, total;
	volatile u32 speed;      // bytes/s
	char msg[80];
	char path[256];          // where it ended up
	bool reported;           // main thread already recorded it in history
} DlItem;

void dl_start(void);
void dl_stop(void);
void dl_set_cookie(const char *cookie);

// All accessors below lock internally; dl_lock/unlock lets the UI read a consistent snapshot.
void dl_lock(void);
void dl_unlock(void);
DlItem *dl_items(int *count);  // call between dl_lock/unlock

// Returns false if it is already queued/active, or the queue is full.
bool dl_add(int kind, const char *hex, const char *name, const char *creator, const char *thumb, const char *url);
void dl_cancel(int index);      // cancels (active/waiting) or removes (finished)
void dl_clear_finished(void);
int dl_pending(void);           // waiting + active
// Path names used for an item (also used by the history page to delete files).
void dl_target_path(int kind, const char *name, const char *hex, char *out, size_t cap);
bool dl_is_queued(int kind, const char *hex);
bool rm_tree(const char *path);
