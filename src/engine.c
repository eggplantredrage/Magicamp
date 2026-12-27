/* Decoding, resampling, 10-band equaliser, volume, visualiser feed, tags. */
#include "magicamp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define DR_MP3_FLOAT_OUTPUT
#include "../third_party/dr_mp3.h"
#include "../third_party/dr_flac.h"
#include "../third_party/dr_wav.h"
#define STB_VORBIS_HEADER_ONLY
#include "../third_party/stb_vorbis.c"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------- decoders */
enum { D_NONE, D_MP3, D_FLAC, D_WAV, D_OGG };
typedef struct {
    int type, rate, ch, kbps;
    double len;                        /* seconds, 0 = unknown */
    drmp3 mp3; drflac *flac; drwav wav; stb_vorbis *ogg;
    drmp3_seek_point *seek;
} Dec;

typedef struct { char artist[256], title[256]; } Tags;

static uint32_t syncsafe(const unsigned char *b)
{ return (b[0]&127u)<<21 | (b[1]&127u)<<14 | (b[2]&127u)<<7 | (b[3]&127u); }
static uint32_t be32(const unsigned char *b)
{ return (uint32_t)b[0]<<24 | b[1]<<16 | b[2]<<8 | b[3]; }

static void put_utf8(char *o, int cap, int *n, unsigned c)
{
    if (c < 0x80 && *n + 1 < cap) o[(*n)++] = (char)c;
    else if (c >= 0x80 && c < 0x800 && *n + 2 < cap) {
        o[(*n)++] = (char)(0xC0 | c >> 6); o[(*n)++] = (char)(0x80 | (c & 63));
    } else if (c >= 0x800 && c < 0x10000 && *n + 3 < cap) {
        o[(*n)++] = (char)(0xE0 | c >> 12); o[(*n)++] = (char)(0x80 | (c >> 6 & 63));
        o[(*n)++] = (char)(0x80 | (c & 63));
    }
    o[*n] = 0;
}
void to_utf8(char *out, int cap, const char *s, int n)
{
    int i, k = 0; out[0] = 0;
    for (i = 0; i < n && s[i]; i++) put_utf8(out, cap, &k, (unsigned char)s[i]);
    while (k && out[k-1] == ' ') out[--k] = 0;
}

static void id3_text(char *out, int cap, const unsigned char *d, uint32_t n)
{
    int k = 0, enc; uint32_t i;
    if (n < 2) return;
    enc = d[0]; d++; n--;
    out[0] = 0;
    if (enc == 0) { to_utf8(out, cap, (const char *)d, (int)n); return; }
    if (enc == 3) {
        for (i = 0; i < n && d[i] && k < cap - 1; i++) out[k++] = (char)d[i];
        if (k == cap - 1) while (k && (out[k] = 0, out[k-1] & 0x80)) k--;  /* cut cleanly */
        out[k] = 0; return;
    }
    {   int le = 0; i = 0;
        if (n >= 2 && d[0] == 0xFF && d[1] == 0xFE) { le = 1; i = 2; }
        else if (n >= 2 && d[0] == 0xFE && d[1] == 0xFF) i = 2;
        for (; i + 1 < n; i += 2) {
            unsigned c = le ? d[i] | d[i+1] << 8 : d[i] << 8 | d[i+1];
            if (!c) break;
            put_utf8(out, cap, &k, c);
        }
    }
}

static long id3_read(FILE *f, Tags *t)    /* returns size of the ID3v2 block */
{
    unsigned char h[10]; long total = 0;
    if (fread(h, 1, 10, f) == 10 && !memcmp(h, "ID3", 3)) {
        uint32_t size = syncsafe(h + 6), p = 0; int v = h[3];
        total = (long)size + 10;
        if (size && size < 32u << 20 && !(h[5] & 0x80)) {
            unsigned char fh[10]; int hl = v == 2 ? 6 : 10;
            if (h[5] & 0x40) { /* extended header */
                if (fread(fh, 1, 4, f) == 4) {
                    uint32_t e = v == 4 ? syncsafe(fh) - 4 : be32(fh);
                    p += 4 + e; fseek(f, (long)e, SEEK_CUR);
                }
            }
            while (p + (uint32_t)hl < size && fread(fh, 1, (size_t)hl, f) == (size_t)hl && fh[0]) {
                uint32_t n = v == 2 ? (uint32_t)fh[3] << 16 | fh[4] << 8 | fh[5]
                           : v == 4 ? syncsafe(fh + 4) : be32(fh + 4);
                char *dst = NULL;
                p += (uint32_t)hl;
                if (n > size - p) break;
                if (!memcmp(fh, v == 2 ? "TT2" : "TIT2", v == 2 ? 3 : 4)) dst = t->title;
                if (!memcmp(fh, v == 2 ? "TP1" : "TPE1", v == 2 ? 3 : 4)) dst = t->artist;
                if (dst && n && n < 4096) {
                    unsigned char b[4096];
                    if (fread(b, 1, n, f) != n) break;
                    id3_text(dst, 256, b, n);
                } else fseek(f, (long)n, SEEK_CUR);
                p += n;
            }
        }
    }
    if (!t->title[0] && !fseek(f, -128, SEEK_END)) {
        char b[128];
        if (fread(b, 1, 128, f) == 128 && !memcmp(b, "TAG", 3)) {
            to_utf8(t->title, 256, b + 3, 30);
            to_utf8(t->artist, 256, b + 33, 30);
        }
    }
    return total;
}

static int ieq(const char *a, const char *b, int n)
{
    for (; n--; a++, b++) if ((*a | 32) != (*b | 32)) return 0;
    return 1;
}
static void vorbis_tag(Tags *t, const char *c, int n)
{
    char *dst = NULL; int k = 0;
    if (n > 6 && ieq(c, "TITLE=", 5) && c[5] == '=') { dst = t->title; k = 6; }
    if (n > 7 && ieq(c, "ARTIST=", 6) && c[6] == '=') { dst = t->artist; k = 7; }
    if (dst && !dst[0]) {
        n -= k; if (n > 255) n = 255;
        memcpy(dst, c + k, (size_t)n); dst[n] = 0;
    }
}
static void flac_meta(void *u, drflac_metadata *m)
{
    if (m->type == DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) {
        drflac_vorbis_comment_iterator it; drflac_uint32 n; const char *c;
        drflac_init_vorbis_comment_iterator(&it, m->data.vorbis_comment.commentCount,
                                            m->data.vorbis_comment.pComments);
        while ((c = drflac_next_vorbis_comment(&it, &n)) != NULL) vorbis_tag(u, c, (int)n);
    }
}

static int mp3_kbps(const unsigned char *h)    /* from the current frame header */
{
    static const unsigned char half[2][3][15] = {
        {{0,4,8,12,16,20,24,28,32,40,48,56,64,72,80},{0,4,8,12,16,20,24,28,32,40,48,56,64,72,80},{0,16,24,28,32,40,48,56,64,72,80,88,96,112,128}},
        {{0,16,20,24,28,32,40,48,56,64,80,96,112,128,160},{0,16,24,28,32,40,48,56,64,80,96,112,128,160,192},{0,16,32,48,64,80,96,112,128,144,160,176,192,208,224}}};
    int layer = h[1] >> 1 & 3, b = h[2] >> 4;
    return layer && b < 15 ? 2 * half[h[1] >> 3 & 1][layer - 1][b] : 0;
}

static void dec_close(Dec *d)
{
    if (d->type == D_MP3) { drmp3_uninit(&d->mp3); free(d->seek); }
    if (d->type == D_FLAC) drflac_close(d->flac);
    if (d->type == D_WAV) drwav_uninit(&d->wav);
    if (d->type == D_OGG) stb_vorbis_close(d->ogg);
    memset(d, 0, sizeof *d);
}

/* Identify by content, not by name: RISC OS files often have no extension. */
static int dec_open(Dec *d, const char *path, Tags *t, int exact)
{
    FILE *f = fopen(path, "rb");
    unsigned char m[12] = {0}; long size, id3 = 0; double sec;
    memset(d, 0, sizeof *d); memset(t, 0, sizeof *t);
    if (!f) return 0;
    if (fread(m, 1, 12, f) < 4) { fclose(f); return 0; }
    rewind(f);
    if (memcmp(m, "RIFF", 4) && memcmp(m, "fLaC", 4) && memcmp(m, "OggS", 4)) id3 = id3_read(f, t);
    fseek(f, id3, SEEK_SET);
    if (id3 && fread(m, 1, 4, f) != 4) m[0] = 0;   /* FLAC behind an ID3 block */
    fseek(f, 0, SEEK_END); size = ftell(f); fclose(f);

    if (!memcmp(m, "RIFF", 4) || !memcmp(m, "FORM", 4) || !memcmp(m, "RF64", 4)) {
        if (!drwav_init_file(&d->wav, path, NULL)) return 0;
        d->type = D_WAV; d->rate = (int)d->wav.sampleRate; d->ch = d->wav.channels;
        d->len = (double)d->wav.totalPCMFrameCount / d->rate;
        d->kbps = (int)(d->wav.fmt.avgBytesPerSec / 125);
    } else if (!memcmp(m, "fLaC", 4) && (d->flac = drflac_open_file_with_metadata(path, flac_meta, t, NULL))) {
        d->type = D_FLAC; d->rate = (int)d->flac->sampleRate; d->ch = d->flac->channels;
        d->len = (double)d->flac->totalPCMFrameCount / d->rate;
    } else if (!memcmp(m, "OggS", 4)) {
        int e = 0, i; stb_vorbis_info in; stb_vorbis_comment c;
        if ((d->ogg = stb_vorbis_open_filename(path, &e, NULL)) != NULL) {
            in = stb_vorbis_get_info(d->ogg); c = stb_vorbis_get_comment(d->ogg);
            for (i = 0; i < c.comment_list_length; i++)
                vorbis_tag(t, c.comment_list[i], (int)strlen(c.comment_list[i]));
            d->type = D_OGG; d->rate = (int)in.sample_rate; d->ch = in.channels;
            d->len = stb_vorbis_stream_length_in_seconds(d->ogg);
        } else if ((d->flac = drflac_open_file_with_metadata(path, flac_meta, t, NULL)) != NULL) {
            d->type = D_FLAC; d->rate = (int)d->flac->sampleRate; d->ch = d->flac->channels;
            d->len = (double)d->flac->totalPCMFrameCount / d->rate;
        } else return 0;
    } else {
        if (!drmp3_init_file(&d->mp3, path, NULL)) return 0;
        d->type = D_MP3; d->rate = (int)d->mp3.sampleRate; d->ch = (int)d->mp3.channels;
        d->kbps = mp3_kbps(d->mp3.decoder.header);
        if (d->mp3.totalPCMFrameCount != DRMP3_UINT64_MAX || exact)
            d->len = (double)drmp3_get_pcm_frame_count(&d->mp3) / d->rate;
        else if (d->kbps) d->len = (size - id3) / (d->kbps * 125.0);
    }
    if (d->rate < 1000 || d->ch < 1) { dec_close(d); return 0; }
    sec = d->len > 0 ? d->len : 1;
    if (!d->kbps) d->kbps = (int)(size / 125.0 / sec + .5);
    return 1;
}

/* n stereo float frames, returns frames delivered */
static int dec_read(Dec *d, float *out, int n)
{
    static float tmp[512 * 8];
    int got = 0;
    while (got < n) {
        int want = n - got, k = 0, i, ch = d->ch; float *o = out + got * 2;
        if (d->type == D_OGG) {
            k = stb_vorbis_get_samples_float_interleaved(d->ogg, 2, o, want * 2);
            if (k && ch == 1) for (i = 0; i < k; i++) o[i*2+1] = o[i*2];
        } else {
            if (ch > 8) return 0;
            if (want > 512) want = 512;
            if (d->type == D_MP3) {
                k = (int)drmp3_read_pcm_frames_f32(&d->mp3, (drmp3_uint64)want, tmp);
                if (k && mp3_kbps(d->mp3.decoder.header)) d->kbps = mp3_kbps(d->mp3.decoder.header);
            } else if (d->type == D_FLAC) k = (int)drflac_read_pcm_frames_f32(d->flac, (drflac_uint64)want, tmp);
            else if (d->type == D_WAV) k = (int)drwav_read_pcm_frames_f32(&d->wav, (drwav_uint64)want, tmp);
            for (i = 0; i < k; i++) {
                const float *s = tmp + i * ch;
                float l = s[0], r = ch > 1 ? s[1] : s[0];
                if (ch >= 5) {             /* fold centre and rears into the front */
                    const float *b = s + (ch >= 6 ? 4 : 3);
                    l = .5f * (l + .7f * s[2] + .7f * b[0]);
                    r = .5f * (r + .7f * s[2] + .7f * b[1]);
                }
                o[i*2] = l; o[i*2+1] = r;
            }
        }
        if (k <= 0) break;
        got += k;
    }
    return got;
}

static void dec_seek(Dec *d, double sec)
{
    uint64_t f = (uint64_t)(sec * d->rate);
    if (d->type == D_MP3) {
        if (!d->seek && sec > 0) {         /* index the file on the first seek */
            drmp3_uint32 n = 512;
            d->seek = malloc(n * sizeof *d->seek);
            if (d->seek && drmp3_calculate_seek_points(&d->mp3, &n, d->seek))
                drmp3_bind_seek_table(&d->mp3, n, d->seek);
        }
        drmp3_seek_to_pcm_frame(&d->mp3, f);
    } else if (d->type == D_FLAC) drflac_seek_to_pcm_frame(d->flac, f);
    else if (d->type == D_WAV) drwav_seek_to_pcm_frame(&d->wav, f);
    else if (d->type == D_OGG) { if (f) stb_vorbis_seek(d->ogg, (unsigned)f); else stb_vorbis_seek_start(d->ogg); }
}

static void make_title(const Tags *t, const char *path, char *o, int cap)
{
    if (t->title[0]) {
        if (t->artist[0]) snprintf(o, (size_t)cap, "%s - %s", t->artist, t->title);
        else snprintf(o, (size_t)cap, "%s", t->title);
    } else {
#ifdef __riscos__
        const char *b = strrchr(path, '.'), *b2 = strrchr(path, '/');
        char ext = '/';
        if (!b) b = b2;
#else
        const char *b = strrchr(path, '/');
        char ext = '.';
#endif
        char *e;
        snprintf(o, (size_t)cap, "%s", b ? b + 1 : path);
        e = strrchr(o, ext);
        if (e && e != o && strlen(e) <= 5) *e = 0;
    }
}

int eng_probe(const char *path, char *title, int cap, double *len)
{
    Dec *d = malloc(sizeof *d); Tags t; int ok;
    if (!d) return 0;
    ok = dec_open(d, path, &t, 0);
    make_title(&t, path, title, cap);
    *len = ok ? d->len : 0;
    if (ok) dec_close(d);
    free(d);
    return ok;
}

/* --------------------------------------------------------------- engine */
#define INBUF 2048
#define RING  32768            /* must be a power of two */
static Dec dec;
static int state, finished, eof;
static double base;            /* source seconds at the start of the input buffer */
static float in[(INBUF + 4) * 2];
static int in_n;               /* frames valid in `in` */
static double in_p;            /* fractional read position */
static float gl = 1, gr = 1, cl, cr;
static int eq_on; static float preamp = 1;
typedef struct { float b0, b1, b2, a1, a2; int flat; } Bq;
static Bq bq[10]; static float z[10][2][2];
static float ring[RING]; static unsigned ring_w; static int latency;
static const float freq[10] = {60,170,310,600,1000,3000,6000,12000,14000,16000};

void eng_init(void) { state = ST_STOP; eng_volume(80, 0); cl = gl; cr = gr; }

static void reset_input(double at)
{
    in_n = 0; in_p = 0; eof = 0; finished = 0; base = at;
    memset(z, 0, sizeof z);
}
int eng_open(const char *path)
{
    static Dec nd; Tags t; int ok;
#ifdef __riscos__
    ok = dec_open(&nd, path, &t, 0);       /* a full scan is slow from SD card */
#else
    ok = dec_open(&nd, path, &t, 1);
#endif
    plat_lock();
    dec_close(&dec); state = ST_STOP; reset_input(0);
    if (ok) {
        dec = nd;
    }
    memset(&nd, 0, sizeof nd);
    plat_unlock();
    return ok;
}
void eng_close(void) { plat_lock(); dec_close(&dec); state = ST_STOP; reset_input(0); plat_unlock(); }
void eng_play(void) { plat_lock(); if (dec.type) state = ST_PLAY; plat_unlock(); }
void eng_pause(int on) { plat_lock(); if (state != ST_STOP) state = on ? ST_PAUSE : ST_PLAY; plat_unlock(); }
void eng_stop(void)
{
    plat_lock();
    if (dec.type && state != ST_STOP) dec_seek(&dec, 0);
    state = ST_STOP; reset_input(0);
    plat_unlock();
}
void eng_seek(double s)
{
    plat_lock();
    if (dec.type) {
        if (dec.len > 0 && s > dec.len - .1) s = dec.len - .1;
        if (s < 0) s = 0;
        dec_seek(&dec, s); reset_input(s);
    }
    plat_unlock();
}
int eng_state(void) { return state; }
int eng_finished(void) { return finished; }
double eng_len(void) { return dec.len; }
int eng_kbps(void) { return dec.type ? dec.kbps : 0; }
int eng_khz(void) { return dec.type ? dec.rate / 1000 : 0; }
int eng_channels(void) { return dec.type ? dec.ch : 0; }
void eng_latency(int f) { latency = f < 0 ? 0 : f > RING - VIS_N ? RING - VIS_N : f; }
double eng_pos(void)
{
    double p; plat_lock();
    p = dec.type ? base + in_p / dec.rate - (state == ST_PLAY ? latency / (double)OUT_RATE : 0) : 0;
    plat_unlock();
    return p < 0 ? 0 : p;
}
void eng_volume(int v, int b)
{
    float g = v / 100.f; g *= g;                   /* gentle taper */
    gl = g * (b > 0 ? (100 - b) / 100.f : 1);
    gr = g * (b < 0 ? (100 + b) / 100.f : 1);
}
void eng_eq(int on, const int band[11])
{
    int i;
    plat_lock();
    if (on && !eq_on) memset(z, 0, sizeof z);
    eq_on = on; preamp = powf(10, band[0] / 200.f);
    for (i = 0; i < 10; i++) {                     /* RBJ peaking filters */
        double A = pow(10, band[i+1] / 400.0), w = 2 * M_PI * freq[i] / OUT_RATE;
        double q = i < 5 ? 1.1 : i < 7 ? 1.2 : 2.5;
        double al = sin(w) / (2 * q), a0 = 1 + al / A;
        bq[i].flat = band[i+1] == 0;
        bq[i].b0 = (float)((1 + al * A) / a0); bq[i].b1 = (float)(-2 * cos(w) / a0);
        bq[i].b2 = (float)((1 - al * A) / a0); bq[i].a1 = bq[i].b1;
        bq[i].a2 = (float)((1 - al / A) / a0);
    }
    plat_unlock();
}

static int refill(void)        /* keep the last frames, append new ones */
{
    int keep_from = (int)in_p - 1, keep, got;
    if (keep_from < 0) keep_from = 0;
    keep = in_n - keep_from; if (keep < 0) keep = 0;
    memmove(in, in + keep_from * 2, (size_t)keep * 2 * sizeof(float));
    in_p -= keep_from; in_n = keep; base += keep_from / (double)dec.rate;
    if (eof) return 0;
    got = dec_read(&dec, in + in_n * 2, INBUF - in_n);
    if (got <= 0) { eof = 1; return 0; }
    in_n += got;
    return got;
}

void eng_render(int16_t *out, int frames)
{
    int i, b, c; double step;
    plat_lock();
    step = dec.type ? dec.rate / (double)OUT_RATE : 1;
    for (i = 0; i < frames; i++) {
        float s[2] = {0, 0};
        if (state == ST_PLAY && !finished) {
            int p = (int)in_p;
            if (p + 2 >= in_n && !eof) { refill(); p = (int)in_p; }
            if (p >= in_n) finished = 1;
            else {
                float t = (float)(in_p - p);
                int a = p ? p - 1 : 0, n1 = p + 1 < in_n ? p + 1 : p, n2 = p + 2 < in_n ? p + 2 : n1;
                for (c = 0; c < 2; c++) {          /* 4-point Hermite */
                    float y0 = in[a*2+c], y1 = in[p*2+c], y2 = in[n1*2+c], y3 = in[n2*2+c];
                    float c1 = .5f * (y2 - y0), c2 = y0 - 2.5f*y1 + 2*y2 - .5f*y3;
                    float c3 = .5f * (y3 - y0) + 1.5f * (y1 - y2);
                    s[c] = t == 0 ? y1 : ((c3*t + c2)*t + c1)*t + y1;
                }
                in_p += step;
            }
        }
        if (eq_on) for (c = 0; c < 2; c++) {
            float x = s[c] * preamp;
            for (b = 0; b < 10; b++) if (!bq[b].flat) {
                float y = bq[b].b0 * x + z[b][c][0];
                z[b][c][0] = bq[b].b1 * x - bq[b].a1 * y + z[b][c][1] + 1e-20f;
                z[b][c][1] = bq[b].b2 * x - bq[b].a2 * y;
                x = y;
            }
            s[c] = x;
        }
        ring[ring_w++ & (RING - 1)] = (s[0] + s[1]) * .5f;
        cl += (gl - cl) * .002f; cr += (gr - cr) * .002f;   /* no zipper noise */
        s[0] *= cl; s[1] *= cr;
        for (c = 0; c < 2; c++) {
            float v = s[c] * 32767.f;
            out[i*2+c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrintf(v));
        }
    }
    plat_unlock();
}

void eng_vis(float o[VIS_N])
{
    unsigned p; int i;
    plat_lock();
    p = ring_w - (unsigned)latency - VIS_N;
    for (i = 0; i < VIS_N; i++) o[i] = ring[(p + (unsigned)i) & (RING - 1)];
    plat_unlock();
}

void eng_spectrum(float bars[], int n)
{
    static float w[VIS_N]; float re[VIS_N], im[VIS_N]; int i, j, k, len;
    if (w[VIS_N/2] == 0) for (i = 0; i < VIS_N; i++) w[i] = .5f - .5f * cosf(2 * (float)M_PI * i / VIS_N);
    eng_vis(re);
    for (i = 0; i < VIS_N; i++) { re[i] *= w[i]; im[i] = 0; }
    for (i = 1, j = 0; i < VIS_N; i++) {
        int bit = VIS_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; }
    }
    for (len = 2; len <= VIS_N; len <<= 1) {
        float a = -2 * (float)M_PI / len, wr = cosf(a), wi = sinf(a);
        for (i = 0; i < VIS_N; i += len) {
            float cr_ = 1, ci = 0;
            for (k = 0; k < len / 2; k++) {
                int u = i + k, v = u + len / 2;
                float xr = re[v]*cr_ - im[v]*ci, xi = re[v]*ci + im[v]*cr_, t;
                re[v] = re[u] - xr; im[v] = im[u] - xi; re[u] += xr; im[u] += xi;
                t = cr_*wr - ci*wi; ci = cr_*wi + ci*wr; cr_ = t;
            }
        }
    }
    {   int prev = 1;
        for (i = 0; i < n; i++) {                  /* log-spaced bars, 60 Hz .. 16 kHz */
            float f1 = 60.f * powf(16000.f / 60.f, (i + 1) / (float)n), m = 0, db;
            int hi = (int)(f1 * VIS_N / OUT_RATE + .5f);
            if (hi <= prev) hi = prev + 1;
            if (hi > VIS_N / 2) hi = VIS_N / 2;
            for (k = prev; k < hi; k++) { float q = re[k]*re[k] + im[k]*im[k]; if (q > m) m = q; }
            prev = hi < VIS_N / 2 ? hi : VIS_N / 2 - 1;
            db = 10 * log10f(m / (VIS_N * VIS_N / 16.f) + 1e-9f) + i * 24.f / n;  /* treble tilt */
            db = (db + 54) / 54;
            bars[i] = db < 0 ? 0 : db > 1 ? 1 : db;
        }
    }
}
