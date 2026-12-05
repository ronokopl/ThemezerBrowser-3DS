// Small QR code encoder: byte mode, ECC level M, versions 1-10.
// Follows the structure of the QR Code Model 2 spec (ISO/IEC 18004).
#include "qr.h"
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>

static const int8_t ECC_PER_BLOCK[11] = { 0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26 };
static const int8_t NUM_BLOCKS[11] = { 0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5 };

static int sz;
static uint8_t *M;
static uint8_t F[QR_MAX * QR_MAX]; // function modules

static void put(int x, int y, bool dark) { M[y * QR_MAX + x] = dark; F[y * QR_MAX + x] = 1; }
static bool get(int x, int y) { return M[y * QR_MAX + x]; }

static int raw_modules(int v)
{
	int r = (16 * v + 128) * v + 64;
	if (v >= 2) {
		int na = v / 7 + 2;
		r -= (25 * na - 10) * na - 55;
		if (v >= 7) r -= 36;
	}
	return r;
}

static int align_pos(int v, int *pos)
{
	if (v == 1) return 0;
	int na = v / 7 + 2;
	int step = (v * 4 + na * 2 + 1) / (na * 2 - 2) * 2;
	pos[0] = 6;
	for (int i = na - 1, p = v * 4 + 10; i >= 1; i--, p -= step) pos[i] = p;
	return na;
}

static uint8_t gf_mul(uint8_t x, uint8_t y)
{
	int z = 0;
	for (int i = 7; i >= 0; i--) {
		z = (z << 1) ^ ((z >> 7) * 0x11D);
		z ^= ((y >> i) & 1) * x;
	}
	return (uint8_t)z;
}

static void rs_remainder(const uint8_t *data, int len, int deg, uint8_t *out)
{
	uint8_t div[32] = { 0 };
	div[deg - 1] = 1;
	uint8_t root = 1;
	for (int i = 0; i < deg; i++) {
		for (int j = 0; j < deg; j++) {
			div[j] = gf_mul(div[j], root);
			if (j + 1 < deg) div[j] ^= div[j + 1];
		}
		root = gf_mul(root, 2);
	}
	memset(out, 0, deg);
	for (int i = 0; i < len; i++) {
		uint8_t f = data[i] ^ out[0];
		memmove(out, out + 1, deg - 1);
		out[deg - 1] = 0;
		for (int j = 0; j < deg; j++) out[j] ^= gf_mul(div[j], f);
	}
}

static void draw_format(int mask)
{
	int data = (0 << 3) | mask; // level M = 0b00
	int rem = data;
	for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
	int bits = ((data << 10) | rem) ^ 0x5412;
#define B(i) (((bits) >> (i)) & 1)
	for (int i = 0; i <= 5; i++) put(8, i, B(i));
	put(8, 7, B(6));
	put(8, 8, B(7));
	put(7, 8, B(8));
	for (int i = 9; i < 15; i++) put(14 - i, 8, B(i));
	for (int i = 0; i < 8; i++) put(sz - 1 - i, 8, B(i));
	for (int i = 8; i < 15; i++) put(8, sz - 15 + i, B(i));
	put(8, sz - 8, 1);
#undef B
}

static void draw_functions(int v)
{
	for (int i = 0; i < sz; i++) { put(6, i, i % 2 == 0); put(i, 6, i % 2 == 0); }
	int fc[3][2] = { { 3, 3 }, { sz - 4, 3 }, { 3, sz - 4 } };
	for (int f = 0; f < 3; f++)
		for (int dy = -4; dy <= 4; dy++)
			for (int dx = -4; dx <= 4; dx++) {
				int x = fc[f][0] + dx, y = fc[f][1] + dy;
				if (x < 0 || y < 0 || x >= sz || y >= sz) continue;
				int d = dx < 0 ? -dx : dx, e = dy < 0 ? -dy : dy;
				if (e > d) d = e;
				put(x, y, d != 2 && d != 4);
			}
	int ap[8], na = align_pos(v, ap);
	for (int i = 0; i < na; i++)
		for (int j = 0; j < na; j++) {
			if ((i == 0 && j == 0) || (i == 0 && j == na - 1) || (i == na - 1 && j == 0)) continue;
			for (int dy = -2; dy <= 2; dy++)
				for (int dx = -2; dx <= 2; dx++) {
					int d = dx < 0 ? -dx : dx, e = dy < 0 ? -dy : dy;
					if (e > d) d = e;
					put(ap[i] + dx, ap[j] + dy, d != 1);
				}
		}
	draw_format(0); // reserve; redrawn with the real mask later
	if (v >= 7) {
		int rem = v;
		for (int i = 0; i < 12; i++) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
		long bits = ((long)v << 12) | rem;
		for (int i = 0; i < 18; i++) {
			bool b = (bits >> i) & 1;
			int a = sz - 11 + i % 3, c = i / 3;
			put(a, c, b);
			put(c, a, b);
		}
	}
}

static bool mask_bit(int m, int x, int y)
{
	switch (m) {
	case 0: return (x + y) % 2 == 0;
	case 1: return y % 2 == 0;
	case 2: return x % 3 == 0;
	case 3: return (x + y) % 3 == 0;
	case 4: return (x / 3 + y / 2) % 2 == 0;
	case 5: return x * y % 2 + x * y % 3 == 0;
	case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
	default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
	}
}

static void apply_mask(int m)
{
	for (int y = 0; y < sz; y++)
		for (int x = 0; x < sz; x++)
			if (!F[y * QR_MAX + x] && mask_bit(m, x, y)) M[y * QR_MAX + x] ^= 1;
}

// simplified penalty: runs, 2x2 blocks, finder-like patterns, dark balance
static long penalty(void)
{
	long p = 0;
	for (int pass = 0; pass < 2; pass++)
		for (int a = 0; a < sz; a++) {
			int run = 0; bool col = 0;
			unsigned hist = 0;
			for (int b = 0; b < sz; b++) {
				bool c = pass ? get(a, b) : get(b, a);
				if (b && c == col) run++;
				else { if (run >= 5) p += run - 2; run = 1; col = c; }
				hist = ((hist << 1) | c) & 0x7FF;
				if (b >= 10 && (hist == 0x5D || hist == 0x5D0)) p += 40; // 1011101 with 4 light on one side
			}
			if (run >= 5) p += run - 2;
		}
	int dark = 0;
	for (int y = 0; y < sz; y++)
		for (int x = 0; x < sz; x++) {
			bool c = get(x, y);
			dark += c;
			if (x + 1 < sz && y + 1 < sz && c == get(x + 1, y) && c == get(x, y + 1) && c == get(x + 1, y + 1)) p += 3;
		}
	int total = sz * sz;
	int k = (abs(dark * 20 - total * 10) + total - 1) / total - 1;
	if (k > 0) p += k * 10;
	return p;
}

int qr_encode(const char *text, uint8_t *mod)
{
	int len = (int)strlen(text);
	int v;
	int dcw = 0;
	for (v = 1; v <= 10; v++) {
		dcw = raw_modules(v) / 8 - ECC_PER_BLOCK[v] * NUM_BLOCKS[v];
		int cc = v < 10 ? 8 : 16;
		if (4 + cc + len * 8 <= dcw * 8) break;
	}
	if (v > 10) return 0;
	sz = v * 4 + 17;
	M = mod;
	memset(M, 0, QR_MAX * QR_MAX);
	memset(F, 0, sizeof F);

	// data bits
	uint8_t data[400] = { 0 };
	int bit = 0;
#define PUSH(val, n) do { for (int _i = (n) - 1; _i >= 0; _i--, bit++) if (((val) >> _i) & 1) data[bit >> 3] |= 0x80 >> (bit & 7); } while (0)
	PUSH(4, 4);
	PUSH(len, v < 10 ? 8 : 16);
	for (int i = 0; i < len; i++) PUSH((uint8_t)text[i], 8);
	int cap = dcw * 8;
	int term = cap - bit < 4 ? cap - bit : 4;
	bit += term;
	bit = (bit + 7) & ~7;
	for (uint8_t pad = 0xEC; bit < cap; pad ^= 0xEC ^ 0x11) PUSH(pad, 8);
#undef PUSH

	// split into blocks, add ECC, interleave
	int nb = NUM_BLOCKS[v], ecl = ECC_PER_BLOCK[v];
	int raw = raw_modules(v) / 8;
	int nshort = nb - raw % nb, shortlen = raw / nb;
	uint8_t blocks[5][120];
	for (int i = 0, k = 0; i < nb; i++) {
		int dl = shortlen - ecl + (i < nshort ? 0 : 1);
		memset(blocks[i], 0, sizeof blocks[i]);
		memcpy(blocks[i], data + k, dl);
		k += dl;
		uint8_t ecc[32];
		rs_remainder(data + k - dl, dl, ecl, ecc);
		// short blocks keep a gap so the ECC lines up with the long blocks
		memcpy(blocks[i] + shortlen + 1 - ecl, ecc, ecl);
	}
	uint8_t all[400];
	int n = 0;
	for (int i = 0; i < shortlen + 1; i++)
		for (int j = 0; j < nb; j++)
			if (i != shortlen - ecl || j >= nshort) all[n++] = blocks[j][i];

	draw_functions(v);

	// zigzag placement
	int i = 0;
	for (int right = sz - 1; right >= 1; right -= 2) {
		if (right == 6) right = 5;
		for (int vert = 0; vert < sz; vert++)
			for (int j = 0; j < 2; j++) {
				int x = right - j;
				bool up = ((right + 1) & 2) == 0;
				int y = up ? sz - 1 - vert : vert;
				if (!F[y * QR_MAX + x] && i < n * 8) {
					M[y * QR_MAX + x] = (all[i >> 3] >> (7 - (i & 7))) & 1;
					i++;
				}
			}
	}

	// choose the mask with the lowest penalty
	int best = 0;
	long bestp = -1;
	for (int m = 0; m < 8; m++) {
		apply_mask(m);
		draw_format(m);
		long p = penalty();
		if (bestp < 0 || p < bestp) { bestp = p; best = m; }
		apply_mask(m);
	}
	apply_mask(best);
	draw_format(best);
	return sz;
}
