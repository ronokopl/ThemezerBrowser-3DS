#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

// EXPERIMENTAL: writes every badge set in sdmc:/Badges/ straight into the HOME Menu badge data
// (extdata 0x14D1), like Anemone3DS's "install badges". Replaces the badges currently installed.
// The first run backs up the original files to sdmc:/3ds/ThemezerBrowser/badge_backup/.
typedef struct {
	volatile int stage;          // 0 idle, 1 scanning, 2 backing up, 3 clearing, 4 writing, 5 done, 6 failed
	volatile int done, total;    // badges written / to write
	volatile int sets;
	char msg[160];
} BadgeJob;

extern BadgeJob g_badge;
bool badges_have_backup(void);
void badges_start_install(void);   // runs in a background thread
void badges_start_restore(void);
bool badges_busy(void);
