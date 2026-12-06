#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

u32 C_BG, C_BG2, C_CARD, C_CARD2, C_LINE, C_TEXT, C_DIM, C_DIM2, C_GREEN, C_GREEN_D, C_GREEN_L,
	C_PINK, C_PURPLE, C_RED, C_AMBER, C_SHADE, C_WHITE_A;
float g_time;
static C2D_TextBuf tb, tbm;    // tbm: scratch buffer for measuring

u32 rgba(u32 rgb, u8 a) { return C2D_Color32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, a); }

u32 mix_col(u32 a, u32 b, float t)
{
	if (t <= 0) return a;
	if (t >= 1) return b;
	u32 r = 0;
	for (int s = 0; s < 32; s += 8) {
		float x = ((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t;
		r |= ((u32)(x + 0.5f) & 255) << s;
	}
	return r;
}

u32 P_BG, P_CARD, P_ACC, P_ACC_HI, P_ACC_L, P_ACC_DARK, P_ACC_DD, P_GLOW;
int g_ui_theme;

typedef struct { const char *name; u32 bg, bg2, card, card2, line, dim, dim2, acc, accl; } Palette;
static const Palette PAL[] = {
	{ "Themezer",  0x0c0a09, 0x161311, 0x1c1917, 0x292524, 0x44403c, 0xa8a29e, 0x78716c, 0x0ab379, 0x34d399 },
	{ "Ocean",     0x07131c, 0x0c1c28, 0x102433, 0x183447, 0x2b4b63, 0x9fb7c9, 0x6b8599, 0x0ea5e9, 0x7dd3fc },
	{ "Sakura",    0x1a0b12, 0x22101a, 0x2a1320, 0x3a1c2d, 0x5a3247, 0xd0a5b8, 0x9a7284, 0xec4899, 0xf9a8d4 },
	{ "Grape",     0x120b1f, 0x1a1029, 0x211534, 0x2f1f48, 0x4a3570, 0xb9a7d6, 0x8574a6, 0x8b5cf6, 0xc4b5fd },
	{ "Sunset",    0x1a0f08, 0x24150b, 0x2b1a0e, 0x3d2614, 0x603e22, 0xd6b69c, 0x9c7e66, 0xf97316, 0xfdba74 },
	{ "Crimson",   0x140909, 0x1d0d0d, 0x241010, 0x351717, 0x5a2626, 0xcfa3a3, 0x946b6b, 0xe11d48, 0xfda4af },
	{ "Gold",      0x14110a, 0x1c180d, 0x221d10, 0x332b17, 0x574a26, 0xd1c49a, 0x958a66, 0xeab308, 0xfde047 },
	{ "Game Boy",  0x0f1a0f, 0x142214, 0x1a2b1a, 0x243b24, 0x3b5c3b, 0xa8c49a, 0x6f8f65, 0x8bac0f, 0xc4e05a },
	{ "Midnight",  0x0a0a0f, 0x111118, 0x17171f, 0x22222d, 0x3a3a4a, 0xa5a5b8, 0x70707f, 0x6366f1, 0xa5b4fc },
};
const int UI_THEME_COUNT = sizeof PAL / sizeof PAL[0];
const char *ui_theme_name(int t) { return PAL[(t % UI_THEME_COUNT + UI_THEME_COUNT) % UI_THEME_COUNT].name; }
u32 ui_theme_accent(int t) { return rgba(PAL[(t % UI_THEME_COUNT + UI_THEME_COUNT) % UI_THEME_COUNT].acc, 255); }

static u32 mix_rgb(u32 a, u32 b, float t)
{
	u32 r = 0;
	for (int s = 0; s < 24; s += 8) {
		float x = ((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t;
		r |= ((u32)(x + 0.5f) & 255) << s;
	}
	return r;
}

void ui_set_theme(int t)
{
	t = (t % UI_THEME_COUNT + UI_THEME_COUNT) % UI_THEME_COUNT;
	g_ui_theme = t;
	const Palette *p = &PAL[t];
	P_BG = p->bg;
	P_CARD = p->card;
	P_ACC = p->acc;
	P_ACC_L = p->accl;
	P_ACC_HI = mix_rgb(p->acc, 0xffffff, 0.12f);
	P_ACC_DARK = mix_rgb(p->acc, p->bg, 0.72f);
	P_ACC_DD = mix_rgb(p->acc, p->bg, 0.6f);
	P_GLOW = mix_rgb(p->acc, p->bg, 0.85f);
	C_BG = rgba(p->bg, 255);
	C_BG2 = rgba(p->bg2, 255);
	C_CARD = rgba(p->card, 255);
	C_CARD2 = rgba(p->card2, 255);
	C_LINE = rgba(p->line, 255);
	C_TEXT = rgba(0xfafaf9, 255);
	C_DIM = rgba(p->dim, 255);
	C_DIM2 = rgba(p->dim2, 255);
	C_GREEN = rgba(p->acc, 255);
	C_GREEN_D = rgba(mix_rgb(p->acc, 0, 0.3f), 255);
	C_GREEN_L = rgba(p->accl, 255);
}

void ui_init(void)
{
	tb = C2D_TextBufNew(12288);
	tbm = C2D_TextBufNew(2048);
	C_PINK = rgba(0xec4899, 255);
	C_PURPLE = rgba(0x8b5cf6, 255);
	C_RED = rgba(0xef4444, 255);
	C_AMBER = rgba(0xf59e0b, 255);
	C_SHADE = rgba(0x000000, 0xb8);
	C_WHITE_A = rgba(0xffffff, 0x18);
	ui_set_theme(g_ui_theme);
}

void ui_exit(void) { C2D_TextBufDelete(tb); C2D_TextBufDelete(tbm); }
void ui_begin_frame(void) { C2D_TextBufClear(tb); }

// ---------------------------------------------------------------- text
void text(float x, float y, float s, u32 col, u32 flags, const char *str)
{
	C2D_Text t;
	C2D_TextParse(&t, tb, str);
	C2D_TextOptimize(&t);
	C2D_DrawText(&t, C2D_WithColor | flags, x, y, 0.5f, s, s, col);
}

float text_w(float s, const char *str)
{
	// measuring only: its own buffer, emptied every time, so word wrapping long text can't use up the
	// frame's text buffer (that made later text, e.g. the bottom screen, vanish)
	C2D_Text t;
	float w, h;
	C2D_TextBufClear(tbm);
	C2D_TextParse(&t, tbm, str);
	C2D_TextGetDimensions(&t, s, s, &w, &h);
	return w;
}

void text_fit(float x, float y, float s, u32 col, u32 flags, float maxw, const char *str)
{
	char buf[200];
	snprintf(buf, sizeof buf, "%s", str);
	if (text_w(s, buf) > maxw) {
		size_t n = strlen(buf);
		while (n > 1) {
			do { n--; } while (n > 1 && ((unsigned char)buf[n] & 0xC0) == 0x80);
			buf[n] = 0;
			char tmp[208];
			snprintf(tmp, sizeof tmp, "%s...", buf);
			if (text_w(s, tmp) <= maxw) { strcpy(buf, tmp); break; }
		}
	}
	text(x, y, s, col, flags, buf);
}

// Greedy word wrap; "\n" starts a new line. Skips the first `skip` lines (for scrolling), draws at most
// max_lines (the last gets "..." when text is left over) and returns the total number of lines.
int text_wrap_ex(float x, float y, float s, u32 col, float maxw, int max_lines, int skip, const char *str)
{
	char line_buf[256];
	const char *p = str;
	int lines = 0;
	float lh = 30 * s;
	while (*p) {
		while (*p == ' ') p++;
		if (!*p) break;
		size_t best = 0, i = 0;
		bool hard = false;
		while (p[i] && p[i] != '\n') {
			size_t j = i;
			while (p[j] && p[j] != ' ' && p[j] != '\n') j++;
			if (j >= sizeof line_buf - 4) break;
			memcpy(line_buf, p, j);
			line_buf[j] = 0;
			if (text_w(s, line_buf) > maxw && best) break;
			best = j;
			if (text_w(s, line_buf) > maxw) break; // one very long word: let text_fit cut it
			if (!p[j] || p[j] == '\n') break;
			i = j + 1;
		}
		if (p[best] == '\n') hard = true;
		if (!best && !hard) best = strlen(p) < sizeof line_buf - 4 ? strlen(p) : sizeof line_buf - 4;
		memcpy(line_buf, p, best);
		line_buf[best] = 0;
		int row = lines - skip;
		if (row >= 0 && row < max_lines) {
			bool more = p[best] && p[best + (hard ? 1 : 0)];
			if (row == max_lines - 1 && more) {
				char t[264];
				snprintf(t, sizeof t, "%s...", line_buf);
				text_fit(x, y + row * lh, s, col, 0, maxw, t);
			} else {
				text_fit(x, y + row * lh, s, col, 0, maxw, line_buf);
			}
		}
		lines++;
		p += best;
		if (hard) p++;
	}
	return lines;
}

int text_wrap(float x, float y, float s, u32 col, float maxw, int max_lines, const char *str)
{
	int n = text_wrap_ex(x, y, s, col, maxw, max_lines, 0, str);   // counts every line, draws max_lines
	return n < max_lines ? n : max_lines;
}

// ---------------------------------------------------------------- shapes
void rect(float x, float y, float w, float h, u32 c) { C2D_DrawRectSolid(x, y, 0.5f, w, h, c); }
void rect_grad_v(float x, float y, float w, float h, u32 top, u32 bot) { C2D_DrawRectangle(x, y, 0.5f, w, h, top, top, bot, bot); }
void rect_grad_h(float x, float y, float w, float h, u32 l, u32 r) { C2D_DrawRectangle(x, y, 0.5f, w, h, l, r, l, r); }
void circle(float x, float y, float r, u32 c) { C2D_DrawCircleSolid(x, y, 0.5f, r, c); }

void line(float x0, float y0, float x1, float y1, float t, u32 c)
{
	float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
	if (l < 0.001f) return;
	float nx = -dy / l * t / 2, ny = dx / l * t / 2;
	C2D_DrawTriangle(x0 + nx, y0 + ny, c, x1 + nx, y1 + ny, c, x0 - nx, y0 - ny, c, 0.5f);
	C2D_DrawTriangle(x1 + nx, y1 + ny, c, x1 - nx, y1 - ny, c, x0 - nx, y0 - ny, c, 0.5f);
}

#define RSEG 5
// Rounded rectangle as a triangle fan (no overlaps, so translucent colours blend correctly).
static void rr_points(float x, float y, float w, float h, float r, float *px, float *py)
{
	const float cx[4] = { x + w - r, x + r, x + r, x + w - r }, cy[4] = { y + r, y + r, y + h - r, y + h - r };
	int k = 0;
	for (int c = 0; c < 4; c++) {
		for (int i = 0; i <= RSEG; i++) {
			float a = (c * 90 + i * 90.0f / RSEG) * (float)M_PI / 180;
			px[k] = cx[c] + cosf(a) * r;
			py[k] = cy[c] - sinf(a) * r;
			k++;
		}
	}
}

void rrect2(float x, float y, float w, float h, float r, u32 c0, u32 c1)
{
	if (r > h / 2) r = h / 2;
	if (r > w / 2) r = w / 2;
	if (r < 0.5f) { C2D_DrawRectangle(x, y, 0.5f, w, h, c0, c0, c1, c1); return; }
	float px[4 * (RSEG + 1)], py[4 * (RSEG + 1)];
	rr_points(x, y, w, h, r, px, py);
	int n = 4 * (RSEG + 1);
	float mx = x + w / 2, my = y + h / 2;
	u32 cm = mix_col(c0, c1, 0.5f);
	for (int i = 0; i < n; i++) {
		int j = (i + 1) % n;
		u32 ci = mix_col(c0, c1, (py[i] - y) / h), cj = mix_col(c0, c1, (py[j] - y) / h);
		C2D_DrawTriangle(mx, my, cm, px[i], py[i], ci, px[j], py[j], cj, 0.5f);
	}
}

void rrect(float x, float y, float w, float h, float r, u32 c) { rrect2(x, y, w, h, r, c, c); }

void routline(float x, float y, float w, float h, float r, float t, u32 c)
{
	if (r > h / 2) r = h / 2;
	if (r > w / 2) r = w / 2;
	float ri = r - t > 0 ? r - t : 0;
	float ox[4 * (RSEG + 1)], oy[4 * (RSEG + 1)], ix[4 * (RSEG + 1)], iy[4 * (RSEG + 1)];
	rr_points(x, y, w, h, r, ox, oy);
	rr_points(x + t, y + t, w - 2 * t, h - 2 * t, ri, ix, iy);
	int n = 4 * (RSEG + 1);
	for (int i = 0; i < n; i++) {
		int j = (i + 1) % n;
		C2D_DrawTriangle(ox[i], oy[i], c, ox[j], oy[j], c, ix[i], iy[i], c, 0.5f);
		C2D_DrawTriangle(ox[j], oy[j], c, ix[j], iy[j], c, ix[i], iy[i], c, 0.5f);
	}
}

void rframe(float x, float y, float w, float h, float r, float t, u32 c, u32 inner)
{
	if (inner >> 24) rrect(x + t, y + t, w - 2 * t, h - 2 * t, r - t > 0 ? r - t : 0, inner);
	routline(x, y, w, h, r, t, c);
}

void ring(float x, float y, float r, float t, u32 c)
{
	const int n = 18;
	for (int i = 0; i < n; i++) {
		float a0 = i * 2 * (float)M_PI / n, a1 = (i + 1) * 2 * (float)M_PI / n;
		float ro = r + t / 2, ri = r - t / 2;
		float x0 = x + cosf(a0) * ro, y0 = y + sinf(a0) * ro, x1 = x + cosf(a1) * ro, y1 = y + sinf(a1) * ro;
		float x2 = x + cosf(a0) * ri, y2 = y + sinf(a0) * ri, x3 = x + cosf(a1) * ri, y3 = y + sinf(a1) * ri;
		C2D_DrawTriangle(x0, y0, c, x1, y1, c, x2, y2, c, 0.5f);
		C2D_DrawTriangle(x1, y1, c, x3, y3, c, x2, y2, c, 0.5f);
	}
}

void spinner(float x, float y, float r, u32 c)
{
	for (int i = 0; i < 8; i++) {
		float a = g_time * 7 + i * (float)M_PI / 4;
		u8 al = (u8)(40 + 215 * (i / 7.0f));
		circle(x + cosf(a) * r, y + sinf(a) * r, r * 0.22f, (c & 0x00ffffff) | ((u32)al << 24));
	}
}

void background(float w, float h)
{
	rect(0, 0, w, h, C_BG);
	// the site's soft emerald glow
	float pulse = 0.5f + 0.5f * sinf(g_time * 0.7f);
	rect_grad_v(0, 0, w, h * 0.55f, rgba(P_ACC, (u8)(34 + 14 * pulse)), rgba(P_ACC, 0));
	// drifting motes
	for (int i = 0; i < 9; i++) {
		float sx = fmodf(i * 97.31f + sinf(g_time * 0.3f + i) * 8, w);
		float sy = h - fmodf(g_time * (6 + (i % 4) * 3) + i * 53.7f, h + 20) + 10;
		circle(sx, sy, 1.0f + (i % 3) * 0.6f, rgba(P_ACC_L, 0x30));
	}
}

void logo(float x, float y, float s)
{
	float z = 22 * s;
	rrect2(x, y, z, z, 6 * s, rgba(0xf472b6, 255), rgba(0x7c3aed, 255));
	// little controller mark
	rrect(x + 4 * s, y + 7.5f * s, 14 * s, 8 * s, 4 * s, rgba(0xffffff, 0xf0));
	rect(x + 6.5f * s, y + 10.8f * s, 4 * s, 1.4f * s, rgba(0x7c3aed, 255));
	rect(x + 7.8f * s, y + 9.5f * s, 1.4f * s, 4 * s, rgba(0x7c3aed, 255));
	circle(x + 14.6f * s, y + 10.4f * s, 0.9f * s, rgba(0xdb2777, 255));
	circle(x + 16.2f * s, y + 12.4f * s, 0.9f * s, rgba(0xdb2777, 255));
	float tx = x + z + 5 * s;
	text(tx + 0.5f, y + 1 * s, 0.68f * s, C_TEXT, 0, "Themezer");
	text(tx, y + 1 * s, 0.68f * s, C_TEXT, 0, "Themezer");
}

// ---------------------------------------------------------------- icons
static void heart(float x, float y, float s, u32 c)
{
	float r = s * 0.27f;
	circle(x - r * 0.95f, y - r * 0.55f, r, c);
	circle(x + r * 0.95f, y - r * 0.55f, r, c);
	C2D_DrawTriangle(x - r * 1.9f, y - r * 0.35f, c, x + r * 1.9f, y - r * 0.35f, c, x, y + s * 0.45f, c, 0.5f);
}

void icon(int id, float x, float y, float s, u32 c)
{
	float h = s / 2, t = s * 0.14f;
	if (t < 1.4f) t = 1.4f;
	switch (id) {
	case I_DOWNLOAD:
		line(x, y - h, x, y + h * 0.25f, t, c);
		C2D_DrawTriangle(x - h * 0.6f, y - h * 0.05f, c, x + h * 0.6f, y - h * 0.05f, c, x, y + h * 0.55f, c, 0.5f);
		line(x - h, y + h * 0.85f, x + h, y + h * 0.85f, t, c);
		break;
	case I_HEART: heart(x, y, s, c); break;
	case I_HEART_O: heart(x, y, s, c); heart(x, y - s * 0.02f, s * 0.62f, C_CARD2); break;
	case I_MUSIC:
		circle(x - h * 0.45f, y + h * 0.55f, h * 0.32f, c);
		line(x - h * 0.17f, y + h * 0.55f, x - h * 0.17f, y - h * 0.8f, t, c);
		line(x - h * 0.17f, y - h * 0.8f, x + h * 0.6f, y - h * 0.4f, t * 1.3f, c);
		break;
	case I_SEARCH:
		ring(x - h * 0.2f, y - h * 0.2f, h * 0.55f, t, c);
		line(x + h * 0.2f, y + h * 0.2f, x + h * 0.85f, y + h * 0.85f, t * 1.3f, c);
		break;
	case I_FILTER:
		C2D_DrawTriangle(x - h, y - h * 0.8f, c, x + h, y - h * 0.8f, c, x, y + h * 0.1f, c, 0.5f);
		line(x, y, x, y + h * 0.85f, t * 1.4f, c);
		break;
	case I_MENU: case I_LIST:
		for (int i = -1; i <= 1; i++) {
			if (id == I_LIST) { circle(x - h * 0.8f, y + i * h * 0.6f, t * 0.7f, c); line(x - h * 0.45f, y + i * h * 0.6f, x + h, y + i * h * 0.6f, t, c); }
			else line(x - h, y + i * h * 0.6f, x + h, y + i * h * 0.6f, t, c);
		}
		break;
	case I_PLAY: C2D_DrawTriangle(x - h * 0.6f, y - h * 0.8f, c, x - h * 0.6f, y + h * 0.8f, c, x + h * 0.8f, y, c, 0.5f); break;
	case I_STOP: rect(x - h * 0.65f, y - h * 0.65f, h * 1.3f, h * 1.3f, c); break;
	case I_CHECK:
		line(x - h * 0.8f, y, x - h * 0.2f, y + h * 0.6f, t * 1.3f, c);
		line(x - h * 0.2f, y + h * 0.6f, x + h * 0.85f, y - h * 0.6f, t * 1.3f, c);
		break;
	case I_FULL:
		for (int i = 0; i < 4; i++) {
			float sx = (i & 1) ? 1 : -1, sy = (i & 2) ? 1 : -1;
			line(x + sx * h, y + sy * h, x + sx * h * 0.35f, y + sy * h, t, c);
			line(x + sx * h, y + sy * h, x + sx * h, y + sy * h * 0.35f, t, c);
		}
		break;
	case I_BACK:
		line(x + h * 0.3f, y - h * 0.7f, x - h * 0.4f, y, t * 1.3f, c);
		line(x - h * 0.4f, y, x + h * 0.3f, y + h * 0.7f, t * 1.3f, c);
		break;
	case I_USER:
		circle(x, y - h * 0.35f, h * 0.42f, c);
		rrect(x - h * 0.8f, y + h * 0.15f, h * 1.6f, h * 0.85f, h * 0.4f, c);
		break;
	case I_STAR: {
		float px[10], py[10];
		for (int i = 0; i < 10; i++) {
			float a = -M_PI / 2 + i * M_PI / 5, r = (i & 1) ? h * 0.42f : h;
			px[i] = x + cosf(a) * r; py[i] = y + sinf(a) * r;
		}
		for (int i = 0; i < 10; i++) C2D_DrawTriangle(x, y, c, px[i], py[i], c, px[(i + 1) % 10], py[(i + 1) % 10], c, 0.5f);
		break;
	}
	case I_SOUND:
		rect(x - h, y - h * 0.3f, h * 0.5f, h * 0.6f, c);
		C2D_DrawTriangle(x - h * 0.6f, y - h * 0.3f, c, x - h * 0.6f, y + h * 0.3f, c, x, y - h * 0.8f, c, 0.5f);
		C2D_DrawTriangle(x - h * 0.6f, y + h * 0.3f, c, x, y + h * 0.8f, c, x, y - h * 0.8f, c, 0.5f);
		line(x + h * 0.35f, y - h * 0.35f, x + h * 0.35f, y + h * 0.35f, t, c);
		line(x + h * 0.75f, y - h * 0.65f, x + h * 0.75f, y + h * 0.65f, t, c);
		break;
	case I_EXIT:
		ring(x, y + h * 0.1f, h * 0.7f, t, c);
		rect(x - t * 1.5f, y - h, t * 3, h * 0.7f, C_CARD2);
		line(x, y - h, x, y, t, c);
		break;
	case I_TRASH:
		rect(x - h * 0.6f, y - h * 0.4f, h * 1.2f, h * 1.3f, c);
		line(x - h * 0.9f, y - h * 0.65f, x + h * 0.9f, y - h * 0.65f, t, c);
		rect(x - h * 0.25f, y - h * 0.95f, h * 0.5f, t, c);
		break;
	case I_X:
		line(x - h * 0.7f, y - h * 0.7f, x + h * 0.7f, y + h * 0.7f, t * 1.3f, c);
		line(x + h * 0.7f, y - h * 0.7f, x - h * 0.7f, y + h * 0.7f, t * 1.3f, c);
		break;
	case I_CLOCK:
		ring(x, y, h * 0.8f, t, c);
		line(x, y, x, y - h * 0.5f, t, c);
		line(x, y, x + h * 0.4f, y + h * 0.1f, t, c);
		break;
	case I_BADGE:                          // round badge with a star-ish shine
		ring(x, y - h * 0.1f, h * 0.62f, t, c);
		circle(x, y - h * 0.1f, h * 0.28f, c);
		line(x - h * 0.35f, y + h * 0.4f, x - h * 0.5f, y + h * 0.9f, t, c);
		line(x + h * 0.35f, y + h * 0.4f, x + h * 0.5f, y + h * 0.9f, t, c);
		break;
	case I_INFO:
		ring(x, y, h * 0.85f, t, c);
		circle(x, y - h * 0.4f, t * 0.8f, c);
		line(x, y - h * 0.1f, x, y + h * 0.45f, t, c);
		break;
	case I_LINK:                           // two chain links
		ring(x - h * 0.3f, y + h * 0.3f, h * 0.38f, t, c);
		ring(x + h * 0.3f, y - h * 0.3f, h * 0.38f, t, c);
		line(x - h * 0.15f, y + h * 0.15f, x + h * 0.15f, y - h * 0.15f, t, c);
		break;
	}
}

// ---------------------------------------------------------------- widgets
bool hit(Rect r, touchPosition t) { return t.px >= r.x && t.px < r.x + r.w && t.py >= r.y && t.py < r.y + r.h; }

void button(Rect r, int ic, const char *label, int style)
{
	float rad = r.h / 2 < 12 ? r.h / 2 : 12;
	u32 bg = style == 1 ? C_GREEN : style == 4 ? rgba(0x7f1d1d, 255) : C_CARD2;
	u32 fg = style == 3 ? C_DIM2 : C_TEXT;
	if (style == 1) rrect2(r.x, r.y, r.w, r.h, rad, rgba(P_ACC_HI, 255), C_GREEN_D);
	else rrect(r.x, r.y, r.w, r.h, rad, bg);
	if (style == 2) { rframe(r.x, r.y, r.w, r.h, rad, 1.5f, C_GREEN, rgba(P_GLOW, 255)); fg = C_GREEN_L; }
	float s = r.h >= 34 ? 0.55f : 0.48f;
	float tw = label && label[0] ? text_w(s, label) : 0, iw = ic >= 0 ? r.h * 0.42f : 0, gap = ic >= 0 && tw ? 6 : 0;
	if (tw > r.w - iw - gap - 12) tw = r.w - iw - gap - 12;
	float x0 = r.x + (r.w - (iw + gap + tw)) / 2;
	if (ic >= 0) icon(ic, x0 + iw / 2, r.y + r.h / 2, iw, fg);
	if (tw > 0) text_fit(x0 + iw + gap, r.y + (r.h - 30 * s) / 2 + 1, s, fg, 0, tw + 1, label);
}

void chip(float x, float y, const char *label, u32 bg, u32 fg, float *out_w)
{
	float s = 0.4f, w = text_w(s, label) + 10;
	rrect(x, y, w, 14, 7, bg);
	text(x + 5, y + 1.5f, s, fg, 0, label);
	if (out_w) *out_w = w;
}

void progress_bar(float x, float y, float w, float h, float frac, u32 fg, bool indeterminate)
{
	rrect(x, y, w, h, h / 2, C_CARD2);
	if (indeterminate) {
		float seg = w * 0.3f, p = fmodf(g_time * 0.9f, 1.3f) - 0.3f;
		float sx = x + p * w, ex = sx + seg;
		if (sx < x) sx = x;
		if (ex > x + w) ex = x + w;
		if (ex > sx + 1) rrect(sx, y, ex - sx, h, h / 2, fg);
		return;
	}
	if (frac < 0) frac = 0;
	if (frac > 1) frac = 1;
	if (frac * w >= 1) {
		rrect2(x, y, frac * w < h ? h : frac * w, h, h / 2, mix_col(fg, C_TEXT, 0.25f), fg);
		// moving sheen
		float sx = x + fmodf(g_time * 80, w * frac + 30) - 30;
		if (sx > x && sx + 12 < x + frac * w) rect(sx, y + 1, 12, h - 2, rgba(0xffffff, 0x30));
	}
}

// ---------------------------------------------------------------- textures
void gtex_free(GTex *t)
{
	if (t->ok) C3D_TexDelete(&t->tex);
	t->ok = false;
}

static int pow2(int v) { int p = 8; while (p < v) p <<= 1; return p; }

bool gtex_load(GTex *t, const Pixels *p)
{
	gtex_free(t);
	if (!p->px) return false;
	int tw = pow2(p->w), th = pow2(p->h);
	if (tw > 1024 || th > 1024) return false;
	if (!C3D_TexInit(&t->tex, tw, th, GPU_RGBA8)) return false;
	C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	u32 *dst = t->tex.data;
	memset(dst, 0, t->tex.size);
	for (int y = 0; y < p->h; y++) {
		const u32 *row = p->px + (size_t)y * p->w;
		u32 tile_row = (y >> 3) * (tw >> 3);
		for (int x = 0; x < p->w; x++) {
			u32 m = (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
			dst[((tile_row + (x >> 3)) << 6) + m] = row[x];
		}
	}
	GSPGPU_FlushDataCache(t->tex.data, t->tex.size);
	t->sub = (Tex3DS_SubTexture){ p->w, p->h, 0.0f, 1.0f, (float)p->w / tw, 1.0f - (float)p->h / th };
	t->img.tex = &t->tex;
	t->img.subtex = &t->sub;
	t->ok = true;
	t->born = g_time;
	return true;
}

void gtex_draw_fit(const GTex *t, float x, float y, float w, float h, float alpha)
{
	if (!t->ok) return;
	float s = w / t->sub.width;
	if (h / t->sub.height < s) s = h / t->sub.height;
	float dw = t->sub.width * s, dh = t->sub.height * s;
	C2D_ImageTint tint;
	C2D_AlphaImageTint(&tint, alpha);
	C2D_DrawImageAt(t->img, x + (w - dw) / 2, y + (h - dh) / 2, 0.5f, &tint, s, s);
}

void gtex_draw_cover(const GTex *t, float x, float y, float w, float h)
{
	if (!t->ok) return;
	float sw = t->sub.width, sh = t->sub.height;
	float s = w / sw;
	if (h / sh > s) s = h / sh;
	float cw = w / s, ch = h / s, cx = (sw - cw) / 2, cy = (sh - ch) / 2;
	int tw = t->tex.width, th = t->tex.height;
	Tex3DS_SubTexture sub = { (u16)cw, (u16)ch, cx / tw, 1.0f - cy / th, (cx + cw) / tw, 1.0f - (cy + ch) / th };
	C2D_Image img = { (C3D_Tex *)&t->tex, &sub };
	C2D_DrawImageAt(img, x, y, 0.5f, NULL, w / cw, h / ch);
}
