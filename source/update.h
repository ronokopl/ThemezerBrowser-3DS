#pragma once
#include <3ds.h>
#include <stdbool.h>

// In-app updater: checks the GitHub "latest release", downloads this build's .cia
// (or .3dsx when started from the Homebrew Launcher) and installs it.
enum { UP_IDLE, UP_CHECKING, UP_LATEST, UP_AVAILABLE, UP_DOWNLOADING, UP_INSTALLING, UP_DONE, UP_ERROR };

typedef struct {
	volatile int state;
	char latest[24];        // e.g. "1.1.2"
	char notes[2400];       // release notes (plain text, "\n" between lines)
	char msg[160];          // status / error text
	volatile u32 now, total;
	bool is_cia;            // installed as a CIA (else running as .3dsx)
} Update;

extern Update g_up;

// self3dsx: argv[0] when started from the Homebrew Launcher (may be NULL).
void update_init(const char *self3dsx);
void update_exit(void);
void update_check(void);        // async
void update_install(void);      // async; only when state == UP_AVAILABLE
void update_cancel(void);
bool update_busy(void);
// Installs a .cia that is already on the SD card (used by the self-test).
void update_install_file(const char *path);
// After a successful CIA install: relaunch the new version when the app exits.
void update_relaunch_on_exit(void);
