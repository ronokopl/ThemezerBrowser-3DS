// libcurl + mbedTLS over the 3DS socket service (the system SSL module is too old for modern TLS).
#include "net.h"
#include <arpa/inet.h>
#include <curl/curl.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#define SOC_SIZE 0x100000
#define USER_AGENT "ThemezerBrowser-3DS/1.0 (Nintendo 3DS homebrew client)"
#define MAX_BODY (24u << 20)

struct NetConn { CURL *h; };

static u32 *soc_buf;
static volatile bool *quitp;

typedef struct { NetReq *r; } Prog;

bool net_init(volatile bool *quit_flag)
{
	quitp = quit_flag;
	soc_buf = memalign(0x1000, SOC_SIZE);
	if (!soc_buf || R_FAILED(socInit(soc_buf, SOC_SIZE)))
		return false;
	sslcInit(0); // mbedTLS gets its entropy from sslcGenerateRandomData
	return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
}

void net_exit(void)
{
	curl_global_cleanup();
	sslcExit();
	socExit();
	free(soc_buf);
}

NetConn *net_conn_new(void)
{
	NetConn *c = calloc(1, sizeof *c);
	return c;
}

void net_conn_free(NetConn *c)
{
	if (!c) return;
	if (c->h) curl_easy_cleanup(c->h);
	free(c);
}

static size_t on_write(char *p, size_t sz, size_t n, void *user)
{
	NetReq *r = user;
	size_t k = sz * n;
	if (!r->out) return r->file && fwrite(p, 1, k, r->file) == k ? k : 0;
	Buf *b = r->out;
	if (b->len + k + 1 > b->cap) {
		size_t nc = b->cap ? b->cap : 64 * 1024;
		while (nc < b->len + k + 1) nc *= 2;
		if (nc > MAX_BODY) return 0;
		u8 *nb = realloc(b->data, nc);
		if (!nb) return 0;
		b->data = nb;
		b->cap = nc;
	}
	memcpy(b->data + b->len, p, k);
	b->len += k;
	b->data[b->len] = 0;
	return k;
}

static int on_progress(void *user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ut, curl_off_t un)
{
	NetReq *r = user;
	(void)ut; (void)un;
	if (r->now) { *r->now = (u32)dlnow; if (r->total) *r->total = (u32)dltotal; }
	if (quitp && *quitp) return 1;
	if (r->gen && *r->gen != r->want) return 1;
	if (r->cancel && *r->cancel) return 1;
	return 0;
}

int net_do(NetConn *c, NetReq *r)
{
	char dummy[8];
	if (!r->err) { r->err = dummy; r->errlen = sizeof dummy; }
	r->err[0] = 0;
	if (!c->h) {
		c->h = curl_easy_init();
		if (!c->h) { snprintf(r->err, r->errlen, "curl init failed"); return -1; }
	}
	CURL *h = c->h;
	curl_easy_reset(h);
	curl_easy_setopt(h, CURLOPT_USERAGENT, USER_AGENT);
	curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(h, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(h, CURLOPT_CAINFO, "romfs:/cacert.pem");
	curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
	curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 32L);
	curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 30L);
	curl_easy_setopt(h, CURLOPT_BUFFERSIZE, 128L * 1024);
	curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, on_progress);
	curl_easy_setopt(h, CURLOPT_XFERINFODATA, r);
	curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_write);
	curl_easy_setopt(h, CURLOPT_WRITEDATA, r);
	curl_easy_setopt(h, CURLOPT_URL, r->url);

	struct curl_slist *hdr = NULL;
	if (r->post_json) {
		hdr = curl_slist_append(hdr, "Content-Type: application/json");
		hdr = curl_slist_append(hdr, "Accept: application/json");
		curl_easy_setopt(h, CURLOPT_POSTFIELDS, r->post_json);
	}
	if (hdr) curl_easy_setopt(h, CURLOPT_HTTPHEADER, hdr);
	// the session cookie only ever goes to Themezer's own servers
	if (r->cookie && r->cookie[0] && strstr(r->url, "://api.themezer.net/") != NULL)
		curl_easy_setopt(h, CURLOPT_COOKIE, r->cookie);

	if (r->out) r->out->len = 0;
	if (r->now) { *r->now = 0; if (r->total) *r->total = 0; }

	CURLcode rc = curl_easy_perform(h);
	curl_slist_free_all(hdr);
	if (rc != CURLE_OK) {
		snprintf(r->err, r->errlen, "%s", rc == CURLE_ABORTED_BY_CALLBACK ? "Cancelled" : curl_easy_strerror(rc));
		return -(int)rc;
	}
	long code = 0;
	curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &code);
	return (int)code;
}

void net_local_ip(char *out, size_t cap)
{
	struct in_addr a;
	a.s_addr = gethostid();
	snprintf(out, cap, "%s", inet_ntoa(a));
}
