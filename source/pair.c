#define _GNU_SOURCE
#include "pair.h"
#include <3ds.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int srv = -1;
static char status[160] = "Waiting for your session...";

static const char PAGE_HEAD[] =
	"<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
	"<title>Pair Themezer Browser</title><style>"
	"body{margin:0;background:#0c0a09;color:#fafaf9;font:15px/1.5 system-ui,sans-serif}"
	".w{max-width:640px;margin:0 auto;padding:20px}"
	"h1{font-size:22px;margin:.2em 0}h1 b{color:#0ab379}"
	".c{background:#1c1917;border:1px solid #292524;border-radius:12px;padding:14px 16px;margin:14px 0}"
	"ol{padding-left:20px;margin:6px 0}li{margin:6px 0}code{background:#292524;padding:1px 5px;border-radius:5px;color:#5eead4}"
	"textarea{width:100%;box-sizing:border-box;height:120px;background:#0c0a09;color:#fafaf9;border:1px solid #44403c;"
	"border-radius:10px;padding:10px;font:13px monospace}"
	"button{margin-top:10px;width:100%;padding:12px;border:0;border-radius:999px;background:#0ab379;color:#fff;font-weight:700;font-size:16px}"
	".m{color:#a8a29e;font-size:13px}.ok{color:#34d399}.bad{color:#f87171}"
	"</style></head><body><div class=w>";

static const char PAGE_FORM[] =
	"<h1>Pair <b>Themezer Browser</b> on your 3DS</h1>"
	"<p class=m>Themezer's login has a captcha that only a full browser can solve, so you log in here once "
	"and hand your session to the 3DS. It is sent only to your 3DS on your local network, and the 3DS only ever "
	"sends it back to api.themezer.net.</p>"
	"<div class=c><b>1. Log in</b><ol><li>On a PC (or Android with Kiwi Browser), open "
	"<a style='color:#0ab379' href='https://themezer.net' target=_blank>themezer.net</a> and log in "
	"(Google, Discord or email all work).</li>"
	"<li>To see adult content, open your account settings there and set <b>Adult content</b> to <i>Shown</i>.</li></ol></div>"
	"<div class=c><b>2. Copy your session</b><ol>"
	"<li>On the Themezer tab press <code>F12</code> and open the <b>Network</b> tab.</li>"
	"<li>Reload the page, type <code>graphql</code> into the filter box, and click any request to "
	"<code>api.themezer.net/graphql</code>.</li>"
	"<li>Under <b>Request Headers</b>, find <code>cookie:</code>. Right-click it, choose <i>Copy value</i>, and paste it below.</li>"
	"</ol><p class=m>Alternative: in <b>Application &rarr; Cookies</b>, copy every <code>name=value</code> pair for "
	"themezer.net, separated by <code>; </code>.</p></div>"
	"<form class=c method=post action=/pair><b>3. Paste it here</b>"
	"<textarea name=cookie placeholder='name=value; name2=value2; ...' required></textarea>"
	"<button>Send to my 3DS</button></form>"
	"<p class=m>Your 3DS checks the session right away and tells you whether it worked.</p>";

static const char PAGE_SENT[] =
	"<h1>Sent to your <b>3DS</b></h1><div class=c><p id=s>%s</p></div>"
	"<p class=m>Look at your 3DS. If it says the session didn't work, <a style='color:#0ab379' href='/'>try again</a>.</p>"
	"<script>setInterval(()=>fetch('/status').then(r=>r.text()).then(t=>document.getElementById('s').innerHTML=t),1500)</script>";

static const char PAGE_TAIL[] = "</div></body></html>";

bool pair_running(void) { return srv >= 0; }

bool pair_start(void)
{
	if (srv >= 0) return true;
	srv = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if (srv < 0) return false;
	struct sockaddr_in a = { 0 };
	a.sin_family = AF_INET;
	a.sin_port = htons(PAIR_PORT);
	a.sin_addr.s_addr = gethostid();
	if (bind(srv, (struct sockaddr *)&a, sizeof a) != 0 || listen(srv, 2) != 0) {
		close(srv);
		srv = -1;
		return false;
	}
	fcntl(srv, F_SETFL, fcntl(srv, F_GETFL, 0) | O_NONBLOCK);
	snprintf(status, sizeof status, "Waiting for your session...");
	return true;
}

void pair_stop(void)
{
	if (srv >= 0) close(srv);
	srv = -1;
}

void pair_set_status(const char *msg) { snprintf(status, sizeof status, "%s", msg); }

static void send_all(int s, const char *d, size_t n)
{
	while (n) {
		int k = send(s, d, n, 0);
		if (k < 0) {
			if (errno == EAGAIN) { svcSleepThread(2 * 1000 * 1000LL); continue; }
			return;
		}
		d += k;
		n -= k;
	}
}

static void reply(int s, const char *type, const char *body)
{
	char hdr[160];
	int n = snprintf(hdr, sizeof hdr, "HTTP/1.1 200 OK\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %u\r\n"
	                 "Cache-Control: no-store\r\nConnection: close\r\n\r\n", type, (unsigned)strlen(body));
	send_all(s, hdr, n);
	send_all(s, body, strlen(body));
}

static int hexv(int c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static void url_decode(const char *s, char *out, size_t cap)
{
	size_t o = 0;
	for (; *s && *s != '&' && o + 1 < cap; s++) {
		if (*s == '+') out[o++] = ' ';
		else if (*s == '%' && hexv(s[1]) >= 0 && hexv(s[2]) >= 0) { out[o++] = hexv(s[1]) * 16 + hexv(s[2]); s += 2; }
		else out[o++] = *s;
	}
	out[o] = 0;
}

// Normalizes what people paste: strips "cookie:" prefixes, newlines and surrounding spaces.
static void tidy(char *s)
{
	char *p = s;
	while (*p == ' ' || *p == '\r' || *p == '\n' || *p == '\t') p++;
	if (!strncasecmp(p, "cookie:", 7)) p += 7;
	size_t o = 0;
	for (; *p; p++) {
		if (*p == '\r' || *p == '\n' || *p == '\t') continue;
		if (*p == ' ' && (o == 0 || s[o - 1] == ' ')) continue;
		s[o++] = *p;
	}
	while (o && (s[o - 1] == ' ' || s[o - 1] == ';')) o--;
	s[o] = 0;
}

bool pair_poll(char *out, size_t cap)
{
	if (srv < 0) return false;
	struct sockaddr_in ca;
	socklen_t cl = sizeof ca;
	int c = accept(srv, (struct sockaddr *)&ca, &cl);
	if (c < 0) return false;
	fcntl(c, F_SETFL, fcntl(c, F_GETFL, 0) | O_NONBLOCK);

	static char req[16384];
	size_t len = 0;
	int need = -1;
	u64 t0 = osGetTime();
	while (len + 1 < sizeof req && osGetTime() - t0 < 3000) {
		int k = recv(c, req + len, sizeof req - 1 - len, 0);
		if (k > 0) {
			len += k;
			req[len] = 0;
			char *e = strstr(req, "\r\n\r\n");
			if (e && need < 0) {
				char *cl_h = strcasestr(req, "\ncontent-length:");
				need = (int)(e + 4 - req) + (cl_h && cl_h < e ? atoi(cl_h + 16) : 0);
			}
			if (need >= 0 && (int)len >= need) break;
		} else if (k == 0) {
			break;
		} else if (errno == EAGAIN || errno == EWOULDBLOCK) {
			svcSleepThread(5 * 1000 * 1000LL);
		} else {
			break;
		}
	}
	req[len] = 0;

	bool got = false;
	static char page[8192];
	if (!strncmp(req, "POST /pair", 10)) {
		char *body = strstr(req, "\r\n\r\n");
		char *v = body ? strstr(body, "cookie=") : NULL;
		if (v) {
			url_decode(v + 7, out, cap);
			tidy(out);
			got = out[0] != 0 && strchr(out, '=') != NULL;
		}
		snprintf(status, sizeof status, got ? "Checking your session on the 3DS..." :
		         "<span class=bad>That doesn't look like a cookie (expected name=value pairs).</span>");
		snprintf(page, sizeof page, "%s" "%s" "%s", PAGE_HEAD, "", "");
		size_t n = strlen(page);
		snprintf(page + n, sizeof page - n, PAGE_SENT, status);
		n = strlen(page);
		snprintf(page + n, sizeof page - n, "%s", PAGE_TAIL);
		reply(c, "text/html", page);
	} else if (!strncmp(req, "GET /status", 11)) {
		reply(c, "text/plain", status);
	} else {
		snprintf(page, sizeof page, "%s%s%s", PAGE_HEAD, PAGE_FORM, PAGE_TAIL);
		reply(c, "text/html", page);
	}
	close(c);
	return got;
}
