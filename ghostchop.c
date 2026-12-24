/* SPDX-License-Identifier: MIT – Copyright 2026 Bexx (Piotr Zalewski). Built with the VIBE FM SDK (Apache-2.0).
 *
 * v0.5: a filter on each track that breathes with an LFO in time (FX page, SHIFT + ENC 1-4), granular playback
 *       (SHIFT + F3 per track: a slice becomes a cloud of grains – TAPE page, SHIFT + ENC 1-4: size, density, spray,
 *       scan), RESAMPLE (SHIFT + F1: what GHOST CHOP plays goes back into REC, to chop again) and a new preset,
 *       NOKTA (132, F minor).
 *
 * v0.4: ratchets (SHIFT + ENC 3 on SEQ: 1-4 hits in a step), a pattern chain (SHIFT + ENTER adds the pattern,
 *       SHIFT + RETURN clears it; it follows the bar and the DAW's song position), DUCK (the ghost dips under the
 *       drums, FX page ENC 3), three oldschool rave sources (RAVE BREAK, RAVE STAB, HOOVER) and seven new
 *       presets: DUBPLATE 140, SPEED GARAGE, DEEP 2-STEP, ROLLER, RAVE 92, HOOVER DIVE, WAREHOUSE.
 *
 * GHOST CHOP – a two-track sample chopper for night-bus garage: a 2-step break and a ghost vocal, cut into slices,
 * played from the pads, the keys and a 16-step sequencer, smeared through tape wobble, blur, vinyl crackle, rain and
 * a long dark reverb.
 *
 *   A track (DRUMS / GHOST) · B preset · DATA the pattern (1-4)
 *   SHIFT + B: start page = step through the slices (each one plays) · other pages = the track's source
 *   K1 SOUND · K2 SLICE · K3 TAPE · K4 GROOVE · K5 FX · K6 SEQ     RETURN: the start page
 *   F1 REC (IN 1 into the REC source; SHIFT: RESAMPLE) · F2 CHOP 8/16 · F3 REV slice (SHIFT: GRAINS) · F4 HALF time · F5 FREEZE (hold) · F6 RAND (SHIFT: CLEAR)
 *   PADS: slices (SHIFT: select) · KEYS: the selected slice, chromatic · notes 36-51 over MIDI: slices 1-16
 *
 * All sounds are made by the firmware itself at start (no samples bundled). Everything works without pads and keys.
 */
#include "vibe.h"
#include "vibe_dsp.h"
#include "vibe_gfx.h"

void *memset(void *d, int c, size_t n);   /* the SDK brings it (no libc) */

/* Two flows (a must): vibe_on_audio runs in its own thread. What both sides touch:
 *  - written by the control flow only (events, draw): the tracks' settings and patterns (bytes / ints), freeze, the note
 *    queue (one writer, one reader), request counters (PLAY, REC) – the audio compares them with what it has done;
 *  - written by the audio only: the step on screen, running, recording state, the REC buffer and its length, the
 *    trigger counters the display flashes on. Nothing else is shared. */
VIBE_PARALLEL_AUDIO

/* ---------------------------------------------------------------------------------------------- the sources ---- */
#define MAXSEC 4.2f
#define MAXF   403200                  /* 4.2 s at 96 kHz */
/* v0.4: three oldschool rave sources after REC (so REC keeps its number in saved projects) */
enum { S_BREAK, S_VOX, S_CHORDS, S_REC, S_RAVEBRK, S_STAB, S_HOOVER, S_COUNT };
static const char *const SRC_NAME[S_COUNT] = { "2-STEP BREAK", "GHOST VOX", "DARK CHORDS", "REC",
  "RAVE BREAK", "RAVE STAB", "HOOVER" };
static float SRC[S_COUNT][MAXF];
static volatile int src_len[S_COUNT];          /* frames; S_REC written by the audio (after a take), the rest at init */
static volatile float src_gain[S_COUNT];       /* control flow: playback gain (REC normalised after a take) */
static volatile float src_ratio[S_COUNT];      /* control flow: the source's rate / ours (a REC saved at another rate) */
static float SR = 48000.0f;

/* ---------------------------------------------------------------------------------------------- the tracks ----- */
#define TRACKS 2
#define STEPS 16
#define PATS 4
static const char *const TRK_NAME[TRACKS] = { "DRUMS", "GHOST" };
static const uint32_t TRK_COL[TRACKS] = { 0xFF8A3D, 0x7FD8FF };
static volatile uint8_t t_src[TRACKS] = { S_BREAK, S_VOX };
static volatile uint8_t t_chop[TRACKS] = { 16, 8 };
static volatile uint8_t t_choke[TRACKS] = { 1, 0 };   /* a new slice cuts the last one (drums) */
static volatile uint8_t s_rev[TRACKS][16];
static volatile int8_t  s_tune[TRACKS][16];
static volatile uint8_t pat[TRACKS][PATS][STEPS];      /* slice + 1, 0 = off */
static volatile int8_t  ptune[TRACKS][PATS][STEPS];
static volatile uint8_t pacc[TRACKS][PATS][STEPS];
static volatile uint8_t pprob[TRACKS][PATS][STEPS];   /* 0..100 */
static volatile uint8_t pratch[TRACKS][PATS][STEPS];  /* v0.4: ratchet – 0/1 one hit, 2-4 hits in the step */
static volatile int cur_pat;
/* v0.4: the pattern chain (song mode) – written by the control flow; the audio picks the bar's pattern from it */
#define CHAIN_MAX 8
static volatile uint8_t chain[CHAIN_MAX];
static volatile int chain_len;
static volatile int play_pat;                           /* audio: the pattern the sequencer plays now */
static int cur_preset;                      /* control flow: the preset chosen last (B) */
static volatile int freeze;

/* ---------------------------------------------------------------------------------------------- parameters ----- */
enum { P_PITCH1, P_PITCH2, P_ATT1, P_ATT2, P_REL1, P_REL2, P_SEND1, P_SEND2,
       P_BLUR, P_CRACKLE, P_RAIN, P_SPACE, P_WOBBLE, P_WRATE, P_SWING, P_TEMPO, P_VOLUME, P_DRIVE,
       P_LVL1, P_LVL2, P_MUTE1, P_MUTE2, P_SELECT, P_HALF, P_REPEAT, P_PRESET, P_DUCK,
       P_CUT1, P_CUT2, P_LFO1, P_LFO2, P_LRATE, P_RES,
       P_GRAIN1, P_GRAIN2, P_GSIZE, P_GDENS, P_GSPRAY, P_GSCAN, P_COUNT };   /* v0.5: the filters, then the grains (new ones at the end: the DAW's old ids stay) */
#define NFAC 15                                 /* v0.4: fifteen factory presets (were eight), then the eight USER slots */
#define NUSR 8
#define K_NOKTA (NFAC + NUSR)                   /* v0.5: NOKTA comes after the USER slots, so old projects keep theirs */
#define NPRE (NFAC + NUSR + 1)
#define IS_USER(k) ((k) >= NFAC && (k) < NFAC + NUSR)
#define FIDX(k) ((k) == K_NOKTA ? NFAC : (k))   /* a factory preset's row in FP */
static const char *const PRE_NAME[NPRE] = { "NIGHT BUS", "SODIUM", "LAST TRAIN", "PIRATE FM", "UNDERPASS 170", "WET CONCRETE", "2AM CHOIR", "INIT",
  "DUBPLATE 140", "SPEED GARAGE", "DEEP 2-STEP", "ROLLER", "RAVE 92", "HOOVER DIVE", "WAREHOUSE",
  "USER 1", "USER 2", "USER 3", "USER 4", "USER 5", "USER 6", "USER 7", "USER 8", "NOKTA" };
static const char *const OFFON[2] = { "OFF", "ON" };
static const char *const TRKS[2] = { "DRUMS", "GHOST" };
static const char *const REPS[4] = { "1/8", "1/16", "1/32", "1/12" };
static const char *const ONOFF[2] = { "OFF", "ON" };
static const char *const LRATES[5] = { "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS" };
static const vibe_param PARAMS[P_COUNT] = {
  { "pitch_1",  "Drums Pitch",   -24, 12, 0,    "st", 0, 0 },
  { "pitch_2",  "Ghost Pitch",   -24, 12, -2,   "st", 0, 0 },
  { "attack_1", "Drums Attack",  0.5f, 500, 1,  "ms", 0, 0 },
  { "attack_2", "Ghost Attack",  0.5f, 500, 30, "ms", 0, 0 },
  { "release_1","Drums Release", 10, 2000, 90,  "ms", 0, 0 },
  { "release_2","Ghost Release", 10, 2000, 700, "ms", 0, 0 },
  { "send_1",   "Drums Space",   0, 1, 0.12f,  "",   0, 0 },
  { "send_2",   "Ghost Space",   0, 1, 0.65f,  "",   0, 0 },
  { "blur",     "Blur",          0, 1, 0.3f,   "",   0, 0 },
  { "crackle",  "Crackle",       0, 1, 0.45f,  "",   0, 0 },
  { "rain",     "Rain",          0, 1, 0.3f,   "",   0, 0 },
  { "space",    "Space Size",    0, 1, 0.7f,   "",   0, 0 },
  { "wobble",   "Wobble",        0, 1, 0.35f,  "",   0, 0 },
  { "wob_rate", "Wobble Rate",   0.1f, 4, 0.6f, "Hz", 0, 0 },
  { "swing",    "Swing",         0, 75, 30,    "%",  0, 0 },
  { "tempo",    "Tempo",         60, 200, 138, "BPM", 0, 0 },
  { "volume",   "Volume",        0, 1, 0.8f,   "",   0, 0 },
  { "drive",    "Drive",         0, 1, 0.3f,   "",   0, 0 },
  { "mix_1_level", "Drums Level", 0, 1, 0.9f,  "",   0, 0 },
  { "mix_2_level", "Ghost Level", 0, 1, 0.55f,  "",   0, 0 },
  { "mix_1_mute",  "Drums Mute",  0, 1, 0,     "",   2, OFFON },
  { "mix_2_mute",  "Ghost Mute",  0, 1, 0,     "",   2, OFFON },
  { "mix_select",  "Track",       1, 2, 1,     "",   2, TRKS },
  { "half",     "Half Time",     0, 1, 0,      "",   2, OFFON },
  { "repeat",   "Freeze Rate",   0, 3, 1,      "",   4, REPS },
  { "preset",   "Preset",        0, NPRE - 1, 0, "",  NPRE, PRE_NAME },
  { "duck",     "Ghost Duck",    0, 1, 0,      "",   0, 0 },            /* v0.4: the ghost ducks under the drums */
  { "cutoff_1", "Drums Cutoff",  0, 1, 1,      "",   0, 0 },            /* v0.5: a low-pass on each track */
  { "cutoff_2", "Ghost Cutoff",  0, 1, 1,      "",   0, 0 },
  { "lfo_1",    "Drums Filter LFO", 0, 1, 0,   "",   0, 0 },            /* how far the LFO opens it */
  { "lfo_2",    "Ghost Filter LFO", 0, 1, 0,   "",   0, 0 },
  { "lfo_rate", "Filter LFO Rate", 0, 4, 2,    "",   5, LRATES },       /* in time with the sequencer / the DAW */
  { "resonance","Filter Resonance", 0, 1, 0.25f, "", 0, 0 },
  { "grain_1",  "Drums Grains",  0, 1, 0,      "",   2, ONOFF },        /* v0.5: granular – a slice becomes a cloud */
  { "grain_2",  "Ghost Grains",  0, 1, 0,      "",   2, ONOFF },
  { "grain_size","Grain Size",   10, 400, 90,  "ms", 0, 0 },
  { "grain_density","Grain Density", 2, 60, 18, "/s", 0, 0 },
  { "grain_spray","Grain Spray", 0, 1, 0.25f,  "",   0, 0 },            /* where in the slice, and a little detune */
  { "grain_scan","Grain Scan",   0, 1, 0.3f,   "",   0, 0 },            /* 0 frozen on the spot, 1 the slice's own speed */
};
static const char *const GROUPS[P_COUNT] = { "DRUMS", "GHOST", "DRUMS", "GHOST", "DRUMS", "GHOST", "DRUMS", "GHOST",
  "TAPE", "DUST", "DUST", "SPACE", "TAPE", "TAPE", "GROOVE", "GROOVE", "OUTPUT", "TAPE",
  "MIXER", "MIXER", "MIXER", "MIXER", "MIXER", "GROOVE", "GROOVE", "PRESET", "MIXER",
  "DRUMS", "GHOST", "DRUMS", "GHOST", "FILTER", "FILTER",
  "DRUMS", "GHOST", "GRAINS", "GRAINS", "GRAINS", "GRAINS" };
static float P(int i) { return vibe_param_get(i); }

/* ---------------------------------------------------------------------------------------------- note queue ----- */
#define QN 64
typedef struct { uint8_t kind, tr, slice, key; int8_t tune; uint8_t rev; float vel; } qmsg;   /* kind 1 trig, 2 off */
static qmsg q[QN];
static volatile uint32_t qw, qr;
static void qpush(int kind, int tr, int slice, int key, int tune, int rev, float vel)
{
  uint32_t w = qw;
  if (w - qr >= QN) return;
  qmsg *m = &q[w % QN];
  m->kind = (uint8_t)kind; m->tr = (uint8_t)tr; m->slice = (uint8_t)slice; m->key = (uint8_t)key;
  m->tune = (int8_t)tune; m->rev = (uint8_t)rev; m->vel = vel;
  VIBE_RELEASE();
  qw = w + 1;
}

/* ---------------------------------------------------------------------------------------------- shared state --- */
static volatile int run_want, run_req, rec_req;        /* control */
static volatile int running, step_now = -1, host_leads; /* audio */
static volatile int rec_state, rec_pos, rec_done, in_seen;   /* audio: 0 idle 1 armed 2 recording */
static volatile int rec_out_want;                       /* v0.5 control: 1 = the next take resamples the output, 0 = IN 1 */
static volatile int rec_out_now;                        /* audio: the take running is a resample */
static volatile int trig_slice[TRACKS] = { -1, -1 }, trig_count[TRACKS];
static volatile float level_meter;

/* ================================================================================================== AUDIO ===== */
#define VOICES 10
typedef struct {
  int on, tr, src, key, stage;           /* stage 1 attack 2 hold 3 release */
  float pos, inc, lo, hi, slice_end, gain, env, att, rel, pan;
  int rev;
  int grain; float gacc, hold, a0, a1;    /* v0.5: a grain voice – its head moves at SCAN, grains spawn from it */
} voice;
#define GRAINS 48
typedef struct { int on, src; float pos, inc, n, len, amp, pan, lo, hi; } grain;
static grain GR[GRAINS]; static int gnext; static uint8_t g_tr[GRAINS], g_vi[GRAINS];
static float g_scan, g_rate, g_len, g_spray, g_norm;   /* set once a block */
static voice V[VOICES];
static int vnext;
static vd_noise an = { 0x1234567u };
static uint32_t rec_req_done;
static int run_done;
static double pos16;
static int last_step = -1;
static int frz_tr = -1, frz_slice, frz_tune, frz_rev, frz_left;
static float frz_vel;
static int rec_target_len;

/* reverb (Freeverb-ish), wobble, filters */
#define CMB 4
static const int CMB_L[CMB] = { 1116, 1188, 1277, 1356 };
static const int ALP_L[2] = { 556, 441 };
static float cmb_buf[2][CMB][4096], alp_buf[2][2][2048], cmb_st[2][CMB];
static int cmb_len[2][CMB], alp_len[2][2], cmb_i[2][CMB], alp_i[2][2];
static float wob_buf[2][8192];
static int wob_i;
static float wob_ph1, wob_ph2;
static vd_svf blur_f[2]; static vd_svf_c blur_c; static float blur_now = -1;
static vd_svf rain_f; static vd_svf_c rain_c;
static float rain_amp = 0.5f, rain_tgt = 0.5f, crk_env[2], drop_env;
static float hiss_lp[2];
/* v0.5: the track filters and their LFO; the output a frame ago (for RESAMPLE) */
static vd_svf flt[TRACKS][2]; static vd_svf_c flt_c[TRACKS]; static int flt_on[TRACKS];
static double lfo_free; static float last_out;

static void voice_start(int tr, int slice, int key, int tune, int rev, float vel)
{
  int src = t_src[tr], len = src_len[src], n = t_chop[tr];
  if (len < 64 || n < 1) return;
  if (slice < 0) slice = 0;
  if (slice >= n) slice %= n;
  if (t_choke[tr]) for (int i = 0; i < VOICES; i++) if (V[i].on && V[i].tr == tr) { V[i].stage = 3; V[i].rel = vd_exp2(-1.4427f / (0.004f * SR)); }
  voice *v = &V[vnext]; vnext = (vnext + 1) % VOICES;
  float a = (float)len * slice / n, b = (float)len * (slice + 1) / n;
  int r = rev ^ (s_rev[tr][slice] & 1);
  float semis = P(tr ? P_PITCH2 : P_PITCH1) + (float)tune + (float)s_tune[tr][slice];
  v->on = 1; v->tr = tr; v->src = src; v->key = key; v->stage = 1; v->rev = r;
  v->inc = vd_exp2(semis / 12.0f) * src_ratio[src];
  v->lo = 0; v->hi = (float)(len - 2);
  v->pos = r ? b - 1 : a; v->slice_end = r ? a : b;
  float lvl = P(tr ? P_LVL2 : P_LVL1);
  v->gain = vel * lvl * src_gain[src];
  v->env = 0;
  v->att = 1.0f / (vd_maxf(0.5f, P(tr ? P_ATT2 : P_ATT1)) * 0.001f * SR);
  v->rel = vd_exp2(-1.4427f / (vd_maxf(10.0f, P(tr ? P_REL2 : P_REL1)) * 0.001f * SR));
  v->pan = tr ? ((vnext & 1) ? -0.25f : 0.25f) : 0.0f;
  v->grain = P(tr ? P_GRAIN2 : P_GRAIN1) > 0.5f; v->gacc = 1.0f; v->a0 = a; v->a1 = b;
  v->hold = (b - a) / vd_maxf(v->inc, 0.01f);           /* a grain voice sounds as long as the slice would */
  trig_slice[tr] = slice; trig_count[tr] = trig_count[tr] + 1;
  frz_tr = tr; frz_slice = slice; frz_tune = tune; frz_rev = rev; frz_vel = vel;
}

static void voice_off(int tr, int key)
{
  for (int i = 0; i < VOICES; i++) if (V[i].on && V[i].tr == tr && V[i].key == key && V[i].stage != 3) V[i].stage = 3;
}

static uint32_t arand(void) { uint32_t x = an.s ? an.s : 0x9E3779B9u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; an.s = x; return x; }

/* v0.4 ratchet: the hits still to come in this step, per track */
static int rat_left[TRACKS], rat_slice[TRACKS], rat_tune[TRACKS];
static double rat_cnt[TRACKS], rat_gap[TRACKS];
static float rat_vel[TRACKS];
static float duck_env;

static void seq_step(int st, int p, double step_frames)
{
  for (int t = 0; t < TRACKS; t++) {
    rat_left[t] = 0;
    int s = pat[t][p][st];
    if (!s) continue;
    if (P(t ? P_MUTE2 : P_MUTE1) > 0.5f) continue;
    if ((int)(arand() % 100) >= pprob[t][p][st]) continue;
    float vel = pacc[t][p][st] ? 1.0f : 0.72f;
    voice_start(t, s - 1, 255, ptune[t][p][st], 0, vel);
    int r = pratch[t][p][st];
    if (r >= 2 && r <= 4) {
      rat_left[t] = r - 1; rat_gap[t] = step_frames / (double)r; rat_cnt[t] = rat_gap[t];
      rat_slice[t] = s - 1; rat_tune[t] = ptune[t][p][st]; rat_vel[t] = vel * 0.82f;
    }
  }
}

void vibe_on_audio(const float *in, float *out_l, float *out_r, int frames)
{
  /* requests from the control flow */
  uint32_t w = qw;
  VIBE_ACQUIRE();
  for (uint32_t k = qr; k != w; k++) {
    qmsg *m = &q[k % QN];
    if (m->kind == 1) voice_start(m->tr, m->slice, m->key, m->tune, m->rev, m->vel);
    else if (m->kind == 2) voice_off(m->tr, m->key);
  }
  VIBE_RELEASE(); qr = w;

  const vibe_transport_info *tp = vibe_transport();
  int host = tp->has && tp->bpm > 0.0f;
  host_leads = host;
  int rq = run_req;
  if (rq != run_done) { VIBE_ACQUIRE(); run_done = rq; running = run_want; pos16 = 0; last_step = -1; }
  float bpm = host ? tp->bpm : P(P_TEMPO);
  int play = host ? tp->playing : running;
  if (host) pos16 = tp->beat * 4.0;
  double per = (double)bpm / 60.0 * 4.0 / (double)SR;      /* 16ths a frame */
  int half = P(P_HALF) > 0.5f;
  double s16 = 1.0 / per;                                   /* frames a 16th */
  double swing = P(P_SWING) / 100.0 * 0.5 * s16 * (half ? 2.0 : 1.0);

  /* REC: armed waits for a bar line while playing; records up to 2 bars (playing) or MAXSEC */
  uint32_t rr = (uint32_t)rec_req;
  if (rr != rec_req_done) {
    rec_req_done = rr;
    if (rec_state == 0) {
      rec_out_now = rec_out_want;
      if (play) { rec_state = 1; rec_target_len = (int)(s16 * 32.0 * (half ? 2 : 1)); }
      else { rec_state = 2; rec_pos = 0; rec_target_len = (int)(MAXSEC * SR); }
    } else if (rec_state == 1) rec_state = 0;
    else { if (rec_pos > (int)(0.1f * SR)) { src_len[S_REC] = rec_pos; rec_done = rec_done + 1; } rec_state = 0; }
    if (rec_target_len > MAXF - 4) rec_target_len = MAXF - 4;
  }

  /* per block: master filter, reverb size */
  float blur = P(P_BLUR);
  if (vd_absf(blur - blur_now) > 0.002f) { blur_now = blur; vd_svf_set(&blur_c, 18000.0f * vd_exp2(-blur * 5.0f), 0.75f, SR); }
  float fb = 0.70f + 0.28f * P(P_SPACE), damp = 0.35f, send1 = P(P_SEND1), send2 = P(P_SEND2);
  float wob = P(P_WOBBLE), wrate = P(P_WRATE), crk = P(P_CRACKLE), rain = P(P_RAIN);
  float duck = P(P_DUCK), duck_rel = vd_exp2(-1.4427f / (0.14f * SR));
  int clen = chain_len; if (clen < 0) clen = 0; if (clen > CHAIN_MAX) clen = CHAIN_MAX;
  double step_frames = s16 * (half ? 2.0 : 1.0);
  /* v0.5: the filters – the LFO runs with the bar (pos16) while playing, freely when stopped */
  {
    int lr = (int)(P(P_LRATE) + 0.5f);
    double bars = lr <= 0 ? 0.25 : lr == 1 ? 0.5 : lr == 2 ? 1.0 : lr == 3 ? 2.0 : 4.0, ph;
    if (play) ph = pos16 / (16.0 * bars);
    else { lfo_free += (double)frames * per / (16.0 * bars); if (lfo_free > 1e6) lfo_free -= 1e6; ph = lfo_free; }
    ph -= (double)(long long)ph;
    float lfo = 0.5f - 0.5f * vd_sin((float)ph + 0.25f);         /* 0 at the bar, fully open half way */
    float q = 0.6f + P(P_RES) * 5.5f;
    for (int t = 0; t < TRACKS; t++) {
      float cut = P(t ? P_CUT2 : P_CUT1), dep = P(t ? P_LFO2 : P_LFO1);
      flt_on[t] = !(cut > 0.995f && dep < 0.005f);
      if (flt_on[t]) vd_svf_set(&flt_c[t], vd_minf(18000.0f, 40.0f * vd_exp2(cut * 9.0f + dep * 5.0f * lfo)), q, SR);
      else { flt[t][0].ic1 = flt[t][0].ic2 = flt[t][1].ic1 = flt[t][1].ic2 = 0; }
    }
  }
  g_scan = P(P_GSCAN); g_rate = P(P_GDENS) / SR; g_len = vd_maxf(64.0f, P(P_GSIZE) * 0.001f * SR); g_spray = P(P_GSPRAY);
  { float ov = P(P_GDENS) * P(P_GSIZE) * 0.001f; g_norm = 1.6f / vd_sqrt(vd_maxf(1.0f, ov)); }   /* overlap: keep the level */
  float drive = 1.0f + P(P_DRIVE) * 3.0f, dnorm = 1.0f / vd_tanh(drive * 0.6f) * 0.6f * 1.4f, vol = P(P_VOLUME);
  int frz = freeze, rep = (int)(P(P_REPEAT) + 0.5f);
  double rep_len = rep == 0 ? s16 * 2 : rep == 1 ? s16 : rep == 2 ? s16 * 0.5 : s16 * 4.0 / 3.0;
  float peak = 0;
  const float *inp = in ? in : vibe_input(0);

  for (int n = 0; n < frames; n++) {
    /* the sequencer */
    if (play) {
      double ph = half ? pos16 * 0.5 : pos16;
      int s = (int)ph; double in16 = (ph - s) * s16 * (half ? 2.0 : 1.0);
      int st = ((s % 16) + 16) % 16;
      int late = (st & 1) ? (int)swing : 0;
      if (st != last_step && in16 >= late) {
        last_step = st; step_now = st;
        int bar = s >= 0 ? s / 16 : (s - 15) / 16;              /* v0.4: the chain follows the bar (and the DAW's song position) */
        int p = cur_pat & 3;
        if (clen > 0) p = chain[((bar % clen) + clen) % clen] & 3;
        play_pat = p;
        if (!frz) seq_step(st, p, step_frames);
        if (rec_state == 1 && st == 0) { rec_state = 2; rec_pos = 0; }
      }
      pos16 += per;
    }
    /* v0.4 ratchet: the rest of the step's hits */
    for (int t = 0; t < TRACKS; t++)
      if (rat_left[t] > 0 && play && !frz) {
        rat_cnt[t] -= 1.0;
        if (rat_cnt[t] <= 0.0) { voice_start(t, rat_slice[t], 255, rat_tune[t], 0, rat_vel[t]); rat_vel[t] *= 0.9f; rat_left[t]--; rat_cnt[t] += rat_gap[t]; }
      } else rat_left[t] = 0;
    /* FREEZE: the last slice again and again */
    if (frz && frz_tr >= 0) {
      if (--frz_left <= 0) { frz_left = (int)rep_len; voice_start(frz_tr, frz_slice, 255, frz_tune, frz_rev, frz_vel); }
    } else frz_left = 0;
    /* recording */
    if (rec_state == 2) {
      float x = rec_out_now ? last_out : (inp ? inp[n] : 0.0f);   /* v0.5: RESAMPLE takes what we play */
      if (inp && !rec_out_now) in_seen = 1;
      SRC[S_REC][rec_pos] = x;
      rec_pos = rec_pos + 1;
      if (rec_pos >= rec_target_len) { src_len[S_REC] = rec_pos; rec_done = rec_done + 1; rec_state = 0; }
    }
    /* the voices */
    float bus[TRACKS][2] = { { 0, 0 }, { 0, 0 } };
    for (int i = 0; i < VOICES; i++) {
      voice *v = &V[i];
      if (!v->on) continue;
      if (v->grain) {                                    /* v0.5: a cloud of grains from around the head */
        if (v->stage == 1) { v->env += v->att; if (v->env >= 1) { v->env = 1; v->stage = 2; } }
        else if (v->stage == 3) { v->env *= v->rel; if (v->env < 0.0002f) { v->on = 0; continue; } }
        if (v->stage < 3) { v->hold -= 1.0f; if (v->hold <= 0) v->stage = 3; }
        float span = v->a1 - v->a0;
        v->pos += (v->rev ? -v->inc : v->inc) * g_scan;
        if (v->pos >= v->a1) v->pos -= span; if (v->pos < v->a0) v->pos += span;   /* the head loops in its slice */
        v->gacc -= g_rate;
        if (v->gacc <= 0) {
          v->gacc += 1.0f;
          grain *g = &GR[gnext]; gnext = (gnext + 1) % GRAINS;
          float rj = (float)(arand() >> 8) * (1.0f / 16777216.0f) - 0.5f, rp = (float)(arand() >> 8) * (1.0f / 16777216.0f) - 0.5f;
          g->on = 1; g->src = v->src; g->len = g_len; g->n = 0;
          g->inc = (v->rev ? -v->inc : v->inc) * vd_exp2(rp * g_spray * 0.3f);   /* a little detune with the spray */
          g->lo = v->lo; g->hi = v->hi;
          g->pos = vd_clamp(v->pos + rj * g_spray * span, v->lo + 1, v->hi - 1);
          g->amp = v->gain * g_norm; g->pan = vd_clamp(v->pan + rp * g_spray * 1.2f, -0.9f, 0.9f);
          g->n = 0; g_tr[gnext ? gnext - 1 : GRAINS - 1] = v->tr; g_vi[gnext ? gnext - 1 : GRAINS - 1] = i;
        }
        continue;
      }
      const float *b = SRC[v->src];
      int ip = (int)v->pos; float fr = v->pos - (float)ip;
      float x = b[ip] + (b[ip + 1] - b[ip]) * fr;
      if (v->stage == 1) { v->env += v->att; if (v->env >= 1) { v->env = 1; v->stage = 2; } }
      else if (v->stage == 3) { v->env *= v->rel; if (v->env < 0.0002f) { v->on = 0; continue; } }
      if (v->rev) { v->pos -= v->inc; if (v->stage < 3 && v->pos <= v->slice_end) v->stage = 3; if (v->pos <= v->lo + 1) { v->on = 0; continue; } }
      else { v->pos += v->inc; if (v->stage < 3 && v->pos >= v->slice_end) v->stage = 3; if (v->pos >= v->hi) { v->on = 0; continue; } }
      float o = x * v->env * v->gain;
      bus[v->tr][0] += o * (1.0f - v->pan); bus[v->tr][1] += o * (1.0f + v->pan);
    }
    for (int k = 0; k < GRAINS; k++) {                 /* v0.5: the grains, each in a smooth window, following its voice's envelope */
      grain *g = &GR[k];
      if (!g->on) continue;
      voice *v = &V[g_vi[k]];
      float u = g->n / g->len; if (u >= 1.0f) { g->on = 0; continue; }
      const float *b = SRC[g->src];
      int ip = (int)g->pos; float fr = g->pos - (float)ip;
      float x = b[ip] + (b[ip + 1] - b[ip]) * fr;
      float w = 4.0f * u * (1.0f - u); w *= w;
      float ev = v->on && v->grain && v->tr == g_tr[k] ? v->env : 0.0f;
      float o = x * w * g->amp * ev;
      bus[g_tr[k]][0] += o * (1.0f - g->pan); bus[g_tr[k]][1] += o * (1.0f + g->pan);
      g->pos += g->inc; g->n += 1.0f;
      if (g->pos <= g->lo + 1 || g->pos >= g->hi) g->on = 0;
    }
    /* v0.5: each track through its filter */
    for (int t = 0; t < TRACKS; t++) if (flt_on[t]) {
      bus[t][0] = vd_svf_tick(&flt[t][0], &flt_c[t], bus[t][0]).lp;
      bus[t][1] = vd_svf_tick(&flt[t][1], &flt_c[t], bus[t][1]).lp;
    }
    /* v0.4 ducking: follow the drums, pull the ghost down under them */
    if (duck > 0.001f) {
      float dlev = vd_maxf(vd_absf(bus[0][0]), vd_absf(bus[0][1]));
      if (dlev > duck_env) duck_env += (dlev - duck_env) * 0.25f; else duck_env *= duck_rel;
      float g = 1.0f - duck * 0.85f * vd_clamp(duck_env * 2.5f, 0, 1);
      bus[1][0] *= g; bus[1][1] *= g;
    } else duck_env = 0;
    float dl = bus[0][0] + bus[1][0], dr = bus[0][1] + bus[1][1];
    float sl = bus[0][0] * send1 + bus[1][0] * send2, sr2 = bus[0][1] * send1 + bus[1][1] * send2;
    /* reverb */
    float wet[2], ins[2] = { sl * 0.03f, sr2 * 0.03f };
    for (int c = 0; c < 2; c++) {
      float acc = 0;
      for (int k = 0; k < CMB; k++) {
        float *bf = cmb_buf[c][k]; int j = cmb_i[c][k];
        float y = bf[j];
        cmb_st[c][k] = y * (1 - damp) + cmb_st[c][k] * damp + 1e-20f;
        bf[j] = ins[c] + cmb_st[c][k] * fb;
        if (++j >= cmb_len[c][k]) j = 0; cmb_i[c][k] = j;
        acc += y;
      }
      for (int k = 0; k < 2; k++) {
        float *bf = alp_buf[c][k]; int j = alp_i[c][k];
        float y = bf[j]; bf[j] = acc + y * 0.5f; acc = y - acc;
        if (++j >= alp_len[c][k]) j = 0; alp_i[c][k] = j;
      }
      wet[c] = acc;
    }
    float ml = dl * 0.8f + wet[0], mr = dr * 0.8f + wet[1];
    /* tape wobble: a moving delay line */
    wob_ph1 += wrate / SR; if (wob_ph1 >= 1) wob_ph1 -= 1;
    wob_ph2 += 6.3f / SR; if (wob_ph2 >= 1) wob_ph2 -= 1;
    float dms = 7.0f + wob * (4.5f * vd_sin(wob_ph1) + 0.6f * vd_sin(wob_ph2));
    float dly = dms * 0.001f * SR;
    wob_buf[0][wob_i] = ml; wob_buf[1][wob_i] = mr;
    float rp = (float)wob_i - dly; if (rp < 0) rp += 8192.0f;
    int r0 = (int)rp; float rf = rp - (float)r0; int r1 = (r0 + 1) & 8191;
    ml = wob_buf[0][r0] + (wob_buf[0][r1] - wob_buf[0][r0]) * rf;
    mr = wob_buf[1][r0] + (wob_buf[1][r1] - wob_buf[1][r0]) * rf;
    wob_i = (wob_i + 1) & 8191;
    /* blur */
    ml = vd_svf_tick(&blur_f[0], &blur_c, ml).lp; mr = vd_svf_tick(&blur_f[1], &blur_c, mr).lp;
    /* dust: vinyl crackle + surface hiss */
    if (crk > 0.001f) {
      if ((arand() & 0xFFFF) < (uint32_t)(65536.0f * (3.0f + 70.0f * crk) / SR)) { int c = arand() & 1; crk_env[c] = 0.05f + 0.6f * vd_absf(vd_noise_next(&an)) * crk; }
      for (int c = 0; c < 2; c++) {
        float nz = vd_noise_next(&an);
        hiss_lp[c] += (nz - hiss_lp[c]) * 0.15f;
        float pop = crk_env[c] * nz; crk_env[c] *= 0.82f;
        float add = pop + hiss_lp[c] * 0.006f * crk;
        if (c) mr += add; else ml += add;
      }
    }
    /* rain: a soft band of noise that breathes, and drops */
    if (rain > 0.001f) {
      if ((arand() & 0xFFFF) < 3) rain_tgt = 0.35f + 0.65f * (float)(arand() & 1023) / 1023.0f;
      rain_amp += (rain_tgt - rain_amp) * 0.00005f;
      float nz = vd_svf_tick(&rain_f, &rain_c, vd_noise_next(&an)).bp;
      if ((arand() & 0xFFFF) < (uint32_t)(65536.0f * 25.0f / SR)) drop_env = 0.3f * (float)(arand() & 255) / 255.0f;
      float drop = drop_env * vd_noise_next(&an); drop_env *= 0.93f;
      float rr2 = (nz * 0.05f * rain_amp + drop * 0.25f) * rain;
      ml += rr2; mr += rr2 * 0.9f + drop * 0.05f * rain;
    }
    /* out */
    float ol = vd_tanh(ml * 0.45f * drive) * dnorm * vol, orr = vd_tanh(mr * 0.45f * drive) * dnorm * vol;
    ol = vd_clamp(ol, -1, 1); orr = vd_clamp(orr, -1, 1);
    out_l[n] = ol; out_r[n] = orr;
    last_out = (ol + orr) * 0.5f;
    float a = vd_absf(ol); if (a > peak) peak = a;
  }
  level_meter = peak > level_meter ? peak : level_meter * 0.92f;
  if (!play) { last_step = -1; step_now = -1; play_pat = cur_pat & 3; }
}

/* ================================================================================================= SOURCES ===== */
static void normalise(float *b, int n, float to)
{
  float m = 0; for (int i = 0; i < n; i++) { float a = vd_absf(b[i]); if (a > m) m = a; }
  if (m > 0) { float g = to / m; for (int i = 0; i < n; i++) b[i] *= g; }
}

/* a 2-step garage break, 2 bars at 138 BPM: kick, snare, rim, hats, shaker (v0.4.1: a fatter kick and snare) */
static void hit(float *b, int n, int at, int kind, float vel)
{
  vd_svf f = { 0, 0 }, f2 = { 0, 0 }; vd_noise nz = { (uint32_t)(at * 7919 + kind * 131 + 1) };
  float ph = 0, ph2 = 0; int len = (int)((kind == 0 ? 0.6f : 0.5f) * SR);
  for (int i = 0; i < len && at + i < n; i++) {
    float t = (float)i / SR, s = 0;
    switch (kind) {
    case 0: { /* kick: a sub body that rings, a punchy pitch drop, a click on top, driven for harmonics */
              float fq = 50.0f + 190.0f * vd_exp2(-t * 38.0f) + 40.0f * vd_exp2(-t * 160.0f);
              ph += fq / SR; if (ph >= 1) ph -= 1;
              float body = vd_sin(ph) * (0.75f * vd_exp2(-t * 6.5f) + 0.35f * vd_exp2(-t * 30.0f));
              float clk = i < 120 ? vd_svf_run(&f, vd_noise_next(&nz), 3200.0f, 1.2f, SR).bp * vd_exp2(-t * 900.0f) * 1.6f : 0;
              s = vd_tanh((body * 1.15f + clk) * 2.1f) * 0.95f; } break;
    case 1: { /* snare: two tuned shells, a wide noise body, a short clap and some sizzle */
              ph += (196.0f + 40.0f * vd_exp2(-t * 60.0f)) / SR; if (ph >= 1) ph -= 1;
              ph2 += 338.0f / SR; if (ph2 >= 1) ph2 -= 1;
              float nzv = vd_noise_next(&nz);
              float shell = (vd_sin(ph) * 0.6f + vd_sin(ph2) * 0.3f) * vd_exp2(-t * 26.0f);
              float body = vd_svf_run(&f, nzv, 1900.0f, 0.6f, SR).bp * vd_exp2(-t * 13.0f) * 1.1f;
              float siz = vd_svf_run(&f2, nzv, 6500.0f, 0.7f, SR).hp * vd_exp2(-t * 20.0f) * 0.35f;
              float tc = t * 1000.0f, clap = 0;
              if (tc < 30.0f) { float u = tc < 10.0f ? tc : (tc < 20.0f ? tc - 10.0f : tc - 20.0f); clap = nzv * vd_exp2(-u * 0.45f) * 0.35f; }
              s = vd_tanh((shell + body + siz + clap) * 1.6f) * 0.85f; } break;
    case 2: s = vd_svf_run(&f, vd_noise_next(&nz), 7500.0f, 0.8f, SR).hp * vd_exp2(-t * 85.0f) * 0.35f; break;
    case 3: s = vd_svf_run(&f, vd_noise_next(&nz), 7000.0f, 0.8f, SR).hp * vd_exp2(-t * 13.0f) * 0.25f; break;
    case 4: s = vd_svf_run(&f, vd_noise_next(&nz), 1750.0f, 6.0f, SR).bp * vd_exp2(-t * 110.0f) * 1.2f; break;
    case 5: s = vd_svf_run(&f, vd_noise_next(&nz), 5200.0f, 1.5f, SR).bp * vd_exp2(-t * 40.0f) * 0.3f; break;
    }
    b[at + i] += s * vel;
  }
}
static void gen_break(float *b, int *len)
{
  float s16 = 60.0f / 138.0f / 4.0f;
  int n = (int)(s16 * 32.0f * SR); if (n > MAXF - 4) n = MAXF - 4;
  memset(b, 0, sizeof(float) * (size_t)n);
  static const uint8_t K[] = { 0, 10, 16, 26, 29 }, SN[] = { 4, 12, 20, 28 }, RIM[] = { 3, 9, 19, 25 };
  for (int i = 0; i < 5; i++) hit(b, n, (int)(K[i] * s16 * SR), 0, i == 4 ? 0.6f : 1.0f);
  for (int i = 0; i < 4; i++) hit(b, n, (int)(SN[i] * s16 * SR), 1, 0.9f);
  hit(b, n, (int)(15 * s16 * SR), 1, 0.25f); hit(b, n, (int)(23 * s16 * SR), 1, 0.3f);
  for (int i = 0; i < 4; i++) hit(b, n, (int)(RIM[i] * s16 * SR), 4, 0.45f);
  for (int i = 2; i < 32; i += 4) hit(b, n, (int)(i * s16 * SR), (i == 14 || i == 30) ? 3 : 2, 0.85f);
  hit(b, n, (int)(7 * s16 * SR), 2, 0.45f); hit(b, n, (int)(23 * s16 * SR), 2, 0.45f);
  for (int i = 1; i < 32; i += 2) hit(b, n, (int)(i * s16 * SR), 5, 0.5f + 0.35f * ((i >> 1) & 1));
  /* the bus: warm top, a little low shelf, glue compression, then tape-ish drive */
  float lp = 0, lo = 0, env = 0;
  float ca = 1.0f - vd_exp2(-1.0f / (0.004f * SR)), cr = 1.0f - vd_exp2(-1.0f / (0.12f * SR));
  float cl = 1.0f - vd_exp2(-6.2832f * 110.0f / SR);
  for (int i = 0; i < n; i++) {
    lp += (b[i] - lp) * 0.72f;
    lo += (lp - lo) * cl;
    float x = lp + lo * 0.6f;
    float a = vd_absf(x); env += (a - env) * (a > env ? ca : cr);
    float g = env > 0.35f ? vd_pow(0.35f / env, 0.6f) : 1.0f;
    b[i] = vd_tanh(x * g * 1.9f);
  }
  normalise(b, n, 0.9f); *len = n;
}

/* a ghost vocal: eight sung syllables through formants */
static void gen_vox(float *b, int *len)
{
  static const float FM[5][3] = { { 370, 950, 2670 }, { 850, 1220, 2810 }, { 610, 1900, 2600 }, { 590, 920, 2710 }, { 310, 2790, 3300 } };
  static const uint8_t VOW[8] = { 0, 1, 2, 3, 1, 4, 0, 1 };
  static const uint8_t NOTE[8] = { 65, 68, 72, 70, 68, 75, 72, 65 };
  int n = (int)(4.0f * SR); if (n > MAXF - 4) n = MAXF - 4;
  int seg = n / 8;
  vd_svf f[3] = { { 0, 0 }, { 0, 0 }, { 0, 0 } }, br = { 0, 0 };
  vd_noise nz = { 99 };
  float ph = 0, tilt = 0, cur[3] = { 370, 950, 2670 }, pitch = 65;
  float glide = vd_coef(0.06f, SR), fglide = vd_coef(0.05f, SR);
  for (int i = 0; i < n; i++) {
    int k = i / seg; if (k > 7) k = 7;
    float t = (float)(i - k * seg) / SR, L = (float)seg / SR;
    float target = (float)NOTE[k];
    if (t > L - 0.1f) target -= 1.5f * (t - (L - 0.1f)) / 0.1f;           /* a sigh at the end */
    pitch = target + (pitch - target) * glide;
    float vib = t > 0.15f ? 0.22f * vd_sin(t * 5.4f) * vd_minf(1, (t - 0.15f) * 4) : 0;
    float f0 = vd_mtof(pitch + vib);
    float dt = f0 / SR; ph += dt; if (ph >= 1) ph -= 1;
    float src = vd_saw(ph, dt);
    tilt += (src - tilt) * 0.25f;
    float breath = vd_svf_run(&br, vd_noise_next(&nz), 2500.0f, 0.6f, SR).bp;
    float exc = tilt + breath * 0.35f;
    float env = vd_minf(1, t / 0.07f) * (t > L - 0.09f ? vd_maxf(0, (L - t) / 0.09f) : 1.0f);
    float o = 0;
    static const float G[3] = { 1.0f, 0.55f, 0.28f }, BW[3] = { 80, 100, 140 };
    for (int j = 0; j < 3; j++) {
      cur[j] = FM[VOW[k]][j] + (cur[j] - FM[VOW[k]][j]) * fglide;
      float qq = cur[j] / BW[j];
      o += vd_svf_run(&f[j], exc, cur[j], qq, SR).bp * G[j] / qq * 3.0f;
    }
    b[i] = o * env;
  }
  normalise(b, n, 0.9f); *len = n;
}

/* dark chords: Fm9 · Dbmaj9 · Bbm9 · Cm7, a second each, slow swells */
static void gen_chords(float *b, int *len)
{
  static const uint8_t CH[4][6] = { { 41, 53, 56, 60, 63, 67 }, { 37, 49, 53, 56, 60, 63 }, { 34, 46, 49, 53, 56, 60 }, { 36, 48, 51, 55, 58, 62 } };
  int n = (int)(4.0f * SR); if (n > MAXF - 4) n = MAXF - 4;
  int seg = n / 4;
  memset(b, 0, sizeof(float) * (size_t)n);
  for (int c = 0; c < 4; c++) {
    int a0 = c * seg, len = seg + (int)(0.25f * SR); if (a0 + len > n) len = n - a0;
    vd_svf f = { 0, 0 };
    for (int v = 0; v < 6; v++) {
      float ph1 = (float)v * 0.13f, ph2 = (float)v * 0.37f, fr = vd_mtof(CH[c][v]);
      float d1 = fr * vd_exp2(0.07f / 12) / SR, d2 = fr * vd_exp2(-0.07f / 12) / SR;
      for (int i = 0; i < len; i++) {
        ph1 += d1; if (ph1 >= 1) ph1 -= 1; ph2 += d2; if (ph2 >= 1) ph2 -= 1;
        b[a0 + i] += (vd_saw(ph1, d1) + vd_saw(ph2, d2)) * (v == 0 ? 0.22f : 0.13f);
      }
    }
    for (int i = 0; i < len; i++) {
      float t = (float)i / SR, L = (float)len / SR;
      float env = vd_minf(1, t / 0.25f) * (t > L - 0.3f ? vd_maxf(0, (L - t) / 0.3f) : 1.0f);
      b[a0 + i] = vd_svf_run(&f, b[a0 + i], 700.0f + 900.0f * env, 0.8f, SR).lp * env;
    }
  }
  normalise(b, n, 0.85f); *len = n;
}

/* v0.4 – RAVE BREAK: a real-drum break (CC0 hits, see rave_break_cc0.h), 2 bars at 140 BPM, 44.1 kHz */
#include "rave_break_cc0.h"
static void gen_ravebreak(float *b, int *len)
{
  int n = RAVE_BREAK_LEN; if (n > MAXF - 4) n = MAXF - 4;
  for (int i = 0; i < n; i++) b[i] = (float)RAVE_BREAK_PCM[i] / 32767.0f;
  *len = n;
}

/* v0.4 – RAVE STAB: eight minor stabs, a half second each – detuned saws and a square, a snapping filter */
static void gen_stab(float *b, int *len)
{
  static const uint8_t ROOT[8] = { 48, 48, 51, 53, 46, 48, 55, 43 };
  static const int8_t IV[4] = { 0, 3, 7, 12 };                       /* a minor triad and its octave */
  int n = (int)(4.0f * SR); if (n > MAXF - 4) n = MAXF - 4;
  int seg = n / 8;
  memset(b, 0, sizeof(float) * (size_t)n);
  for (int c = 0; c < 8; c++) {
    int a0 = c * seg;
    for (int v = 0; v < 4; v++) {
      float fr = vd_mtof((float)(ROOT[c] + IV[v]));
      float d[3] = { fr * vd_exp2(0.1f / 12) / SR, fr * vd_exp2(-0.1f / 12) / SR, fr / SR };
      float ph[3] = { v * 0.21f, v * 0.47f, v * 0.11f };
      for (int i = 0; i < seg; i++) {
        float s = 0;
        for (int o = 0; o < 2; o++) { ph[o] += d[o]; if (ph[o] >= 1) ph[o] -= 1; s += vd_saw(ph[o], d[o]); }
        ph[2] += d[2]; if (ph[2] >= 1) ph[2] -= 1;
        s += (ph[2] < 0.5f ? 0.6f : -0.6f);
        b[a0 + i] += s * 0.12f;
      }
    }
    vd_svf f = { 0, 0 };
    for (int i = 0; i < seg; i++) {
      float t = (float)i / SR;
      float env = vd_minf(1, t / 0.004f) * vd_exp2(-t * 7.0f);
      float cut = 900.0f + 7000.0f * vd_exp2(-t * 18.0f);
      b[a0 + i] = vd_svf_run(&f, b[a0 + i], cut, 1.6f, SR).lp * env;
    }
  }
  for (int i = 0; i < n; i++) b[i] = vd_tanh(b[i] * 1.6f);
  normalise(b, n, 0.9f); *len = n;
}

/* v0.4 – HOOVER: eight notes, the classic: a swarm of detuned pulse-saws, swooping up into the note and diving out */
static void gen_hoover(float *b, int *len)
{
  static const uint8_t NOTE[8] = { 48, 48, 46, 51, 48, 43, 46, 41 };
  static const float DT[7] = { -0.32f, -0.2f, -0.08f, 0, 0.09f, 0.21f, 0.33f };
  int n = (int)(4.0f * SR); if (n > MAXF - 4) n = MAXF - 4;
  int seg = n / 8;
  float ph[7] = { 0, .13f, .27f, .41f, .55f, .69f, .83f }, ph2[7] = { .5f, .63f, .77f, .91f, .05f, .19f, .33f }, sph = 0;
  vd_svf f = { 0, 0 };
  for (int k = 0; k < 8; k++) {
    float L = (float)seg / SR;
    for (int i = 0; i < seg; i++) {
      float t = (float)i / SR;
      float bend = -12.0f * vd_exp2(-t * 28.0f);                                   /* the swoop up */
      if (t > L - 0.18f) bend -= 14.0f * (t - (L - 0.18f)) / 0.18f;                 /* the dive out */
      float pw = 0.5f + 0.35f * vd_sin(t * 0.9f + k * 0.3f);
      float s = 0;
      for (int v = 0; v < 7; v++) {
        float dd = vd_mtof((float)NOTE[k] + bend + DT[v]) / SR;
        ph[v] += dd; if (ph[v] >= 1) ph[v] -= 1;
        ph2[v] = ph[v] + pw; if (ph2[v] >= 1) ph2[v] -= 1;
        s += vd_saw(ph[v], dd) - vd_saw(ph2[v], dd);                                 /* a saw minus a shifted saw: a pulse */
      }
      sph += vd_mtof((float)NOTE[k] + bend - 12.0f) / SR; if (sph >= 1) sph -= 1;
      float sub = vd_sin(sph) * 0.4f;
      float env = vd_minf(1, t / 0.01f) * (t > L - 0.04f ? vd_maxf(0, (L - t) / 0.04f) : 1.0f);
      b[k * seg + i] = (vd_svf_run(&f, s * 0.11f + sub, 3800.0f, 0.9f, SR).lp) * env;
    }
  }
  for (int i = 0; i < n; i++) b[i] = vd_tanh(b[i] * 1.4f);
  normalise(b, n, 0.9f); *len = n;
}

/* ================================================================================================= STORAGE ===== */
typedef struct {
  uint32_t magic, ver;
  uint8_t src[TRACKS], chop[TRACKS], rev[TRACKS][16]; int8_t tune[TRACKS][16];
  uint8_t pat[TRACKS][PATS][STEPS]; int8_t ptune[TRACKS][PATS][STEPS]; uint8_t pacc[TRACKS][PATS][STEPS], pprob[TRACKS][PATS][STEPS];
  int32_t cur_pat, preset;
  uint8_t choke[TRACKS], pad[2];
} saved;
#define MAGIC 0x47484350u
static saved sv;
static int16_t rec16[MAXF + 4];
static int rec_saved_n = -1;

/* v0.4: ratchets and the chain live in a file of their own, so a v0.3 state.bin still loads as it was */
typedef struct { uint32_t magic, ver; uint8_t ratch[TRACKS][PATS][STEPS]; uint8_t chain[CHAIN_MAX]; int32_t chain_len; } saved4;
#define MAGIC4 0x47484334u
static saved4 sv4;
static void save_state4(void)
{
  sv4.magic = MAGIC4; sv4.ver = 4;
  for (int t = 0; t < TRACKS; t++) for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) sv4.ratch[t][p][s] = pratch[t][p][s];
  for (int i = 0; i < CHAIN_MAX; i++) sv4.chain[i] = chain[i];
  sv4.chain_len = chain_len;
  vibe_store_write("state4.bin", &sv4, (int)sizeof sv4);
}
static void load_state4(void)
{
  if (vibe_store_read("state4.bin", &sv4, (int)sizeof sv4) != (int)sizeof sv4 || sv4.magic != MAGIC4) return;
  for (int t = 0; t < TRACKS; t++) for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) pratch[t][p][s] = sv4.ratch[t][p][s] <= 4 ? sv4.ratch[t][p][s] : 0;
  for (int i = 0; i < CHAIN_MAX; i++) chain[i] = sv4.chain[i] & 3;
  chain_len = sv4.chain_len >= 0 && sv4.chain_len <= CHAIN_MAX ? sv4.chain_len : 0;
}

static void save_state(void)
{
  save_state4();
  sv.magic = MAGIC; sv.ver = 4; sv.cur_pat = cur_pat; sv.preset = cur_preset;
  for (int t = 0; t < TRACKS; t++) sv.choke[t] = t_choke[t];
  for (int t = 0; t < TRACKS; t++) {
    sv.src[t] = t_src[t]; sv.chop[t] = t_chop[t];
    for (int i = 0; i < 16; i++) { sv.rev[t][i] = s_rev[t][i]; sv.tune[t][i] = s_tune[t][i]; }
    for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) {
      sv.pat[t][p][s] = pat[t][p][s]; sv.ptune[t][p][s] = ptune[t][p][s]; sv.pacc[t][p][s] = pacc[t][p][s]; sv.pprob[t][p][s] = pprob[t][p][s];
    }
  }
  vibe_store_write("state.bin", &sv, (int)sizeof sv);
}
static void save_rec(void)
{
  int n = src_len[S_REC];
  if (n <= 0 || n == rec_saved_n) return;
  int32_t *hd = (int32_t *)(void *)rec16;
  hd[0] = (int32_t)(SR * src_ratio[S_REC] + 0.5f); hd[1] = n;
  for (int i = 0; i < n; i++) rec16[4 + i] = (int16_t)(vd_clamp(SRC[S_REC][i], -1, 1) * 32767.0f);
  if (vibe_store_write("rec.pcm", rec16, (n + 4) * 2) == 0) rec_saved_n = n;
}
static int load_state(void)
{
  if (vibe_store_read("state.bin", &sv, (int)sizeof sv) != (int)sizeof sv || sv.magic != MAGIC) return 0;
  int pr = sv.preset;
  if (sv.ver <= 2 && pr >= 8) pr += NFAC - 8;   /* v0.3 saved USER 1-8 as 8-15: they moved up past the new factory presets */
  else if (sv.ver == 3 && pr >= 12) pr += NFAC - 12;   /* a 0.4 test build had twelve factory presets */
  cur_pat = sv.cur_pat & 3; cur_preset = pr >= 0 && pr < NPRE ? pr : 0;
  for (int t = 0; t < TRACKS; t++) t_choke[t] = sv.choke[t] & 1;
  for (int t = 0; t < TRACKS; t++) {
    t_src[t] = sv.src[t] < S_COUNT ? sv.src[t] : (uint8_t)t; t_chop[t] = sv.chop[t] == 8 ? 8 : 16;
    for (int i = 0; i < 16; i++) { s_rev[t][i] = sv.rev[t][i] & 1; s_tune[t][i] = sv.tune[t][i]; }
    for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) {
      pat[t][p][s] = sv.pat[t][p][s] <= 16 ? sv.pat[t][p][s] : 0; ptune[t][p][s] = sv.ptune[t][p][s];
      pacc[t][p][s] = sv.pacc[t][p][s] & 1; pprob[t][p][s] = sv.pprob[t][p][s] <= 100 ? sv.pprob[t][p][s] : 100;
    }
  }
  return 1;
}
static void load_rec(void)
{
  int sz = vibe_store_size("rec.pcm");
  if (sz < 16 || sz > (int)sizeof rec16) return;
  if (vibe_store_read("rec.pcm", rec16, sz) != sz) return;
  int32_t *hd = (int32_t *)(void *)rec16;
  int n = hd[1], rate = hd[0];
  if (n <= 0 || n > MAXF - 4 || (n + 4) * 2 > sz || rate < 8000 || rate > 192000) return;
  for (int i = 0; i < n; i++) SRC[S_REC][i] = (float)rec16[4 + i] / 32767.0f;
  src_len[S_REC] = n; src_ratio[S_REC] = (float)rate / SR; rec_saved_n = n;
}

/* ================================================================================================ CONTROL ====== */
enum { PG_START, PG_SOUND, PG_SLICE, PG_TAPE, PG_GROOVE, PG_FX, PG_SEQ, PG_COUNT };
static const char *const PG_NAME[PG_COUNT] = { "GHOST CHOP", "SOUND", "SLICE", "TAPE", "GROOVE", "FX", "SEQ" };
static int page, help, shift, sel_slice[TRACKS], sel_step, frz_btn;
static float enc_acc[VE_COUNT];
static int seen_rec_done, input_asked;
static float peaks[S_COUNT][460];
static int peaks_len[S_COUNT] = { -1, -1, -1, -1, -1, -1, -1 };
static int flash_seen[TRACKS]; static uint64_t flash_at[TRACKS];

static int trk(void) { return (int)(P(P_SELECT) + 0.5f) - 1 & 1; }
static void set_param(int p, float v) { const vibe_param *d = &PARAMS[p]; vibe_param_set(p, vd_clamp(v, d->min, d->max)); }
static void nudge(int p, float detents)
{
  const vibe_param *d = &PARAMS[p];
  float step = d->steps ? (d->max - d->min) / (float)(d->steps - 1) : (d->max - d->min) / 100.0f;
  if (p == P_PITCH1 || p == P_PITCH2) step = shift ? 0.1f : 1.0f;
  if (p == P_TEMPO) step = shift ? 0.1f : 1.0f;
  if (p == P_SWING) step = 1.0f;
  if (p == P_ATT1 || p == P_ATT2 || p == P_REL1 || p == P_REL2) {
    float v = vibe_param_get(p) * vd_exp2(detents * 0.1f);
    set_param(p, v); return;
  }
  float v = vibe_param_get(p) + detents * step;
  if (d->steps) v = (float)(int)(v + (v >= 0 ? 0.5f : -0.5f));
  set_param(p, v);
}
static int take(int e, float v)   /* whole detents for discrete values */
{
  enc_acc[e] += v;
  int k = (int)enc_acc[e];
  enc_acc[e] -= (float)k;
  return k;
}

static void trigger(int t, int slice, float vel) { qpush(1, t, slice, 255, 0, 0, vel); sel_slice[t] = slice; }

static const char *const HELP_START[] = {
  "PADS", "slices (SHIFT: pick)", "KEYS", "slice, chromatic", "A · B · DATA", "track · preset · pat",
  "SHIFT + B", "slice: pick + play", "SHIFT+B pages", "the track's source", "SHIFT + F5", "save to USER",
  "ENC 1-4", "the values shown", "K1-K6", "the pages", "F1 REC", "record IN 1", "SHIFT+F1", "resample the output",
  "F2 CHOP", "8 or 16 slices", "F3 REV", "reverse the slice", "F4 HALF", "half time",
  "F5 FREEZE", "hold: repeat", "F6 RAND", "new pattern", "SHIFT+F6", "clear pattern", "SHIFT+F4", "mute the track",
  "PLAY · STOP", "the sequencer", "ENTER", "play the slice", "RETURN", "start page",
  "SHIFT+ENTER", "pattern into chain", "SHIFT+RETURN", "chain off", "SHIFT on FX", "the track filter", "SHIFT+F3", "grains on / off", "SHIFT on TAPE", "the grains" };
static const char *const HELP_SEQ[] = {
  "A", "choose the step", "B", "its slice / off", "DATA push", "step on / off", "ENC 1", "slice", "ENC 2", "tune",
  "ENC 3", "accent", "SHIFT + ENC 3", "ratchet 1-4", "ENC 4", "probability", "PADS", "steps on / off", "SHIFT + A", "the track", "RETURN", "start page" };

static void rand_pattern(int t, int clear)
{
  int p = cur_pat & 3, n = t_chop[t];
  for (int s = 0; s < STEPS; s++) {
    pat[t][p][s] = 0; ptune[t][p][s] = 0; pacc[t][p][s] = 0; pprob[t][p][s] = 100; pratch[t][p][s] = 0;
    if (clear) continue;
    if (t == 0 && s % 4 && vd_rand() % 10 == 0) pratch[t][p][s] = (uint8_t)(2 + vd_rand() % 2);   /* v0.4: now and then a roll */
    int on = t == 0 ? (s == 0 || (int)(vd_rand() % 100) < 45) : (int)(vd_rand() % 100) < 22;
    if (!on) continue;
    pat[t][p][s] = (uint8_t)(1 + vd_rand() % (uint32_t)n);
    pacc[t][p][s] = (s % 4 == 0) || (vd_rand() % 4 == 0);
    pprob[t][p][s] = (uint8_t)(vd_rand() % 3 == 0 ? 60 + vd_rand() % 30 : 100);
    if (t == 1 && vd_rand() % 3 == 0) ptune[t][p][s] = (int8_t)((int)(vd_rand() % 3) * 5 - 5);
  }
}


/* ============================================================================================== PRESETS ======== */
/* A preset: both tracks' source, chop and choke, every sound value, and four patterns (made from one bar per track by
   the same rules for all: P2 a variation, P3 a fill at the end, P4 a breakdown). USER 1-8: SHIFT + F5 keeps it all. */
static const uint8_t PV[] = { P_PITCH1, P_PITCH2, P_ATT1, P_ATT2, P_REL1, P_REL2, P_SEND1, P_SEND2, P_BLUR, P_CRACKLE, P_RAIN,
  P_SPACE, P_WOBBLE, P_WRATE, P_SWING, P_TEMPO, P_DRIVE, P_LVL1, P_LVL2, P_HALF, P_REPEAT };
#define NPV ((int)sizeof PV)
typedef struct { uint8_t src[2], chop[2], choke[2]; float v[21]; uint8_t bar[2][16]; } fpreset;
static const fpreset FP[NFAC + 1] = {
  /* NIGHT BUS – the 2-step break and the ghost, 138 */
  { { S_BREAK, S_VOX }, { 16, 8 }, { 1, 0 },
    { 0, -2, 1, 30, 90, 700, .12f, .65f, .3f, .45f, .3f, .7f, .35f, .6f, 30, 138, .3f, .9f, .55f, 0, 1 },
    { { 1, 0, 2, 0, 3, 0, 4, 8, 5, 0, 6, 0, 7, 0, 8, 0 }, { 1, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 6, 0 } } },
  /* SODIUM – the vocal far down, long tails, heavy rain */
  { { S_BREAK, S_VOX }, { 16, 8 }, { 1, 0 },
    { -1, -7, 1, 60, 110, 1400, .15f, .85f, .45f, .35f, .6f, .9f, .4f, .4f, 40, 136, .25f, .85f, .65f, 0, 1 },
    { { 1, 0, 0, 2, 3, 0, 0, 0, 0, 0, 1, 0, 7, 0, 0, 4 }, { 2, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0 } } },
  /* LAST TRAIN – half time, dark chords, deep wobble */
  { { S_BREAK, S_CHORDS }, { 16, 8 }, { 1, 0 },
    { -3, -5, 1, 200, 140, 1800, .2f, .7f, .55f, .5f, .4f, .85f, .6f, .3f, 20, 140, .35f, 1, .85f, 1, 0 },
    { { 1, 0, 0, 0, 0, 0, 2, 0, 3, 0, 0, 0, 0, 4, 0, 0 }, { 1, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0 } } },
  /* PIRATE FM – brighter, more crackle, a busier UKG swing */
  { { S_BREAK, S_VOX }, { 16, 16 }, { 1, 1 },
    { 0, 0, 1, 10, 80, 300, .08f, .35f, .12f, .7f, .1f, .5f, .2f, 1.2f, 55, 134, .45f, .9f, .5f, 0, 2 },
    { { 1, 8, 2, 0, 3, 6, 4, 8, 5, 0, 6, 2, 7, 8, 3, 4 }, { 0, 0, 3, 0, 0, 4, 0, 0, 0, 0, 11, 0, 0, 12, 0, 0 } } },
  /* UNDERPASS 170 – the break pitched up into jungle, chords under it */
  { { S_BREAK, S_CHORDS }, { 16, 8 }, { 1, 0 },
    { 3.6f, -5, 1, 150, 70, 1500, .05f, .6f, .2f, .3f, .2f, .75f, .25f, .5f, 10, 170, .5f, .95f, .45f, 0, 2 },
    { { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 3, 4, 13, 14, 7, 16 }, { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } } },
  /* WET CONCRETE – no drums: chords and the ghost, ambient */
  { { S_CHORDS, S_VOX }, { 8, 8 }, { 0, 0 },
    { 0, -5, 250, 120, 1800, 2000, .7f, .8f, .5f, .5f, .7f, 1, .5f, .25f, 0, 120, .2f, 1, .9f, 0, 0 },
    { { 1, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0 } } },
  /* 2AM CHOIR – the ghost on both tracks, a fourth apart */
  { { S_VOX, S_VOX }, { 8, 8 }, { 0, 0 },
    { 5, -7, 80, 60, 900, 1200, .7f, .8f, .4f, .4f, .3f, .95f, .45f, .35f, 25, 130, .2f, .8f, .85f, 0, 0 },
    { { 1, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0 } } },
  /* INIT – clean, for your own takes */
  { { S_BREAK, S_REC }, { 16, 16 }, { 1, 0 },
    { 0, 0, 1, 5, 90, 300, .1f, .3f, 0, 0, 0, .5f, 0, .6f, 0, 138, 0, .9f, .8f, 0, 1 },
    { { 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } } },
  /* v0.4 – DUBPLATE 140: half time at 140, the break low, dark chords ducking under it */
  { { S_BREAK, S_CHORDS }, { 16, 8 }, { 1, 0 },
    { -5, -12, 1, 120, 120, 1600, .1f, .6f, .35f, .25f, .15f, .8f, .3f, .4f, 15, 140, .55f, 1, .7f, 1, 0 },
    { { 1, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 6, 0, 0, 0, 0 }, { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0 } } },
  /* v0.4 – SPEED GARAGE: a pumping, brighter break, chopped ghost stabs */
  { { S_BREAK, S_VOX }, { 16, 16 }, { 1, 1 },
    { 1, 0, 1, 15, 80, 400, .08f, .4f, .15f, .3f, .05f, .55f, .15f, .8f, 35, 132, .5f, .95f, .5f, 0, 1 },
    { { 1, 0, 2, 8, 3, 0, 4, 0, 1, 0, 6, 8, 7, 0, 3, 4 }, { 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 9, 0, 10, 0 } } },
  /* v0.4 – DEEP 2-STEP: a lazy swing, the ghost far back, long space */
  { { S_BREAK, S_VOX }, { 16, 8 }, { 1, 0 },
    { -1, -5, 1, 50, 100, 1200, .14f, .75f, .4f, .3f, .35f, .85f, .3f, .5f, 45, 132, .3f, .85f, .6f, 0, 1 },
    { { 1, 0, 2, 0, 3, 0, 0, 8, 5, 0, 6, 0, 7, 0, 0, 4 }, { 3, 0, 0, 0, 0, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0 } } },
  /* v0.4 – ROLLER: straight eighths that roll into ratchets */
  { { S_BREAK, S_VOX }, { 16, 8 }, { 1, 0 },
    { 0, -3, 1, 40, 85, 900, .1f, .6f, .25f, .4f, .2f, .7f, .25f, .6f, 28, 138, .4f, .9f, .55f, 0, 2 },
    { { 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8, 0 }, { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0, 0, 0 } } },
  /* v0.4 – RAVE 92: the hardcore break and minor stabs. HALF on: a step is an eighth, so the sixteen slices (eighths of
     the two-bar break) play the whole break at its own speed */
  { { S_RAVEBRK, S_STAB }, { 16, 8 }, { 1, 1 },
    { 0, 0, 1, 1, 400, 450, .06f, .3f, .05f, .1f, 0, .45f, .05f, .8f, 0, 140, .25f, .95f, .6f, 1, 1 },
    { { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 }, { 1, 0, 1, 0, 3, 0, 3, 0, 4, 0, 4, 0, 7, 0, 7, 0 } } },   /* stabs on every beat: C C Eb Eb F F G G */
  /* v0.4 – HOOVER DIVE: the break pushed to 148 (HALF on, as RAVE 92), hoovers swooping over it */
  { { S_RAVEBRK, S_HOOVER }, { 16, 8 }, { 1, 1 },
    { 1, 0, 1, 2, 400, 600, .08f, .25f, .05f, .1f, 0, .5f, .05f, .8f, 0, 148, .3f, .95f, .55f, 1, 1 },
    { { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 }, { 1, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0 } } },
  /* v0.4 – WAREHOUSE: the 2-step break straightened into a rave, stabs on the off-beats, a rolling fill */
  { { S_BREAK, S_STAB }, { 16, 8 }, { 1, 1 },
    { 0, -2, 1, 1, 90, 400, .1f, .4f, .1f, .25f, 0, .6f, .12f, .7f, 5, 135, .4f, .9f, .65f, 0, 1 },
    { { 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8, 0 }, { 0, 0, 5, 0, 0, 0, 5, 0, 0, 0, 6, 0, 0, 0, 7, 0 } } },
  /* v0.5 – NOKTA (after the USER slots): 132, F minor – the 2-step break, the ghost chopped and choked, its filter
     breathing over two bars */
  { { S_BREAK, S_VOX }, { 16, 8 }, { 1, 1 },
    { 0, 0, 1, 10, 90, 380, .1f, .55f, .2f, .3f, .25f, .75f, .22f, .5f, 32, 132, .4f, .92f, .62f, 0, 1 },
    { { 1, 0, 2, 0, 3, 0, 4, 8, 5, 0, 6, 0, 7, 0, 3, 4 }, { 1, 0, 0, 2, 0, 0, 3, 0, 0, 0, 4, 0, 6, 0, 3, 0 } } },
};
/* v0.4: per factory preset – how far the ghost ducks, and the drums' ratchets (P1-P3; 0 = one hit) */
static const float FP_DUCK[NFAC + 1] = { 0, 0, 0, 0, 0, 0, 0, 0, .7f, .4f, .5f, .45f, .3f, .35f, .3f, .5f };
static const uint8_t FP_RAT[NFAC + 1][16] = {
  { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 },
  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0 },
  { 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0 },
  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 },
  { 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 3, 0, 4, 0 },
  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0 },
  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 4 },
  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 3, 0 },
  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0 },   /* NOKTA */
};
/* v0.5: the filters – CUT 1, CUT 2, LFO 1, LFO 2, LFO RATE, RESONANCE. Every older preset keeps them open */
#define NPF 12
static const uint8_t PF[NPF] = { P_CUT1, P_CUT2, P_LFO1, P_LFO2, P_LRATE, P_RES, P_GRAIN1, P_GRAIN2, P_GSIZE, P_GDENS, P_GSPRAY, P_GSCAN };
static const float FP_FLT_OPEN[NPF] = { 1, 1, 0, 0, 2, .25f, 0, 0, 90, 18, .25f, .3f };
static const float FP_FLT_NOKTA[NPF] = { .82f, .42f, .12f, .65f, 3, .45f, 0, 0, 90, 18, .25f, .3f };
typedef struct {
  uint8_t used, src[2], chop[2], choke[2], rev[2][16]; int8_t tune[2][16];
  uint8_t pat[2][PATS][STEPS]; int8_t ptune[2][PATS][STEPS]; uint8_t pacc[2][PATS][STEPS], pprob[2][PATS][STEPS];
  float v[21];
} upreset;
static upreset USERP[8];
/* v0.4: what a USER slot keeps on top of v0.3's – in user4.bin, so the old user.bin still loads */
typedef struct { uint8_t ratch[2][PATS][STEPS]; float duck; } upreset4;
static upreset4 USERP4[8];
/* v0.5: a USER slot's filters, in user5.bin */
typedef struct { uint32_t used; float f[NPF]; } upreset5;
static upreset5 USERP5[8];
static int toast_until_set; static uint64_t toast_until; static char toast[32];

static void patterns_from_bar(int t, const uint8_t *bar, int n)
{
  for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) {
    int v = bar[s]; if (v > n) v = (v - 1) % n + 1;
    if (p == 1 && s >= 12 && v) v = (v + 1) % n + 1;                          /* P2: the last beat varied */
    if (p == 1 && t == 1 && s == 10 && !v && bar[2]) v = bar[2] > n ? 1 : bar[2];
    if (p == 2 && s >= 12) { int r = bar[4] ? bar[4] : bar[0]; if (t == 0) v = (s & 1) ? (r > n ? 1 : r) : v; else if (s == 15) v = bar[0] ? bar[0] : 1; }   /* P3: a fill */
    if (p == 3 && (s % 8) && t == 0) v = 0;                                      /* P4: a breakdown */
    pat[t][p][s] = (uint8_t)v; ptune[t][p][s] = 0; pacc[t][p][s] = (s % 4 == 0); pprob[t][p][s] = (p == 2 && s >= 12) ? 75 : 100;
    pratch[t][p][s] = 0;
  }
}

static void default_patterns(void);
static void apply_preset(int k)
{
  if (k < 0 || k >= NPRE) return;
  if (IS_USER(k) && !USERP[k - NFAC].used) return;
  cur_preset = k;
  if (!IS_USER(k)) {
    int fi = FIDX(k);
    const fpreset *f = &FP[fi];
    const float *ff = fi == NFAC ? FP_FLT_NOKTA : FP_FLT_OPEN;
    for (int i = 0; i < NPF; i++) vibe_param_set(PF[i], ff[i]);
    for (int tr = 0; tr < TRACKS; tr++) {
      t_src[tr] = f->src[tr]; t_chop[tr] = f->chop[tr]; t_choke[tr] = f->choke[tr];
      for (int i = 0; i < 16; i++) { s_rev[tr][i] = 0; s_tune[tr][i] = 0; }
      patterns_from_bar(tr, f->bar[tr], f->chop[tr]);
    }
    for (int i = 0; i < NPV; i++) vibe_param_set(PV[i], f->v[i]);
    if (k == 0) default_patterns();             /* NIGHT BUS: its hand-made four */
    for (int p = 0; p < 3; p++) for (int s = 0; s < STEPS; s++) if (pat[0][p][s]) pratch[0][p][s] = FP_RAT[fi][s];
    vibe_param_set(P_DUCK, FP_DUCK[fi]);
    if (k == 12)                                /* RAVE 92: every stab as hard as the next, no fill or variation on them */
      for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) { pacc[1][p][s] = 1; if (p < 3) pat[1][p][s] = f->bar[1][s]; }
  } else {
    const upreset5 *u5 = &USERP5[k - NFAC];
    for (int i = 0; i < NPF; i++) { const vibe_param *d = &PARAMS[PF[i]]; vibe_param_set(PF[i], u5->used ? vd_clamp(u5->f[i], d->min, d->max) : FP_FLT_OPEN[i]); }
    const upreset4 *u4 = &USERP4[k - NFAC];
    for (int tr = 0; tr < TRACKS; tr++) for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) pratch[tr][p][s] = u4->ratch[tr][p][s] <= 4 ? u4->ratch[tr][p][s] : 0;
    vibe_param_set(P_DUCK, vd_clamp(u4->duck, 0, 1));
    const upreset *u = &USERP[k - NFAC];
    for (int tr = 0; tr < TRACKS; tr++) {
      t_src[tr] = u->src[tr] < S_COUNT ? u->src[tr] : 0; t_chop[tr] = u->chop[tr] == 8 ? 8 : 16; t_choke[tr] = u->choke[tr] & 1;
      for (int i = 0; i < 16; i++) { s_rev[tr][i] = u->rev[tr][i] & 1; s_tune[tr][i] = u->tune[tr][i]; }
      for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) {
        pat[tr][p][s] = u->pat[tr][p][s] <= 16 ? u->pat[tr][p][s] : 0; ptune[tr][p][s] = u->ptune[tr][p][s];
        pacc[tr][p][s] = u->pacc[tr][p][s] & 1; pprob[tr][p][s] = u->pprob[tr][p][s] <= 100 ? u->pprob[tr][p][s] : 100;
      }
    }
    for (int i = 0; i < NPV; i++) { const vibe_param *d = &PARAMS[PV[i]]; vibe_param_set(PV[i], vd_clamp(u->v[i], d->min, d->max)); }
  }
  cur_pat = 0;
  vibe_param_set(P_PRESET, (float)k);
}

static void save_user(void)
{
  int slot = IS_USER(cur_preset) ? cur_preset - NFAC : -1;
  if (slot < 0) { for (int i = 0; i < 8; i++) if (!USERP[i].used) { slot = i; break; } }
  if (slot < 0) slot = 7;
  upreset *u = &USERP[slot];
  u->used = 1;
  for (int tr = 0; tr < TRACKS; tr++) {
    u->src[tr] = t_src[tr]; u->chop[tr] = t_chop[tr]; u->choke[tr] = t_choke[tr];
    for (int i = 0; i < 16; i++) { u->rev[tr][i] = s_rev[tr][i]; u->tune[tr][i] = s_tune[tr][i]; }
    for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) {
      u->pat[tr][p][s] = pat[tr][p][s]; u->ptune[tr][p][s] = ptune[tr][p][s]; u->pacc[tr][p][s] = pacc[tr][p][s]; u->pprob[tr][p][s] = pprob[tr][p][s];
    }
  }
  for (int i = 0; i < NPV; i++) u->v[i] = vibe_param_get(PV[i]);
  upreset4 *u4 = &USERP4[slot];
  for (int tr = 0; tr < TRACKS; tr++) for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) u4->ratch[tr][p][s] = pratch[tr][p][s];
  u4->duck = vibe_param_get(P_DUCK);
  USERP5[slot].used = 1; for (int i = 0; i < NPF; i++) USERP5[slot].f[i] = vibe_param_get(PF[i]);
  vibe_store_write("user.bin", USERP, (int)sizeof USERP);
  vibe_store_write("user4.bin", USERP4, (int)sizeof USERP4);
  vibe_store_write("user5.bin", USERP5, (int)sizeof USERP5);
  cur_preset = NFAC + slot; vibe_param_set(P_PRESET, (float)cur_preset);
  char m[32]; const char *a = "SAVED  "; int n = 0; while (a[n]) { m[n] = a[n]; n++; }
  const char *b = PRE_NAME[cur_preset]; int j = 0; while (b[j] && n < 30) m[n++] = b[j++]; m[n] = 0;
  int q2 = 0; while (m[q2]) { toast[q2] = m[q2]; q2++; } toast[q2] = 0;
  toast_until = vibe_frames() + (uint64_t)(SR * 1.5f); toast_until_set = 1;
}

static void step_preset(int k)
{
  int c = cur_preset, dir = k > 0 ? 1 : -1, n = k > 0 ? k : -k;
  for (int m = 0; m < n; m++)
    for (int tries = 0; tries < NPRE; tries++) {
      c = (c + dir + NPRE) % NPRE;
      if (!IS_USER(c) || USERP[c - NFAC].used) break;
    }
  apply_preset(c);
}

static void default_patterns(void)
{
  /* DRUMS on the break (16 slices = the break's 8ths): its own 2-step, then variations */
  static const uint8_t D[4][16] = { { 1, 0, 2, 0, 3, 0, 4, 8, 5, 0, 6, 0, 7, 0, 8, 0 },
                                    { 1, 0, 2, 0, 3, 0, 4, 0, 9, 0, 14, 0, 7, 16, 8, 0 },
                                    { 1, 0, 0, 2, 3, 0, 12, 0, 5, 0, 6, 6, 7, 0, 15, 4 },
                                    { 9, 0, 10, 0, 11, 0, 12, 0, 13, 0, 14, 0, 15, 0, 16, 0 } };
  static const uint8_t G[4][16] = { { 1, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 6, 0 },
                                    { 2, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 7, 0, 0, 0 },
                                    { 1, 0, 0, 3, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 8 },
                                    { 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
  for (int p = 0; p < PATS; p++) for (int s = 0; s < STEPS; s++) {
    pat[0][p][s] = D[p][s]; pacc[0][p][s] = (s % 4 == 0); pprob[0][p][s] = 100; ptune[0][p][s] = 0;
    pat[1][p][s] = G[p][s]; pacc[1][p][s] = 1; pprob[1][p][s] = s == 14 || s == 15 ? 70 : 100; ptune[1][p][s] = 0;
    pratch[0][p][s] = 0; pratch[1][p][s] = 0;
  }
  pprob[0][2][11] = 50; pprob[0][2][15] = 60;
}

static void reverb_init(void)
{
  float k = SR / 44100.0f;
  for (int c = 0; c < 2; c++) {
    for (int i = 0; i < CMB; i++) { int L = (int)((float)(CMB_L[i] + c * 23) * k); if (L > 4095) L = 4095; if (L < 8) L = 8; cmb_len[c][i] = L; }
    for (int i = 0; i < 2; i++) { int L = (int)((float)(ALP_L[i] + c * 23) * k); if (L > 2047) L = 2047; if (L < 8) L = 8; alp_len[c][i] = L; }
  }
  vd_svf_set(&rain_c, 4200.0f, 0.6f, SR);
}

void vibe_on_init(float sample_rate)
{
  SR = sample_rate;
  int L;
  gen_break(SRC[S_BREAK], &L); src_len[S_BREAK] = L;
  gen_vox(SRC[S_VOX], &L); src_len[S_VOX] = L;
  gen_chords(SRC[S_CHORDS], &L); src_len[S_CHORDS] = L;
  gen_ravebreak(SRC[S_RAVEBRK], &L); src_len[S_RAVEBRK] = L;
  gen_stab(SRC[S_STAB], &L); src_len[S_STAB] = L;
  gen_hoover(SRC[S_HOOVER], &L); src_len[S_HOOVER] = L;
  src_len[S_REC] = 0;
  for (int s = 0; s < S_COUNT; s++) { src_gain[s] = 1.0f; src_ratio[s] = 1.0f; }
  src_ratio[S_RAVEBRK] = (float)RAVE_BREAK_RATE / SR;   /* the CC0 break is stored at 44.1 kHz */
  reverb_init();
  vibe_notes(VIBE_NOTES);
  vibe_keys_octave(2);                         /* the keys from C4 = 60: the slice at its own pitch */
  vibe_params(PARAMS, P_COUNT);
  vibe_param_groups(GROUPS);
  vibe_editor_accent(0x7FD8FF);
  vf_mode(VF_ON_HOLD);
  vf_clicks(1);
  default_patterns();
  if (vibe_store_read("user.bin", USERP, (int)sizeof USERP) != (int)sizeof USERP) memset(USERP, 0, sizeof USERP);
  if (vibe_store_read("user4.bin", USERP4, (int)sizeof USERP4) != (int)sizeof USERP4) memset(USERP4, 0, sizeof USERP4);
  if (vibe_store_read("user5.bin", USERP5, (int)sizeof USERP5) != (int)sizeof USERP5) memset(USERP5, 0, sizeof USERP5);
  load_state();
  load_state4();
  load_rec();
  if (src_len[S_REC] > 0) { float m = 0; for (int i = 0; i < src_len[S_REC]; i++) m = vd_maxf(m, vd_absf(SRC[S_REC][i])); src_gain[S_REC] = m > 0.01f ? vd_minf(20, 0.9f / m) : 1; }
  static const char *const FL[6] = { "REC", "CHOP", "REV", "HALF", "FREEZE", "RAND" };
  static const char *const KL[6] = { "SOUND", "SLICE", "TAPE", "GROOVE", "FX", "SEQ" };
  for (int i = 0; i < 6; i++) { vibe_label(VB_F1 + i, FL[i]); vibe_label(VB_K1 + i, KL[i]); }
  vibe_label(VB_PLAY, "PLAY"); vibe_label(VB_STOP, "STOP"); vibe_label(VB_REC, "REC");
  seen_rec_done = rec_done;
}

static void show_toast(const char *s);
static void rec_press(int resample)
{
  if (rec_state == 0) { rec_out_want = resample; show_toast(resample ? "RESAMPLE: what you hear -> REC" : "REC: IN 1"); }
  if (!resample && !input_asked) { vibe_request(VIBE_REQ_AUDIO_INPUT); input_asked = 1; }
  rec_req = rec_req + 1;
}

static void page_encoder(int e, float v)
{
  int t = trk();
  switch (page) {
  case PG_START:
    if (e == VE_1) nudge(t ? P_PITCH2 : P_PITCH1, v); else if (e == VE_2) nudge(P_BLUR, v);
    else if (e == VE_3) nudge(P_CRACKLE, v); else nudge(P_SWING, v);
    break;
  case PG_SOUND:
    if (e == VE_1) nudge(t ? P_PITCH2 : P_PITCH1, v); else if (e == VE_2) nudge(t ? P_ATT2 : P_ATT1, v);
    else if (e == VE_3) nudge(t ? P_REL2 : P_REL1, v); else nudge(t ? P_LVL2 : P_LVL1, v);
    break;
  case PG_SLICE: {
    int k = take(e, v); if (!k) break;
    int n = t_chop[t];
    if (e == VE_1) t_chop[t] = k > 0 ? 16 : 8;
    else if (e == VE_2) { int s = sel_slice[t] + k; sel_slice[t] = s < 0 ? 0 : s >= n ? n - 1 : s; }
    else if (e == VE_3) s_rev[t][sel_slice[t] & 15] ^= 1;
    else { int tu = s_tune[t][sel_slice[t] & 15] + k; s_tune[t][sel_slice[t] & 15] = (int8_t)(tu < -12 ? -12 : tu > 12 ? 12 : tu); }
    if (sel_slice[t] >= t_chop[t]) sel_slice[t] = t_chop[t] - 1;
  } break;
  case PG_TAPE:
    if (shift) {                                /* v0.5: SHIFT – the grains */
      if (e == VE_1) nudge(P_GSIZE, v); else if (e == VE_2) nudge(P_GDENS, v); else if (e == VE_3) nudge(P_GSPRAY, v); else nudge(P_GSCAN, v);
      break;
    }
    if (e == VE_1) nudge(P_WOBBLE, v); else if (e == VE_2) nudge(P_WRATE, v * 0.4f);
    else if (e == VE_3) nudge(P_BLUR, v); else nudge(P_DRIVE, v);
    break;
  case PG_GROOVE:
    if (e == VE_1) nudge(P_TEMPO, v); else if (e == VE_2) nudge(P_SWING, v);
    else if (e == VE_3) { int k = take(e, v); if (k) set_param(P_HALF, k > 0 ? 1 : 0); }
    else { int k = take(e, v); if (k) nudge(P_REPEAT, (float)k); }
    break;
  case PG_FX:                                   /* v0.4: DUCK in place of CRACKLE (CRACKLE stays on the start page) */
    if (shift) {                                /* v0.5: SHIFT – the track's filter */
      if (e == VE_1) nudge(t ? P_CUT2 : P_CUT1, v); else if (e == VE_2) nudge(t ? P_LFO2 : P_LFO1, v);
      else if (e == VE_3) { int k = take(e, v); if (k) nudge(P_LRATE, (float)k); } else nudge(P_RES, v);
      break;
    }
    if (e == VE_1) nudge(t ? P_SEND2 : P_SEND1, v); else if (e == VE_2) nudge(P_SPACE, v);
    else if (e == VE_3) nudge(P_DUCK, v); else nudge(P_RAIN, v);
    break;
  case PG_SEQ: {
    int p = cur_pat & 3, s = sel_step & 15;
    if (e == VE_4) { int k = take(e, v); if (k) { int pr = pprob[t][p][s] + k * 5; pprob[t][p][s] = (uint8_t)(pr < 0 ? 0 : pr > 100 ? 100 : pr); } break; }
    int k = take(e, v); if (!k) break;
    if (e == VE_1) { int x = pat[t][p][s] + k; int n = t_chop[t]; pat[t][p][s] = (uint8_t)(x < 0 ? 0 : x > n ? n : x); }
    else if (e == VE_2) { int x = ptune[t][p][s] + k; ptune[t][p][s] = (int8_t)(x < -12 ? -12 : x > 12 ? 12 : x); }
    else if (e == VE_3 && shift) { int r = (pratch[t][p][s] < 2 ? 1 : pratch[t][p][s]) + k; pratch[t][p][s] = (uint8_t)(r <= 1 ? 0 : r > 4 ? 4 : r); }   /* v0.4 */
    else if (e == VE_3) pacc[t][p][s] = k > 0;
  } break;
  }
}

/* v0.4: the chain – SHIFT + ENTER adds the pattern shown, SHIFT + RETURN clears it */
static void show_toast(const char *s)
{
  int n = 0; while (s[n] && n < 30) { toast[n] = s[n]; n++; } toast[n] = 0;
  toast_until = vibe_frames() + (uint64_t)(SR * 1.5f); toast_until_set = 1;
}
static void chain_text(char *b)                 /* "CHAIN 1 1 2 3" */
{
  const char *h = "CHAIN"; int k = 0; while (h[k]) { b[k] = h[k]; k++; }
  for (int i = 0; i < chain_len && i < CHAIN_MAX; i++) { b[k++] = ' '; b[k++] = (char)('1' + (chain[i] & 3)); }
  b[k] = 0;
}
static void chain_add(void)
{
  char b[32];
  if (chain_len >= CHAIN_MAX) { show_toast("CHAIN FULL (8)"); return; }
  chain[chain_len] = (uint8_t)(cur_pat & 3);
  VIBE_RELEASE(); chain_len = chain_len + 1;
  chain_text(b); show_toast(b);
}
static void chain_clear(void) { chain_len = 0; show_toast("CHAIN OFF"); }

static void seq_toggle(int t, int s)
{
  int p = cur_pat & 3;
  if (pat[t][p][s]) pat[t][p][s] = 0;
  else { pat[t][p][s] = (uint8_t)(sel_slice[t] + 1); if (!pprob[t][p][s]) pprob[t][p][s] = 100; }
}

void vibe_on_event(const vibe_event *e)
{
  int id, r = vf_event(e, &id);
  if (r != VF_NO) return;
  int t = trk();
  switch (e->type) {
  case VIBE_EV_BUTTON:
    if (e->id == VB_SHIFT) { shift = e->down; break; }
    if (e->id == VB_F5 && shift) { if (e->down) save_user(); break; }
    if (e->id == VB_F5) { frz_btn = e->down; freeze = e->down; break; }
    if (!e->down) break;
    if (e->id == VB_HOME) { help = !help; break; }
    if (e->id == VB_RETURN && shift) { chain_clear(); break; }
    if (e->id == VB_RETURN) { if (help) help = 0; else page = PG_START; break; }
    if (e->id >= VB_K1 && e->id <= VB_K6) { int pg = PG_SOUND + (e->id - VB_K1); page = page == pg ? PG_START : pg; help = 0; break; }
    switch (e->id) {
    case VB_F1: case VB_REC: rec_press(shift); break;   /* v0.5: SHIFT = RESAMPLE */
    case VB_F2: t_chop[t] = t_chop[t] == 16 ? 8 : 16; if (sel_slice[t] >= t_chop[t]) sel_slice[t] = t_chop[t] - 1; break;
    case VB_F3: if (shift) { int g = t ? P_GRAIN2 : P_GRAIN1; set_param(g, P(g) > 0.5f ? 0 : 1); show_toast(P(g) > 0.5f ? "GRAINS ON" : "GRAINS OFF"); }
      else s_rev[t][sel_slice[t] & 15] ^= 1; break;   /* v0.5: SHIFT = GRAINS */
    case VB_F4: if (shift) set_param(t ? P_MUTE2 : P_MUTE1, P(t ? P_MUTE2 : P_MUTE1) > 0.5f ? 0 : 1); else set_param(P_HALF, P(P_HALF) > 0.5f ? 0 : 1); break;
    case VB_F6: rand_pattern(t, shift); break;
    case VB_PLAY: if (!host_leads) { run_want = !running; VIBE_RELEASE(); run_req = run_req + 1; } break;
    case VB_STOP: if (!host_leads && running) { run_want = 0; VIBE_RELEASE(); run_req = run_req + 1; } save_state(); break;
    case VB_ENTER: case VB_DATA_PUSH:
      if (shift) chain_add();
      else if (page == PG_SEQ) seq_toggle(t, sel_step & 15); else trigger(t, sel_slice[t], 0.9f);
      break;
    default: break;
    }
    break;
  case VIBE_EV_ENCODER:
    if (e->id <= VE_4) { page_encoder(e->id, e->value); break; }
    if (e->id == VE_A) {
      int k = take(VE_A, e->value); if (!k) break;
      if (page == PG_SEQ && !shift) sel_step = (sel_step + k + 160) % 16;
      else set_param(P_SELECT, k > 0 ? 2 : 1);
      break;
    }
    if (e->id == VE_B) {
      int k = take(VE_B, e->value); if (!k) break;
      if (page == PG_SEQ) { int p = cur_pat & 3, s = sel_step & 15, x = pat[t][p][s] + k, n = t_chop[t]; pat[t][p][s] = (uint8_t)(x < 0 ? 0 : x > n ? n : x); }
      else if (shift && page == PG_START) {             /* v0.3: step through the chops right on the start page */
        int n = t_chop[t], s = ((sel_slice[t] + k) % n + n) % n;
        trigger(t, s, 0.8f);                            /* select it and play it, so you hear where you are */
      }
      else if (shift) { int s = ((int)t_src[t] + k + S_COUNT * 8) % S_COUNT; t_src[t] = (uint8_t)s; }
      else step_preset(k);
      break;
    }
    if (e->id == VE_DATA) { int k = take(VE_DATA, e->value); if (k) cur_pat = (cur_pat + k + 400) % PATS; break; }
    break;
  case VIBE_EV_PAD:
    if (!e->down) break;
    if (page == PG_SEQ) { seq_toggle(t, e->id & 15); sel_step = e->id & 15; break; }
    {
      int n = t_chop[t], s = e->id, rv = 0;
      if (s >= n) { s -= n; rv = 1; }
      if (s >= n) break;
      if (shift) { sel_slice[t] = s; break; }
      sel_slice[t] = s;
      qpush(1, t, s, 255, 0, rv, e->value > 0 ? 0.5f + 0.5f * e->value : 0.9f);
    }
    break;
  case VIBE_EV_NOTE:
    if (e->id >= 36 && e->id <= 51) { if (e->down) { int s = e->id - 36; if (s < t_chop[t]) trigger(t, s, e->value > 0 ? e->value : 0.9f); } }
    else if (e->down) qpush(1, t, sel_slice[t], e->id, e->id - 60, 0, e->value > 0 ? e->value : 0.9f);
    else qpush(2, t, 0, e->id, 0, 0, 0);
    break;
  case VIBE_EV_TOUCH: {
    int x = VIBE_TOUCH_X(e), y = VIBE_TOUCH_Y(e);
    if (e->id != VIBE_TOUCH_DOWN) break;
    if (page == PG_START && y >= 72 && y < 192 && x >= 10 && x < 470) { int s = (x - 10) * t_chop[t] / 460; trigger(t, s, 0.9f); }
    else if (page == PG_START && y >= 198 && y < 226) { int s = (x - 10) / 28; if (s >= 0 && s < 16) seq_toggle(y < 212 ? 0 : 1, s); }
    else if (page == PG_SEQ && y >= 42 && y < 210) { int c = (x - 10) / 57, rr = (y - 42) / 84; if (c >= 0 && c < 8 && rr >= 0 && rr < 2) { sel_step = rr * 8 + c; seq_toggle(t, sel_step); } }
  } break;
  case VIBE_EV_SAVE: save_state(); save_rec(); break;
  case VIBE_EV_PARAM: if (e->id == P_PRESET) { int k = (int)(e->value + 0.5f); if (k != cur_preset) apply_preset(k); } break;
  default: break;
  }
}

/* =================================================================================================== DRAW ====== */
#define BG     0x0A0D12
#define PANEL  0x141A24
#define LINE   0x232C3A
#define TXT    0xE6EAF2
#define MUTED  0x6B7688
#define RED    0xFF3D5A

static void peaks_update(int s)
{
  int n = src_len[s];
  if (n == peaks_len[s] && !(s == S_REC && rec_state == 2)) return;
  if (s == S_REC && rec_state == 2) n = rec_pos;
  for (int c = 0; c < 460; c++) {
    int a = (int)((long long)n * c / 460), b = (int)((long long)n * (c + 1) / 460);
    float m = 0; for (int i = a; i < b; i += 4) { float v = vd_absf(SRC[s][i]); if (v > m) m = v; }
    peaks[s][c] = m;
  }
  peaks_len[s] = s == S_REC && rec_state == 2 ? -1 : n;
}

static void fmt_val(int p, char *b)
{
  char tmp[16]; float v = P(p);
  b[0] = 0;
  switch (p) {
  case P_PITCH1: case P_PITCH2: { if (v > 0.04f) { b[0] = '+'; b[1] = 0; } vg_ftoa(v, (v == (float)(int)v) ? 0 : 1, tmp); int k = 0; while (b[k]) k++; int j = 0; while (tmp[j]) b[k++] = tmp[j++]; b[k] = 0; } break;
  case P_ATT1: case P_ATT2: case P_REL1: case P_REL2: vg_itoa((int)(v + 0.5f), b); break;
  case P_SWING: case P_TEMPO: case P_GSIZE: case P_GDENS: vg_itoa((int)(v + 0.5f), b); break;
  case P_GRAIN1: case P_GRAIN2: { const char *s = v > 0.5f ? "ON" : "OFF"; int k = 0; while (s[k]) { b[k] = s[k]; k++; } b[k] = 0; } break;
  case P_HALF: b[0] = 0; { const char *s = v > 0.5f ? "ON" : "OFF"; int k = 0; while (s[k]) { b[k] = s[k]; k++; } b[k] = 0; } break;
  case P_REPEAT: { const char *s = REPS[(int)(v + 0.5f) & 3]; int k = 0; while (s[k]) { b[k] = s[k]; k++; } b[k] = 0; } break;
  case P_WRATE: vg_ftoa(v, 1, b); break;
  case P_LRATE: { const char *s = LRATES[(int)(v + 0.5f) % 5]; int k = 0; while (s[k]) { b[k] = s[k]; k++; } b[k] = 0; } break;
  default: vg_itoa((int)(v * 100.0f + 0.5f), b); break;
  }
}

static void column(int c, const char *name, const char *val, uint32_t col, float bar)
{
  int x = 10 + c * 115;
  vg_text(name, x + 57, 232, VG_SMALL, MUTED, VG_CENTER);
  vg_text(val, x + 57, 248, VG_BIG, col, VG_CENTER);
  if (bar >= 0) { vg_rect(x + 12, 276, 91, 3, LINE); vg_rect(x + 12, 276, (int)(91 * vd_clamp(bar, 0, 1)), 3, col); }
}
static void pcol(int c, const char *name, int p, uint32_t col)
{
  char b[16]; fmt_val(p, b);
  const vibe_param *d = &PARAMS[p];
  column(c, name, b, col, d->steps ? -1.0f : (P(p) - d->min) / (d->max - d->min));
}

static void softkeys(void)
{
  static const char *const FL[6] = { "REC", "CHOP", "REV", "HALF", "FREEZE", "RAND" };
  int t = trk();
  for (int i = 0; i < 6; i++) {
    uint32_t bg = PANEL, fg = TXT;
    if (i == 0 && rec_state == 2) { bg = RED; fg = 0xFFFFFF; }
    else if (i == 0 && rec_state == 1) { bg = ((vibe_frames() / 6000) & 1) ? RED : PANEL; }
    if (i == 2 && s_rev[t][sel_slice[t] & 15]) { bg = TRK_COL[t]; fg = BG; }
    if (i == 3 && P(P_HALF) > 0.5f) { bg = TRK_COL[t]; fg = BG; }
    if (i == 4 && frz_btn) { bg = 0xFFFFFF; fg = BG; }
    vg_round(i * 80 + 3, 285, 74, 32, 5, bg);
    const char *s = FL[i]; char b[10];
    if (i == 1) { b[0] = 'C'; b[1] = 'H'; b[2] = 'O'; b[3] = 'P'; b[4] = ' '; vg_itoa(t_chop[t], b + 5); s = b; }
    if (i == 5 && shift) s = "CLEAR";
    if (i == 4 && shift) s = "SAVE";
    if (i == 2 && shift) { s = "GRAIN"; if (P(t ? P_GRAIN2 : P_GRAIN1) > 0.5f) { bg = TRK_COL[t]; fg = BG; vg_round(i * 80 + 3, 285, 74, 32, 5, bg); } }
    if (i == 0 && shift && rec_state == 0) s = "RESMPL";
    if (i == 0 && rec_state && rec_out_now) s = "RESMPL";
    if (i == 3 && shift) { s = "MUTE"; if (P(t ? P_MUTE2 : P_MUTE1) > 0.5f) { bg = RED; fg = 0xFFFFFF; vg_round(i * 80 + 3, 285, 74, 32, 5, bg); } }
    vg_text(s, i * 80 + 40, 293, VG_BOLD, fg, VG_CENTER);
  }
}

static void header(void)
{
  int t = trk(); char b[24];
  vg_rect(0, 0, 480, 34, 0x0E131B);
  vg_text(PG_NAME[page], 12, 8, VG_BIG, page ? TRK_COL[t] : TXT, VG_LEFT);
  int x = page ? 150 : 175;
  for (int i = 0; i < TRACKS; i++) {
    int on = i == t, muted = P(i ? P_MUTE2 : P_MUTE1) > 0.5f;
    vg_round(x, 7, 66, 20, 10, on ? TRK_COL[i] : PANEL);
    vg_text(TRK_NAME[i], x + 33, 9, VG_BOLD, on ? BG : (muted ? MUTED : TRK_COL[i]), VG_CENTER);
    x += 72;
  }
  int chained = chain_len > 0;                       /* v0.4: with a chain, the pattern playing now, in green */
  b[0] = 'P'; vg_itoa(((chained ? play_pat : cur_pat) & 3) + 1, b + 1);
  vg_text(b, 340, 9, VG_MED, chained ? 0x6EE7A8 : TXT, VG_LEFT);
  const vibe_transport_info *tp = vibe_transport();
  float bpm = host_leads ? tp->bpm : P(P_TEMPO);
  vg_itoa((int)(bpm + 0.5f), b);
  vg_text(b, 412, 9, VG_MED, host_leads ? 0x6EE7A8 : TXT, VG_RIGHT);
  int playing = host_leads ? tp->playing : running;
  if (playing) vg_tri(424, 10, 424, 24, 436, 17, 0x6EE7A8); else { vg_rect(424, 11, 4, 12, MUTED); vg_rect(431, 11, 4, 12, MUTED); }
  float lv = vd_clamp(level_meter * 1.2f, 0, 1);
  vg_rect(446, 10, 24, 14, PANEL); vg_rect(446, 10, (int)(24 * lv), 14, lv > 0.92f ? RED : 0x6EE7A8);
}

static void wave(int s, int t, int x0, int y0, int w, int h, int a_slice, int b_slice)
{
  peaks_update(s);
  int n = t_chop[t], mid = y0 + h / 2;
  vg_rect(x0, y0, w, h, PANEL);
  int sel = sel_slice[t];
  int flash = trig_count[t] != flash_seen[t];
  if (flash) { flash_seen[t] = trig_count[t]; flash_at[t] = vibe_frames(); }
  int fl_on = vibe_frames() - flash_at[t] < (uint64_t)(SR * 0.12f);
  int a = a_slice * 460 / n, b = b_slice * 460 / n;
  for (int c = 0; c < w; c++) {
    int col = a + (int)((long long)(b - a) * c / w); if (col > 459) col = 459;
    int sl = col * n / 460;
    if (sl == sel) vg_rect(x0 + c, y0, 1, h, 0x1C2738);
    uint32_t cc = vg_mix(TRK_COL[t], BG, 0.35f);
    if (fl_on && sl == trig_slice[t]) cc = 0xFFFFFF;
    else if (s_rev[t][sl & 15]) cc = vg_mix(TRK_COL[t], 0xFF60BE, 0.5f);
    float pk = peaks[s][col];
    if (b_slice - a_slice < n) {                       /* zoomed: read the samples under this column */
      int L = s == S_REC && rec_state == 2 ? rec_pos : src_len[s];
      int i0 = (int)((long long)L * a_slice / n), i1 = (int)((long long)L * b_slice / n);
      int u0 = i0 + (int)((long long)(i1 - i0) * c / w), u1 = i0 + (int)((long long)(i1 - i0) * (c + 1) / w);
      pk = 0; for (int i = u0; i < u1 && i < MAXF; i++) { float a2 = vd_absf(SRC[s][i]); if (a2 > pk) pk = a2; }
    }
    int hh = (int)(pk * (float)(h / 2 - 4)); if (hh < 1) hh = 1;
    vg_rect(x0 + c, mid - hh, 1, hh * 2, cc);
  }
  for (int k = a_slice + 1; k < b_slice; k++) { int xx = x0 + (k - a_slice) * w / (b_slice - a_slice); vg_rect(xx, y0, 1, h, LINE); }
  if (b_slice - a_slice == n && sel >= 0 && sel < n)   /* v0.3: the selected slice framed in the track's colour */
    vg_frame(x0 + sel * w / n, y0, (sel + 1) * w / n - sel * w / n, h, 2, TRK_COL[t]);
  if (s == S_REC && src_len[S_REC] == 0 && rec_state != 2)
    vg_text(rec_state == 1 ? "REC waits for the bar ..." : "empty - F1 REC: IN 1, SHIFT+F1: resample", x0 + w / 2, mid - 8, VG_MED, MUTED, VG_CENTER);
}

static void steps_strip(int y)
{
  int p = cur_pat & 3, now = step_now;
  for (int t = 0; t < TRACKS; t++) for (int s = 0; s < 16; s++) {
    int x = 10 + s * 28 + 1, yy = y + t * 14;
    uint32_t c = pat[t][p][s] ? (pacc[t][p][s] ? TRK_COL[t] : vg_mix(TRK_COL[t], BG, 0.45f)) : (s % 4 == 0 ? 0x1E2633 : PANEL);
    if (s == now) c = pat[t][p][s] ? 0xFFFFFF : 0x3A4558;
    vg_rect(x, yy, 26, 12, c);
  }
}

static void seq_grid(void)
{
  int t = trk(), p = cur_pat & 3, now = step_now; char b[12];
  for (int s = 0; s < 16; s++) {
    int x = 10 + (s % 8) * 57, y = 42 + (s / 8) * 84, v = pat[t][p][s];
    uint32_t bg = v ? (pacc[t][p][s] ? TRK_COL[t] : vg_mix(TRK_COL[t], BG, 0.4f)) : PANEL;
    if (s == now) bg = v ? 0xFFFFFF : 0x2A3446;
    vg_round(x, y, 53, 78, 6, bg);
    if (s == sel_step) vg_frame(x - 2, y - 2, 57, 82, 2, 0xFFFFFF);
    uint32_t fg = v ? BG : MUTED;
    vg_text(v ? vg_itoa(v, b) : "-", x + 26, y + 20, VG_BIG, fg, VG_CENTER);
    if (v && ptune[t][p][s]) { int tu = ptune[t][p][s]; b[0] = tu > 0 ? '+' : '-'; vg_itoa(tu > 0 ? tu : -tu, b + 1); vg_text(b, x + 26, y + 42, VG_SMALL, fg, VG_CENTER); }
    if (v) { int pr = pprob[t][p][s]; vg_rect(x + 6, y + 66, 41, 4, vg_mix(bg, BG, 0.5f)); vg_rect(x + 6, y + 66, 41 * pr / 100, 4, fg); }
    vg_text(vg_itoa(s + 1, b), x + 5, y + 3, VG_SMALL, v ? vg_mix(fg, bg, 0.45f) : 0x3A4558, VG_LEFT);
    if (v && pratch[t][p][s] >= 2) { b[0] = 'x'; vg_itoa(pratch[t][p][s], b + 1); vg_text(b, x + 48, y + 3, VG_SMALL, fg, VG_RIGHT); }   /* v0.4 */
  }
}

static void focus_layout(void)
{
  vf_begin();
  for (int c = 0; c < 4; c++) vf_encoder(VE_1 + c, 10 + c * 115, 228, 115, 54);
  for (int i = 0; i < 6; i++) vf_key(VB_F1 + i, i * 80 + 3, 285, 74, 32);
  vf_end(0xFFFFFF);
}

static void pads_lights(void)
{
  int t = trk(), n = t_chop[t], p = cur_pat & 3;
  int fl = (int)(vibe_frames() - flash_at[t]) < (int)(SR * 0.12f);
  for (int i = 0; i < 16; i++) {
    uint32_t c; float l;
    if (page == PG_SEQ) { int v = pat[t][p][i]; c = i == step_now ? 0xFFFFFF : TRK_COL[t]; l = i == step_now ? 1.0f : v ? (pacc[t][p][i] ? 0.8f : 0.4f) : 0.0f; }
    else { int s = i < n ? i : i - n; int rv = i >= n; c = rv ? 0xFF60BE : TRK_COL[t]; l = s == sel_slice[t] ? 0.9f : 0.25f; if (fl && s == trig_slice[t]) { c = 0xFFFFFF; l = 1; } }
    vibe_led_pad(i, c, l);
  }
}

void vibe_on_draw(uint16_t *fb)
{
  (void)fb;
  /* a finished take: normalise it, choose it, keep it */
  if (rec_done != seen_rec_done) {
    seen_rec_done = rec_done; VIBE_ACQUIRE();
    int n = src_len[S_REC]; float m = 0;
    for (int i = 0; i < n; i++) m = vd_maxf(m, vd_absf(SRC[S_REC][i]));
    src_gain[S_REC] = m > 0.003f ? vd_minf(30, 0.9f / m) : 1.0f; src_ratio[S_REC] = 1.0f;
    t_src[trk()] = S_REC; peaks_len[S_REC] = -1;
    save_rec();
  }
  pads_lights();
  vg_clear(BG);
  if (help) {
    if (page == PG_SEQ) vg_controls("SEQ", HELP_SEQ, (int)(sizeof HELP_SEQ / sizeof HELP_SEQ[0] / 2));
    else vg_controls("GHOST CHOP", HELP_START, (int)(sizeof HELP_START / sizeof HELP_START[0] / 2));
    return;
  }
  header();
  int t = trk(), s = t_src[t]; char b[24], c2[16];
  uint32_t tc = TRK_COL[t];
  switch (page) {
  case PG_START:
    if (toast_until_set && vibe_frames() < toast_until) vg_text(toast, 12, 42, VG_BIG, 0x6EE7A8, VG_LEFT);
    else {
      int w = vg_text(PRE_NAME[cur_preset], 12, 42, VG_BIG, TXT, VG_LEFT);
      if (chain_len > 0) {                              /* v0.4: the chain, the pattern playing now in the track's colour */
        int x = 12 + w + 14, cl = chain_len, pl = play_pat & 3, on = step_now >= 0;
        x += vg_text("CHAIN", x, 49, VG_SMALL, MUTED, VG_LEFT) + 6;
        for (int i = 0; i < cl && i < CHAIN_MAX; i++) {
          char d[2] = { (char)('1' + (chain[i] & 3)), 0 };
          x += vg_text(d, x, 47, VG_MED, on && (chain[i] & 3) == pl ? tc : TXT, VG_LEFT) + 6;
        }
      }
    }
    vg_text(SRC_NAME[s], 468, 39, VG_SMALL, MUTED, VG_RIGHT);
    b[0] = 0; { const char *pre = "SLICE "; int k = 0; while (pre[k]) { b[k] = pre[k]; k++; } vg_itoa(sel_slice[t] + 1, b + k); while (b[k]) k++; b[k++] = '/'; vg_itoa(t_chop[t], b + k); }
    vg_text(b, 468, 54, VG_SMALL, tc, VG_RIGHT);
    wave(s, t, 10, 72, 460, 120, 0, t_chop[t]);
    steps_strip(198);
    pcol(0, "PITCH", t ? P_PITCH2 : P_PITCH1, tc); pcol(1, "BLUR", P_BLUR, tc); pcol(2, "CRACKLE", P_CRACKLE, tc); pcol(3, "SWING", P_SWING, tc);
    break;
  case PG_SOUND: {
    vg_text(TRK_NAME[t], 12, 42, VG_MED, tc, VG_LEFT); vg_text(SRC_NAME[s], 468, 42, VG_MED, MUTED, VG_RIGHT);
    float at = P(t ? P_ATT2 : P_ATT1), rl = P(t ? P_REL2 : P_REL1), tot = at + 300 + rl;
    float xa = 20 + 440 * at / tot, xh = xa + 440 * 300 / tot;
    vg_line(20, 210, xa, 80, 3, tc); vg_line(xa, 80, xh, 80, 3, tc);
    for (int k = 0; k < 24; k++) { float u0 = (float)k / 24, u1 = (float)(k + 1) / 24; vg_line(xh + (460 - xh) * u0, 210 - 130 * vd_exp2(-u0 * 6), xh + (460 - xh) * u1, 210 - 130 * vd_exp2(-u1 * 6), 3, tc); }
    pcol(0, "PITCH st", t ? P_PITCH2 : P_PITCH1, tc); pcol(1, "ATTACK ms", t ? P_ATT2 : P_ATT1, tc); pcol(2, "RELEASE ms", t ? P_REL2 : P_REL1, tc); pcol(3, "LEVEL", t ? P_LVL2 : P_LVL1, tc);
  } break;
  case PG_SLICE: {
    int sl = sel_slice[t], n = t_chop[t];
    wave(s, t, 10, 44, 460, 120, sl, sl + 1);
    wave(s, t, 10, 170, 460, 52, 0, n);
    vg_itoa(n, b); column(0, "CHOP", b, tc, -1);
    vg_itoa(sl + 1, b); column(1, "SLICE", b, tc, -1);
    column(2, "REVERSE", s_rev[t][sl & 15] ? "ON" : "OFF", tc, -1);
    { int tu = s_tune[t][sl & 15]; if (tu) { b[0] = tu > 0 ? '+' : '-'; vg_itoa(tu > 0 ? tu : -tu, b + 1); } else { b[0] = '0'; b[1] = 0; } column(3, "TUNE st", b, tc, -1); }
  } break;
  case PG_TAPE: {
    float wb = P(P_WOBBLE), rt = P(P_WRATE), ph = (float)(vibe_frames() % 480000) / SR;
    for (int x = 0; x < 92; x++) { float u0 = (float)x / 92, u1 = (float)(x + 1) / 92;
      vg_line(10 + 460 * u0, 130 - 60 * wb * vd_sin(u0 * 2 + ph * rt * 0.25f), 10 + 460 * u1, 130 - 60 * wb * vd_sin(u1 * 2 + ph * rt * 0.25f), 3, tc); }
    float bl = P(P_BLUR);
    for (int k = 0; k < 8; k++) vg_rect_a(10 + k * 57, 196, 54, 16, tc, 0.9f - bl * (float)k * 0.11f);
    vg_text("blur", 10, 176, VG_SMALL, MUTED, VG_LEFT);
    { /* v0.5: the grains – where they fall, while SHIFT is held or the track has them on */
      int gon = P(t ? P_GRAIN2 : P_GRAIN1) > 0.5f;
      if (shift || gon) {
        uint64_t fr2 = vibe_frames() / 1600; float sp = P(P_GSPRAY), sz = P(P_GSIZE) / 400.0f; int nd = (int)(P(P_GDENS) * 0.6f);
        for (int k = 0; k < nd; k++) { uint32_t hsh = (uint32_t)(k * 2246822519u + (uint32_t)fr2 * 3266489917u);
          float x = 240 + ((float)(hsh % 1000) / 1000.0f - 0.5f) * (40 + 400 * sp); int y = 60 + (int)((hsh >> 10) % 40);
          vg_rect_a((int)x, y, 3 + (int)(sz * 30), 3, tc, 0.35f + 0.5f * (float)((hsh >> 20) % 100) / 100.0f); }
        vg_text(gon ? "GRAINS ON" : "GRAINS OFF (SHIFT+F3)", 470, 40, VG_SMALL, gon ? tc : MUTED, VG_RIGHT);
      } else vg_text("SHIFT: GRAINS", 470, 40, VG_SMALL, MUTED, VG_RIGHT);
    }
    if (shift) { pcol(0, "GRAIN ms", P_GSIZE, tc); pcol(1, "DENSITY /s", P_GDENS, tc); pcol(2, "SPRAY", P_GSPRAY, tc); pcol(3, "SCAN", P_GSCAN, tc); }
    else { pcol(0, "WOBBLE", P_WOBBLE, tc); pcol(1, "RATE Hz", P_WRATE, tc); pcol(2, "BLUR", P_BLUR, tc); pcol(3, "DRIVE", P_DRIVE, tc); }
  } break;
  case PG_GROOVE: {
    vg_itoa((int)(P(P_TEMPO) + 0.5f), b);
    vg_text(b, 240, 50, VG_HUGE, host_leads ? 0x6EE7A8 : TXT, VG_CENTER);
    vg_text(host_leads ? "the DAW leads" : "BPM", 240, 120, VG_SMALL, MUTED, VG_CENTER);
    float sw = P(P_SWING) / 100.0f * 0.5f;
    for (int st = 0; st < 16; st++) { float x = 18 + st * 28 + ((st & 1) ? sw * 28 : 0); vg_rect((int)x, st % 4 ? 172 : 160, 4, st % 4 ? 30 : 42, st % 4 ? tc : TXT); }
    pcol(0, "TEMPO", P_TEMPO, tc); pcol(1, "SWING %", P_SWING, tc); pcol(2, "HALF", P_HALF, tc); pcol(3, "FREEZE", P_REPEAT, tc);
  } break;
  case PG_FX: {
    uint64_t fr = vibe_frames();
    float rn = P(P_RAIN);
    for (int k = 0; k < (int)(rn * 40); k++) {
      uint32_t hsh = (uint32_t)k * 2654435761u; int x = 10 + (int)(hsh % 460);
      int y = 40 + (int)((fr / 400 + hsh / 7) % 170); vg_line((float)x, (float)y, (float)x - 3, (float)y + 12, 1, 0x3A5068);
    }
    float cr = P(P_CRACKLE);
    for (int k = 0; k < (int)(cr * 24); k++) { uint32_t hsh = (uint32_t)(k * 40503u + (uint32_t)(fr / 2400) * 9176u); vg_rect(10 + (int)(hsh % 460), 44 + (int)((hsh >> 9) % 170), 2, 2, 0xB0B8C8); }
    vg_text(shift ? "FILTER" : "SPACE", 240, 100, VG_HUGE, vg_mix(tc, BG, 1.0f - 0.35f - 0.6f * P(P_SPACE)), VG_CENTER);
    { /* v0.5: the track's filter – the curve where the LFO has it now */
      float cut = P(t ? P_CUT2 : P_CUT1), dep = P(t ? P_LFO2 : P_LFO1);
      int lr = (int)(P(P_LRATE) + 0.5f); double bars = lr <= 0 ? 0.25 : lr == 1 ? 0.5 : lr == 2 ? 1.0 : lr == 3 ? 2.0 : 4.0;
      double ph = pos16 / (16.0 * bars); ph -= (double)(long long)ph;
      float lfo = 0.5f - 0.5f * vd_sin((float)ph + 0.25f);
      float u = vd_clamp((cut * 9.0f + dep * 5.0f * lfo) / 8.8f, 0, 1), pk = 6 + P(P_RES) * 30;
      for (int x = 0; x < 92; x++) {
        float a = (float)x / 92, b2 = (float)(x + 1) / 92;
        float y0 = a < u ? 0 : (a - u) * 260, y1 = b2 < u ? 0 : (b2 - u) * 260;
        y0 -= pk * vd_exp2(-vd_absf(a - u) * 60); y1 -= pk * vd_exp2(-vd_absf(b2 - u) * 60);
        vg_line(10 + 460 * a, 196 + vd_minf(y0, 20), 10 + 460 * b2, 196 + vd_minf(y1, 20), 2, vg_mix(tc, BG, 0.45f));
      }
      vg_text(shift ? "FILTER (SHIFT)" : "SHIFT: FILTER", 470, 40, VG_SMALL, shift ? tc : MUTED, VG_RIGHT);
    }
    if (shift) { pcol(0, "CUTOFF", t ? P_CUT2 : P_CUT1, tc); pcol(1, "LFO", t ? P_LFO2 : P_LFO1, tc); pcol(2, "LFO RATE", P_LRATE, tc); pcol(3, "RESO", P_RES, tc); }
    else { pcol(0, "SEND", t ? P_SEND2 : P_SEND1, tc); pcol(1, "SPACE", P_SPACE, tc); pcol(2, "DUCK", P_DUCK, tc); pcol(3, "RAIN", P_RAIN, tc); }
  } break;
  case PG_SEQ: {
    seq_grid();
    int p = cur_pat & 3, st = sel_step & 15, v = pat[t][p][st];
    if (v) vg_itoa(v, b); else { b[0] = 'O'; b[1] = 'F'; b[2] = 'F'; b[3] = 0; }
    column(0, "SLICE", b, tc, -1);
    { int tu = ptune[t][p][st]; if (tu) { c2[0] = tu > 0 ? '+' : '-'; vg_itoa(tu > 0 ? tu : -tu, c2 + 1); } else { c2[0] = '0'; c2[1] = 0; } column(1, "TUNE st", c2, tc, -1); }
    if (shift) { int r = pratch[t][p][st]; b[0] = 'x'; vg_itoa(r < 2 ? 1 : r, b + 1); column(2, "RATCHET", b, tc, -1); }   /* v0.4 */
    else column(2, "ACCENT", pacc[t][p][st] ? "ON" : "OFF", tc, -1);
    vg_itoa(pprob[t][p][st], b); column(3, "PROB %", b, tc, (float)pprob[t][p][st] / 100.0f);
  } break;
  }
  softkeys();
  focus_layout();
  { const char *pg = PG_NAME[page]; vibe_link_page(pg); }
}
