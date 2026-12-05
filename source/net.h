#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

typedef struct { u8 *data; size_t len, cap; } Buf;

// One connection per thread (each keeps its own curl handle so keep-alive is reused).
typedef struct NetConn NetConn;

typedef struct {
	const char *url;
	const char *post_json;     // if set: POST with Content-Type: application/json
	const char *cookie;        // optional Cookie header (only sent to *.themezer.net)
	Buf *out;                  // body goes here ...
	FILE *file;                // ... or here (when out is NULL)
	volatile u32 *now, *total; // progress (may be NULL)
	volatile int *gen;         // request is cancelled once *gen != want
	int want;
	volatile bool *cancel;     // or once *cancel is true
	char *err;
	size_t errlen;
} NetReq;

bool net_init(volatile bool *quit_flag);
void net_exit(void);
NetConn *net_conn_new(void);
void net_conn_free(NetConn *c);
// Returns the HTTP status, or a negative value on a transport error (err filled).
int net_do(NetConn *c, NetReq *r);
// Local IPv4 address as text (for the pairing screen).
void net_local_ip(char *out, size_t cap);
