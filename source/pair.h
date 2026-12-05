#pragma once
#include <stdbool.h>
#include <stddef.h>

// Tiny LAN web server used for one-time login pairing: a phone/PC on the same Wi-Fi opens
// http://<3ds-ip>:8080 and pastes its Themezer session there.
#define PAIR_PORT 8080

bool pair_start(void);
void pair_stop(void);
bool pair_running(void);
// Call every frame. Returns true when a session was submitted (copied into out).
bool pair_poll(char *out, size_t cap);
// Tell the waiting browser how verification went (shown on its next refresh of /status).
void pair_set_status(const char *msg);
// Turns a pasted value / cookie pair / whole cookie header into "connect.sid=<value>".
void pair_tidy(char *s);
