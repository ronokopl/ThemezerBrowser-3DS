#pragma once
// Drawing helpers shared by the screens (Themezer-like dark stone + emerald look).
#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include "image.h"

extern u32 C_BG, C_BG2, C_CARD, C_CARD2, C_LINE, C_TEXT, C_DIM, C_DIM2, C_GREEN, C_GREEN_D, C_GREEN_L,
	C_PINK, C_PURPLE, C_RED, C_AMBER, C_SHADE, C_WHITE_A;
extern float g_time;

// 3DS system-font button glyphs
#define G_A "\xEE\x80\x80"
#define G_B "\xEE\x80\x81"
#define G_X "\xEE\x80\x82"
#define G_Y "\xEE\x80\x83"
#define G_L "\xEE\x80\x84"
#define G_R "\xEE\x80\x85"
#define G_DPAD "\xEE\x80\x86"

void ui_init(void);
// App color themes (accent + tinted neutrals)
extern u32 P_BG, P_CARD, P_ACC, P_ACC_HI, P_ACC_L, P_ACC_DARK, P_ACC_DD, P_GLOW;   // raw 0xRRGGBB for rgba()
extern int g_ui_theme;
extern const int UI_THEME_COUNT;
void ui_set_theme(int t);
const char *ui_theme_name(int t);
u32 ui_theme_accent(int t);
void ui_exit(void);
void ui_begin_frame(void);   // clears the text buffer

u32 rgba(u32 rgb, u8 a);
u32 mix_col(u32 a, u32 b, float t);

void text(float x, float y, float s, u32 col, u32 flags, const char *str);
float text_w(float s, const char *str);
void text_fit(float x, float y, float s, u32 col, u32 flags, float maxw, const char *str);
// Word-wrapped text clipped to max_lines; returns lines used.
int text_wrap(float x, float y, float s, u32 col, float maxw, int max_lines, const char *str);
int text_wrap_ex(float x, float y, float s, u32 col, float maxw, int max_lines, int skip, const char *str);

void rect(float x, float y, float w, float h, u32 c);
void rect_grad_v(float x, float y, float w, float h, u32 top, u32 bot);
void rect_grad_h(float x, float y, float w, float h, u32 left, u32 right);
void rrect(float x, float y, float w, float h, float r, u32 c);
void routline(float x, float y, float w, float h, float r, float t, u32 c);
void rframe(float x, float y, float w, float h, float r, float t, u32 c, u32 inner);
void circle(float x, float y, float r, u32 c);
void rrect2(float x, float y, float w, float h, float r, u32 c0, u32 c1); // vertical gradient
void ring(float x, float y, float r, float t, u32 c);
void line(float x0, float y0, float x1, float y1, float t, u32 c);

void spinner(float x, float y, float r, u32 c);
void background(float w, float h);
void logo(float x, float y, float s);

// icons (drawn, centred on x,y, size s)
enum { I_DOWNLOAD, I_HEART, I_HEART_O, I_MUSIC, I_SEARCH, I_FILTER, I_MENU, I_PLAY, I_STOP, I_CHECK, I_FULL, I_BACK,
	I_LIST, I_USER, I_STAR, I_SOUND, I_EXIT, I_TRASH, I_X, I_CLOCK, I_BADGE, I_INFO, I_LINK };
void icon(int id, float x, float y, float s, u32 c);

typedef struct { float x, y, w, h; } Rect;
bool hit(Rect r, touchPosition t);
// Pill button; style 0 = normal, 1 = primary (green), 2 = active outline, 3 = disabled, 4 = danger
void button(Rect r, int ic, const char *label, int style);
void chip(float x, float y, const char *label, u32 bg, u32 fg, float *out_w);
void progress_bar(float x, float y, float w, float h, float frac, u32 fg, bool indeterminate);

// textures
typedef struct { C3D_Tex tex; Tex3DS_SubTexture sub; C2D_Image img; bool ok; float born; } GTex;
void gtex_free(GTex *t);
bool gtex_load(GTex *t, const Pixels *p);
void gtex_draw_fit(const GTex *t, float x, float y, float w, float h, float alpha);
void gtex_draw_cover(const GTex *t, float x, float y, float w, float h);
