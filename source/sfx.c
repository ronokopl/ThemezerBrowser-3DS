// UI sounds synthesized at start-up (three selectable styles) + streamed Ogg Vorbis BGM previews.
#include "sfx.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <tremor/ivorbiscodec.h>
#include <tremor/ivorbisfile.h>

#define RATE 22050
#define UI_CH0 0
#define UI_NCH 4
#define BGM_CH 8
#define BGM_BUFS 4
#define BGM_FRAMES 4096

const char *SFX_VARIANT_NAME[SV_COUNT] = { "Chiptune", "Chill synth", "Shop jingle" };

static bool ok, enabled = true;
static int variant = -1;
static s16 *snd[S_COUNT];
static u32 snd_len[S_COUNT];
static ndspWaveBuf ui_wb[UI_NCH];
static int next_ch;

// ---------------------------------------------------------------- synth
typedef struct { float f, t, d, v; } Note; // frequency, start (s), duration (s), velocity

static float midi(int n) { return 440.0f * powf(2.0f, (n - 69) / 12.0f); }

static float osc(int style, float ph, float t, float f)
{
	float x = ph - floorf(ph);
	switch (style) {
	case SV_CHIP: // 25% pulse + a touch of triangle
		return (x < 0.25f ? 0.8f : -0.8f) * 0.7f + (4 * fabsf(x - 0.5f) - 1) * 0.3f;
	case SV_CHILL: // soft sine + detuned sine, slightly breathy
		return sinf(2 * M_PI * x) * 0.75f + sinf(2 * M_PI * (ph * 1.004f)) * 0.25f;
	default: { // marimba-ish FM bell
		float mod = sinf(2 * M_PI * ph * 3.5f) * 2.2f * expf(-t * 18.0f);
		return sinf(2 * M_PI * x + mod) * 0.85f + sinf(2 * M_PI * ph * 2.0f) * 0.15f * expf(-t * 8);
	}
	}
	(void)f;
}

static float env(int style, float t, float d)
{
	switch (style) {
	case SV_CHIP: return t < d ? (t < 0.004f ? t / 0.004f : 1.0f - 0.35f * (t / d)) : expf(-(t - d) * 60);
	case SV_CHILL: {
		float a = t < 0.025f ? t / 0.025f : 1.0f;
		return a * (t < d ? 1.0f - 0.4f * (t / d) : 0.6f * expf(-(t - d) * 9));
	}
	default: return (t < 0.002f ? t / 0.002f : 1.0f) * expf(-t * (5.0f / (d + 0.05f)));
	}
}

static void render(int id, int style, const Note *n, int count, float gain)
{
	float len = 0;
	for (int i = 0; i < count; i++) {
		float tail = style == SV_CHIP ? 0.06f : style == SV_CHILL ? 0.5f : 0.45f;
		if (n[i].t + n[i].d + tail > len) len = n[i].t + n[i].d + tail;
	}
	u32 frames = (u32)(len * RATE) + 1;
	float *mix = calloc(frames, sizeof *mix);
	s16 *out = linearAlloc(frames * 2);
	if (!mix || !out) { free(mix); if (out) linearFree(out); return; }
	for (int i = 0; i < count; i++) {
		u32 s0 = (u32)(n[i].t * RATE);
		float ph = 0;
		for (u32 k = s0; k < frames; k++) {
			float t = (k - s0) / (float)RATE;
			float e = env(style, t, n[i].d);
			if (t > n[i].d && e < 0.001f) break;
			float f = n[i].f;
			if (style == SV_CHIP && id == S_ERROR) f *= 1.0f - 0.25f * t / (n[i].d + 0.01f);
			ph += f / RATE;
			mix[k] += osc(style, ph, t, f) * e * n[i].v;
		}
	}
	// chill: feedback echo for a roomy feel
	if (style == SV_CHILL) {
		u32 dly = RATE * 0.11f;
		for (u32 k = dly; k < frames; k++) mix[k] += mix[k - dly] * 0.32f;
	}
	// one-pole low-pass for the softer styles
	if (style != SV_CHIP) {
		float y = 0, a = style == SV_CHILL ? 0.35f : 0.6f;
		for (u32 k = 0; k < frames; k++) { y += a * (mix[k] - y); mix[k] = y; }
	}
	for (u32 k = 0; k < frames; k++) {
		float v = mix[k] * gain;
		v = v > 1 ? 1 : v < -1 ? -1 : v;
		out[k] = (s16)(v * 26000);
	}
	free(mix);
	DSP_FlushDataCache(out, frames * 2);
	snd[id] = out;
	snd_len[id] = frames;
}

#define R(id, ...) do { Note _n[] = { __VA_ARGS__ }; render(id, v, _n, sizeof _n / sizeof _n[0], g); } while (0)

static void synth_all(int v)
{
	float g = v == SV_CHIP ? 0.30f : v == SV_CHILL ? 0.42f : 0.40f;
	int base = v == SV_CHIP ? 84 : v == SV_CHILL ? 72 : 79; // C6 / C5 / G5
	switch (v) {
	case SV_CHIP:
		R(S_MOVE, { midi(base + 7), 0, 0.018f, 0.5f });
		R(S_SELECT, { midi(base), 0, 0.04f, 0.8f }, { midi(base + 7), 0.045f, 0.06f, 0.8f });
		R(S_BACK, { midi(base + 7), 0, 0.04f, 0.7f }, { midi(base), 0.045f, 0.05f, 0.7f });
		R(S_TAB, { midi(base + 4), 0, 0.03f, 0.7f }, { midi(base + 9), 0.035f, 0.04f, 0.7f });
		R(S_PAGE, { midi(base - 5), 0, 0.03f, 0.6f }, { midi(base + 2), 0.03f, 0.03f, 0.6f }, { midi(base + 7), 0.06f, 0.04f, 0.6f });
		R(S_ERROR, { midi(base - 12), 0, 0.09f, 0.8f }, { midi(base - 13), 0.1f, 0.14f, 0.8f });
		R(S_QUEUE, { midi(base), 0, 0.035f, 0.8f }, { midi(base + 4), 0.04f, 0.035f, 0.8f }, { midi(base + 7), 0.08f, 0.035f, 0.8f }, { midi(base + 12), 0.12f, 0.07f, 0.8f });
		R(S_DONE, { midi(base), 0, 0.06f, 0.8f }, { midi(base + 4), 0.07f, 0.06f, 0.8f }, { midi(base + 7), 0.14f, 0.06f, 0.8f },
		  { midi(base + 12), 0.21f, 0.06f, 0.8f }, { midi(base + 7), 0.28f, 0.05f, 0.7f }, { midi(base + 12), 0.34f, 0.18f, 0.9f });
		R(S_TOGGLE, { midi(base + 12), 0, 0.02f, 0.6f }, { midi(base + 19), 0.022f, 0.03f, 0.6f });
		R(S_OPEN, { midi(base - 5), 0, 0.03f, 0.7f }, { midi(base + 0), 0.03f, 0.03f, 0.7f }, { midi(base + 4), 0.06f, 0.03f, 0.7f }, { midi(base + 7), 0.09f, 0.05f, 0.7f });
		break;
	case SV_CHILL:
		R(S_MOVE, { midi(base + 19), 0, 0.03f, 0.35f });
		R(S_SELECT, { midi(base + 12), 0, 0.08f, 0.7f }, { midi(base + 19), 0.06f, 0.12f, 0.6f });
		R(S_BACK, { midi(base + 19), 0, 0.08f, 0.6f }, { midi(base + 12), 0.06f, 0.12f, 0.6f });
		R(S_TAB, { midi(base + 14), 0, 0.07f, 0.6f }, { midi(base + 21), 0.05f, 0.1f, 0.5f });
		R(S_PAGE, { midi(base + 9), 0, 0.12f, 0.5f }, { midi(base + 16), 0.04f, 0.14f, 0.45f });
		R(S_ERROR, { midi(base + 3), 0, 0.18f, 0.7f }, { midi(base + 2), 0.12f, 0.25f, 0.6f });
		R(S_QUEUE, { midi(base + 12), 0, 0.1f, 0.6f }, { midi(base + 16), 0.07f, 0.1f, 0.6f }, { midi(base + 23), 0.14f, 0.2f, 0.6f });
		R(S_DONE, { midi(base), 0, 0.5f, 0.45f }, { midi(base + 7), 0.0f, 0.5f, 0.35f }, { midi(base + 16), 0.08f, 0.45f, 0.5f },
		  { midi(base + 23), 0.16f, 0.45f, 0.5f }, { midi(base + 26), 0.26f, 0.5f, 0.45f });
		R(S_TOGGLE, { midi(base + 24), 0, 0.05f, 0.4f });
		R(S_OPEN, { midi(base + 7), 0, 0.12f, 0.5f }, { midi(base + 14), 0.05f, 0.14f, 0.5f }, { midi(base + 19), 0.1f, 0.2f, 0.5f });
		break;
	default:
		R(S_MOVE, { midi(base + 5), 0, 0.03f, 0.45f });
		R(S_SELECT, { midi(base), 0, 0.08f, 0.8f }, { midi(base + 9), 0.07f, 0.12f, 0.8f });
		R(S_BACK, { midi(base + 9), 0, 0.08f, 0.7f }, { midi(base + 2), 0.07f, 0.12f, 0.7f });
		R(S_TAB, { midi(base + 4), 0, 0.06f, 0.7f }, { midi(base + 11), 0.06f, 0.08f, 0.7f });
		R(S_PAGE, { midi(base - 3), 0, 0.06f, 0.6f }, { midi(base + 4), 0.06f, 0.06f, 0.6f });
		R(S_ERROR, { midi(base - 6), 0, 0.12f, 0.8f }, { midi(base - 7), 0.12f, 0.2f, 0.8f });
		R(S_QUEUE, { midi(base), 0, 0.07f, 0.8f }, { midi(base + 4), 0.07f, 0.07f, 0.8f }, { midi(base + 9), 0.14f, 0.15f, 0.8f });
		// little swing "ta-da": C E G A  G  C'
		R(S_DONE, { midi(base - 7), 0, 0.09f, 0.8f }, { midi(base - 3), 0.1f, 0.09f, 0.8f }, { midi(base), 0.2f, 0.09f, 0.8f },
		  { midi(base + 2), 0.32f, 0.09f, 0.8f }, { midi(base), 0.42f, 0.09f, 0.7f }, { midi(base + 5), 0.52f, 0.3f, 0.9f },
		  { midi(base - 7), 0.52f, 0.3f, 0.5f });
		R(S_TOGGLE, { midi(base + 12), 0, 0.04f, 0.55f });
		R(S_OPEN, { midi(base - 3), 0, 0.06f, 0.6f }, { midi(base + 2), 0.06f, 0.06f, 0.6f }, { midi(base + 5), 0.12f, 0.12f, 0.7f });
		break;
	}
}

static void free_sounds(void)
{
	for (int i = 0; i < UI_NCH; i++) ndspChnWaveBufClear(UI_CH0 + i);
	for (int i = 0; i < S_COUNT; i++) { if (snd[i]) linearFree(snd[i]); snd[i] = NULL; }
}

void sfx_set_variant(int v)
{
	if (!ok || v == variant || v < 0 || v >= SV_COUNT) return;
	free_sounds();
	variant = v;
	synth_all(v);
}

void sfx_set_enabled(bool on) { enabled = on; }

void sfx_play(int id)
{
	if (!ok || !enabled || id < 0 || id >= S_COUNT || !snd[id]) return;
	int ch = UI_CH0 + next_ch;
	next_ch = (next_ch + 1) % UI_NCH;
	ndspChnWaveBufClear(ch);
	ndspWaveBuf *wb = &ui_wb[ch - UI_CH0];
	memset(wb, 0, sizeof *wb);
	wb->data_vaddr = snd[id];
	wb->nsamples = snd_len[id];
	ndspChnWaveBufAdd(ch, wb);
}

// ---------------------------------------------------------------- BGM preview
static Thread bgm_th;
static volatile bool bgm_run;
static u8 *bgm_data;
static size_t bgm_len, bgm_pos;
static OggVorbis_File vf;
static ndspWaveBuf bwb[BGM_BUFS];
static s16 *bbuf;
static int bgm_chans;
static volatile float level;

static size_t mem_read(void *p, size_t sz, size_t n, void *ds)
{
	(void)ds;
	size_t want = sz * n, left = bgm_len - bgm_pos;
	if (want > left) want = left;
	memcpy(p, bgm_data + bgm_pos, want);
	bgm_pos += want;
	return sz ? want / sz : 0;
}

static int mem_seek(void *ds, ogg_int64_t off, int whence)
{
	(void)ds;
	ogg_int64_t p = whence == SEEK_SET ? off : whence == SEEK_CUR ? (ogg_int64_t)bgm_pos + off : (ogg_int64_t)bgm_len + off;
	if (p < 0 || p > (ogg_int64_t)bgm_len) return -1;
	bgm_pos = (size_t)p;
	return 0;
}

static long mem_tell(void *ds) { (void)ds; return (long)bgm_pos; }
static int mem_close(void *ds) { (void)ds; return 0; }

static bool fill(int i)
{
	char *dst = (char *)(bbuf + (size_t)i * BGM_FRAMES * 2);
	int want = BGM_FRAMES * bgm_chans * 2, got = 0, bs, loops = 0;
	while (got < want && bgm_run) {
		long r = ov_read(&vf, dst + got, want - got, &bs);
		if (r == 0) { if (++loops > 2 || ov_pcm_seek(&vf, 0) != 0) break; continue; }
		if (r < 0) continue; // a hole in the stream: skip it
		got += r;
	}
	if (got <= 0) return false;
	// loudness for the visualizer
	s16 *s = (s16 *)dst;
	int n = got / 2, peak = 0;
	for (int k = 0; k < n; k += 16) { int a = abs(s[k]); if (a > peak) peak = a; }
	level = peak / 32768.0f;
	bwb[i].nsamples = got / (bgm_chans * 2);
	DSP_FlushDataCache(dst, got);
	ndspChnWaveBufAdd(BGM_CH, &bwb[i]);
	return true;
}

static void bgm_thread(void *arg)
{
	(void)arg;
	for (int i = 0; i < BGM_BUFS && bgm_run; i++) fill(i);
	while (bgm_run) {
		for (int i = 0; i < BGM_BUFS; i++)
			if (bwb[i].status == NDSP_WBUF_DONE && bgm_run && !fill(i)) { bgm_run = false; break; }
		svcSleepThread(15 * 1000 * 1000LL);
	}
	level = 0;
}

void bgm_stop(void)
{
	if (bgm_th) {
		bgm_run = false;
		threadJoin(bgm_th, U64_MAX);
		threadFree(bgm_th);
		bgm_th = NULL;
	}
	if (ok) ndspChnWaveBufClear(BGM_CH);
	if (bgm_data) { ov_clear(&vf); free(bgm_data); bgm_data = NULL; }
	if (bbuf) { linearFree(bbuf); bbuf = NULL; }
	level = 0;
}

bool bgm_play(u8 *data, size_t len)
{
	bgm_stop();
	if (!ok || !data) { free(data); return false; }
	bgm_data = data; bgm_len = len; bgm_pos = 0;
	ov_callbacks cb = { mem_read, mem_seek, mem_close, mem_tell };
	// a non-NULL data source: some Tremor builds reject NULL
	if (ov_open_callbacks(&bgm_pos, &vf, NULL, 0, cb) != 0) { free(bgm_data); bgm_data = NULL; return false; }
	vorbis_info *vi = ov_info(&vf, -1);
	bgm_chans = vi->channels >= 2 ? 2 : 1;
	if (vi->channels > 2) { bgm_stop(); return false; }
	bbuf = linearAlloc(BGM_BUFS * BGM_FRAMES * 2 * sizeof(s16));
	if (!bbuf) { bgm_stop(); return false; }
	ndspChnReset(BGM_CH);
	ndspChnSetInterp(BGM_CH, NDSP_INTERP_LINEAR);
	ndspChnSetRate(BGM_CH, vi->rate);
	ndspChnSetFormat(BGM_CH, bgm_chans == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
	float mix[12] = { 0.8f, 0.8f };
	ndspChnSetMix(BGM_CH, mix);
	memset(bwb, 0, sizeof bwb);
	for (int i = 0; i < BGM_BUFS; i++) bwb[i].data_vaddr = bbuf + (size_t)i * BGM_FRAMES * 2;
	bgm_run = true;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	bgm_th = threadCreate(bgm_thread, NULL, 32 * 1024, prio - 1, -2, false);
	if (!bgm_th) { bgm_run = false; bgm_stop(); return false; }
	return true;
}

bool bgm_playing(void) { return bgm_th && bgm_run; }
float bgm_level(void) { return level; }

// ---------------------------------------------------------------- init
bool sfx_init(void)
{
	if (R_FAILED(ndspInit())) return false;
	ok = true;
	ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	for (int i = 0; i < UI_NCH; i++) {
		int ch = UI_CH0 + i;
		ndspChnReset(ch);
		ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
		ndspChnSetRate(ch, RATE);
		ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
		float mix[12] = { 0.9f, 0.9f };
		ndspChnSetMix(ch, mix);
	}
	return true;
}

void sfx_exit(void)
{
	if (!ok) return;
	bgm_stop();
	free_sounds();
	ndspExit();
	ok = false;
}
