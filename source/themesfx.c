#include "themesfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TSFX_CH 10

// Usual slot order used by theme editors; themes with fewer sounds fill the first slots.
const char *TSFX_NAME[TSFX_MAX] = { "Cursor", "Launch app", "Open folder", "Close folder",
	"Frame 1", "Frame 2", "Frame 3", "Open lid" };

typedef struct {
	void *data;        // linear memory
	u32 samples, rate;
	u16 format;        // NDSP_FORMAT_*
	u16 coefs[16];
	ndspAdpcmData adpcm;
} Snd;

static Snd snd[TSFX_MAX];
static int nsnd;
static ndspWaveBuf wb;
static ndspAdpcmData play_ctx;

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return p[0] | p[1] << 8; }

static u8 *lz11(const u8 *src, size_t len, size_t *out_len)
{
	if (len < 4 || src[0] != 0x11) return NULL;
	size_t size = src[1] | src[2] << 8 | src[3] << 16, p = 4;
	if (!size) { if (len < 8) return NULL; size = rd32(src + 4); p = 8; }
	if (size > 8u << 20) return NULL;
	u8 *out = malloc(size);
	if (!out) return NULL;
	size_t o = 0;
	while (o < size && p < len) {
		u8 flags = src[p++];
		for (int b = 0; b < 8 && o < size; b++) {
			if (flags & (0x80 >> b)) {
				if (p + 1 >= len) goto bad;
				u8 b1 = src[p];
				size_t l, disp;
				switch (b1 >> 4) {
				case 0:
					if (p + 2 >= len) goto bad;
					l = (((b1 & 0xF) << 4) | (src[p + 1] >> 4)) + 0x11;
					disp = (((src[p + 1] & 0xF) << 8) | src[p + 2]) + 1;
					p += 3;
					break;
				case 1:
					if (p + 3 >= len) goto bad;
					l = (((b1 & 0xF) << 12) | (src[p + 1] << 4) | (src[p + 2] >> 4)) + 0x111;
					disp = (((src[p + 2] & 0xF) << 8) | src[p + 3]) + 1;
					p += 4;
					break;
				default:
					l = (b1 >> 4) + 1;
					disp = (((b1 & 0xF) << 8) | src[p + 1]) + 1;
					p += 2;
					break;
				}
				if (disp > o) goto bad;
				for (size_t i = 0; i < l && o < size; i++, o++) out[o] = out[o - disp];
			} else {
				out[o++] = src[p++];
			}
		}
	}
	*out_len = o;
	return out;
bad:
	free(out);
	return NULL;
}

// One CWAV -> Snd (first channel only; HOME Menu sounds are short mono effects)
static bool parse_cwav(const u8 *c, size_t len, Snd *s)
{
	if (len < 0x40 || memcmp(c, "CWAV", 4)) return false;
	u32 info = rd32(c + 0x18), data = rd32(c + 0x24);
	if (rd16(c + 0x14) != 0x7000 || rd16(c + 0x20) != 0x7001 || info + 0x24 > len || data + 8 > len) return false;
	const u8 *I = c + info;
	if (memcmp(I, "INFO", 4)) return false;
	u8 enc = I[8];
	u32 rate = rd32(I + 0xC), samples = rd32(I + 0x14);
	u32 nch = rd32(I + 0x1C);
	if (!nch || !rate || !samples || samples > 10 * 48000) return false;
	const u8 *table = I + 0x1C;
	u32 ci = rd32(table + 4 + 4);             // first channel-info ref (type, pad, offset)
	const u8 *C = table + ci;
	if (C + 0x14 > c + len) return false;
	u32 soff = rd32(C + 4);                   // sample data offset (relative to DATA body)
	const u8 *pcm = c + data + 8 + soff;
	size_t bytes;
	memset(s, 0, sizeof *s);
	switch (enc) {
	case 0: s->format = NDSP_FORMAT_MONO_PCM8; bytes = samples; break;
	case 1: s->format = NDSP_FORMAT_MONO_PCM16; bytes = samples * 2; break;
	case 2: {
		s->format = NDSP_FORMAT_MONO_ADPCM;
		bytes = (samples + 13) / 14 * 8;
		u32 aoff = rd32(C + 0xC);             // ADPCM info ref, relative to channel info
		const u8 *A = C + aoff;
		if (A + 0x2E > c + len) return false;
		for (int i = 0; i < 16; i++) s->coefs[i] = rd16(A + i * 2);
		s->adpcm.index = rd16(A + 0x20);
		s->adpcm.history0 = (s16)rd16(A + 0x22);
		s->adpcm.history1 = (s16)rd16(A + 0x24);
		break;
	}
	default: return false;                    // IMA ADPCM: not supported by the DSP directly
	}
	if (pcm + bytes > c + len) return false;
	s->data = linearAlloc(bytes);
	if (!s->data) return false;
	memcpy(s->data, pcm, bytes);
	DSP_FlushDataCache(s->data, bytes);
	s->samples = samples;
	s->rate = rate;
	return true;
}

void tsfx_clear(void)
{
	ndspChnWaveBufClear(TSFX_CH);
	for (int i = 0; i < nsnd; i++) linearFree(snd[i].data);
	nsnd = 0;
}

int tsfx_load(const u8 *body_lz, size_t len, char *err, size_t errlen)
{
	tsfx_clear();
	size_t blen = 0;
	u8 *b = lz11(body_lz, len, &blen);
	if (!b) { snprintf(err, errlen, "Couldn't unpack the theme"); return -1; }
	int r = 0;
	if (blen >= 0xC4 && rd32(b + 0xB8)) {
		u32 size = rd32(b + 0xBC), off = rd32(b + 0xC0);
		if (off < blen && size <= blen - off) {
			const u8 *sec = b + off;
			for (u32 p = 0; p + 0x40 <= size && nsnd < TSFX_MAX; p += 4) {
				if (memcmp(sec + p, "CWAV", 4)) continue;
				u32 fs = rd32(sec + p + 0xC);
				if (fs < 0x40 || fs > size - p) continue;
				if (parse_cwav(sec + p, fs, &snd[nsnd])) nsnd++;
				p += (fs & ~3u) - 4;
			}
		}
	}
	free(b);
	r = nsnd;
	if (!r) snprintf(err, errlen, "This theme has no custom sounds");
	return r;
}

int tsfx_count(void) { return nsnd; }
float tsfx_seconds(int i) { return i >= 0 && i < nsnd ? (float)snd[i].samples / snd[i].rate : 0; }

void tsfx_play(int i)
{
	if (i < 0 || i >= nsnd) return;
	Snd *s = &snd[i];
	ndspChnWaveBufClear(TSFX_CH);
	ndspChnReset(TSFX_CH);
	ndspChnSetInterp(TSFX_CH, NDSP_INTERP_LINEAR);
	ndspChnSetRate(TSFX_CH, s->rate);
	ndspChnSetFormat(TSFX_CH, s->format);
	float mix[12] = { 0.9f, 0.9f };
	ndspChnSetMix(TSFX_CH, mix);
	memset(&wb, 0, sizeof wb);
	if (s->format == NDSP_FORMAT_MONO_ADPCM) {
		ndspChnSetAdpcmCoefs(TSFX_CH, s->coefs);
		play_ctx = s->adpcm;
		wb.adpcm_data = &play_ctx;
	}
	wb.data_vaddr = s->data;
	wb.nsamples = s->samples;
	ndspChnWaveBufAdd(TSFX_CH, &wb);
}
