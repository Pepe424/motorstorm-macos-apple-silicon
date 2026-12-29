/* BC7 blocks with alpha for TextureUpscale.swift (#469).
 *
 * libate weights colour error by alpha, so RGB under alpha 0 is arbitrary. Here alpha is often a
 * mask and filtering reads the texels beside a cut-out, so every channel must count the same.
 * This tries the one-subset modes 4, 5 and 6 and keeps the caller's block when that is closer. */
#include "bc7_alpha.h"
#include <string.h>
#define BCDECDEF static inline
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"

static const uint8_t k_weight[5][16] = {
    [2] = { 0, 21, 43, 64 },
    [3] = { 0, 9, 18, 27, 37, 46, 55, 64 },
    [4] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 },
};

typedef struct { uint8_t end[2][4], p[2], index[16]; float error; } Line;

/* Nearest endpoint code of `bits` bits for v in 0..255, and the value it decodes to. */
static int quantize(float v, int bits, int p, int* value)
{
    const int max = (1 << bits) - 1;
    const float code = p < 0 ? v * max / 255 : (v - p) / 2;
    const int q = code <= 0 ? 0 : code >= max ? max : (int)(code + .5f);
    *value = p < 0 ? q << (8 - bits) | q >> (2 * bits - 8) : q << 1 | p;
    return q;
}

/* Channels [first, first + n) on one line: principal axis, then refit the ends to the indices. */
static Line fit(const uint8_t px[64], int first, int n, int index_bits, int bits, int with_p)
{
    const int steps = 1 << index_bits;
    const uint8_t* w = k_weight[index_bits];
    float mean[4] = { 0 }, cov[4][4] = { { 0 } }, axis[4], end[2][4], lo = 0, hi = 0;
    for (int i = 0; i < 16; i++) for (int c = 0; c < n; c++) mean[c] += px[4 * i + first + c] / 16.f;
    for (int i = 0; i < 16; i++) for (int a = 0; a < n; a++) for (int b = 0; b < n; b++)
        cov[a][b] += (px[4 * i + first + a] - mean[a]) * (px[4 * i + first + b] - mean[b]);
    int widest = 0;
    for (int a = 1; a < n; a++) if (cov[a][a] > cov[widest][widest]) widest = a;
    memcpy(axis, cov[widest], sizeof axis);     /* a start that is not orthogonal to the principal axis */
    for (int round = 0; round < 8; round++) {
        float next[4] = { 0 }, top = 0;
        for (int a = 0; a < n; a++) {
            for (int b = 0; b < n; b++) next[a] += cov[a][b] * axis[b];
            const float size = next[a] < 0 ? -next[a] : next[a];
            if (size > top) top = size;
        }
        if (top == 0) break;
        for (int a = 0; a < n; a++) axis[a] = next[a] / top;
    }
    float square = 0;
    for (int c = 0; c < n; c++) square += axis[c] * axis[c];
    for (int i = 0; i < 16 && square > 0; i++) {
        float t = 0;
        for (int c = 0; c < n; c++) t += (px[4 * i + first + c] - mean[c]) * axis[c] / square;
        if (t < lo) lo = t;
        if (t > hi) hi = t;
    }
    for (int c = 0; c < n; c++) { end[0][c] = mean[c] + lo * axis[c]; end[1][c] = mean[c] + hi * axis[c]; }

    Line best = { .error = 1e30f };
    for (int round = 0; round < 4; round++) {
        Line now = { .error = 0 };
        int value[2][4];
        for (int e = 0; e < 2; e++) {
            float least = 1e30f;
            for (int p = with_p ? 0 : -1; p < (with_p ? 2 : 0); p++) {
                int code[4], v[4];
                float error = 0;
                for (int c = 0; c < n; c++) {
                    code[c] = quantize(end[e][c], bits, p, &v[c]);
                    error += (v[c] - end[e][c]) * (v[c] - end[e][c]);
                }
                if (error >= least) continue;
                least = error;
                now.p[e] = p > 0;
                for (int c = 0; c < n; c++) { now.end[e][c] = (uint8_t)code[c]; value[e][c] = v[c]; }
            }
        }
        int palette[16][4];
        for (int s = 0; s < steps; s++) for (int c = 0; c < n; c++)
            palette[s][c] = ((64 - w[s]) * value[0][c] + w[s] * value[1][c] + 32) >> 6;
        float aa = 0, ab = 0, bb = 0, ax[4] = { 0 }, bx[4] = { 0 };
        for (int i = 0; i < 16; i++) {
            int least = 1 << 30;
            for (int s = 0; s < steps; s++) {
                int error = 0;
                for (int c = 0; c < n; c++) { const int d = px[4 * i + first + c] - palette[s][c]; error += d * d; }
                if (error < least) { least = error; now.index[i] = (uint8_t)s; }
            }
            now.error += (float)least;
            const float b = w[now.index[i]] / 64.f, a = 1 - b;
            aa += a * a; ab += a * b; bb += b * b;
            for (int c = 0; c < n; c++) { ax[c] += a * px[4 * i + first + c]; bx[c] += b * px[4 * i + first + c]; }
        }
        if (now.error < best.error) best = now;
        const float det = aa * bb - ab * ab;
        if (best.error == 0 || det < 1e-4f) break;
        for (int c = 0; c < n; c++) {
            end[0][c] = (bb * ax[c] - ab * bx[c]) / det;
            end[1][c] = (aa * bx[c] - ab * ax[c]) / det;
        }
    }
    if (best.index[0] >> (index_bits - 1)) {    /* the first index is stored without its top bit */
        for (int c = 0; c < n; c++) { const uint8_t t = best.end[0][c]; best.end[0][c] = best.end[1][c]; best.end[1][c] = t; }
        const uint8_t t = best.p[0]; best.p[0] = best.p[1]; best.p[1] = t;
        for (int i = 0; i < 16; i++) best.index[i] = (uint8_t)(steps - 1 - best.index[i]);
    }
    return best;
}

typedef struct { uint8_t* out; int at; } Bits;
static void put(Bits* b, unsigned v, int n)
{
    for (int i = 0; i < n; i++, b->at++) b->out[b->at >> 3] |= (uint8_t)((v >> i & 1) << (b->at & 7));
}
static void put_ends(Bits* b, const Line* l, int n, int bits)
{
    for (int c = 0; c < n; c++) { put(b, l->end[0][c], bits); put(b, l->end[1][c], bits); }
}
static void put_indices(Bits* b, const Line* l, int bits)
{
    for (int i = 0; i < 16; i++) put(b, l->index[i], bits - !i);
}

static long block_error(const uint8_t block[16], const uint8_t px[64])
{
    uint8_t t[64];
    long sum = 0;
    bcdec_bc7(block, t, 16);
    for (int i = 0; i < 64; i++) sum += (t[i] - px[i]) * (t[i] - px[i]);
    return sum;
}

void bc7_alpha_block(const uint8_t px[64], uint8_t block[16])
{
    uint8_t made[4][16] = { { 0 } };
    const Line all = fit(px, 0, 4, 4, 7, 1);
    Bits b = { made[0], 0 };
    put(&b, 1u << 6, 7);
    put_ends(&b, &all, 4, 7);
    put(&b, all.p[0], 1); put(&b, all.p[1], 1);
    put_indices(&b, &all, 4);

    const Line rgb7 = fit(px, 0, 3, 2, 7, 0), a8 = fit(px, 3, 1, 2, 8, 0);
    b = (Bits){ made[1], 0 };
    put(&b, 1u << 5, 6 + 2);                    /* mode 5, no channel rotation */
    put_ends(&b, &rgb7, 3, 7); put_ends(&b, &a8, 1, 8);
    put_indices(&b, &rgb7, 2); put_indices(&b, &a8, 2);

    for (int wide = 0; wide < 2; wide++) {      /* mode 4: 3-bit indices for alpha, then for colour */
        const Line rgb = fit(px, 0, 3, 2 + wide, 5, 0), a = fit(px, 3, 1, 3 - wide, 6, 0);
        b = (Bits){ made[2 + wide], 0 };
        put(&b, 1u << 4, 5 + 2); put(&b, (unsigned)wide, 1);
        put_ends(&b, &rgb, 3, 5); put_ends(&b, &a, 1, 6);
        put_indices(&b, wide ? &a : &rgb, 2); put_indices(&b, wide ? &rgb : &a, 3);
    }

    long least = block_error(block, px);
    for (int i = 0; i < 4; i++) {
        const long error = block_error(made[i], px);
        if (error < least) { least = error; memcpy(block, made[i], 16); }
    }
}
