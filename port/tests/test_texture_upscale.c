/* Fixtures and pack checks for tools/texture_pack/TextureUpscale.swift (#469).
 *   test_texture_upscale make  DUMPS
 *   test_texture_upscale check PACK sharp|authored|nearest
 * The pack contract is written out here, independently of the tool. */
#include "rsx_texture_layout.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define BCDECDEF static inline
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"

enum { GRADIENT, CUTOUT, NORMAL, EDGES };
typedef struct { const char* name; u32 format, w, h, levels; int rgba, kind, mutable; } Fixture;
static const Fixture k_fixture[] = {
    { "bc1 mips",         0x86, 16, 16, 5, 0, GRADIENT, 0 },
    { "bc2 npot tail",    0x87, 20, 12, 5, 0, GRADIENT, 0 },    /* one level is 2x+1 wide */
    { "bc3 cutout",       0x88, 64, 64, 3, 0, CUTOUT,   0 },
    { "argb8 mips",       0x85, 32, 32, 6, 0, GRADIENT, 0 },
    { "argb8 npot tiles", 0x85, 100, 60, 2, 1, EDGES,    0 },   /* several model tiles; a one-texel shift shows */
    { "argb8 cutout",     0x85, 48, 48, 1, 0, CUTOUT,   0 },    /* clear and solid texels share blocks */
    { "mutable",          0x86, 8, 8, 1, 0, GRADIENT, 1 },
    { "normal map",       0x85, 16, 16, 1, 0, NORMAL,   0 },
};
#define FIXTURES (sizeof k_fixture / sizeof k_fixture[0])

/* Smooth per-level pattern. Level 1 has its own colour, as authored mips may. */
static void texel(const Fixture* f, u32 m, u32 x, u32 y, u32 w, u32 h, u8 c[4])
{
    const float u = (x + .5f) / w, v = (y + .5f) / h;
    c[0] = (u8)(m == 1 ? 200 : 40 + 80 * u);
    c[1] = (u8)(60 + 90 * v);
    c[2] = (u8)(m == 1 ? 30 : 150 - 60 * u);
    c[3] = f->kind == CUTOUT ? ((x / 5 + y / 5) % 3 ? 255 : 0) : 255;
    if (!c[3]) c[0] += 110;     /* colour under alpha 0 must survive: filtering reads it */
    if (f->kind == EDGES && (x / 5 + y / 5) % 2) c[1] += 60;
    if (f->kind == NORMAL) {
        const float a = .4f * (u - .5f), b = .4f * (v - .5f), z = sqrtf(1 - a * a - b * b);
        c[0] = (u8)((a + 1) * 127.5f);
        c[1] = (u8)((b + 1) * 127.5f);
        c[2] = (u8)((z + 1) * 127.5f);
    }
}

static size_t make(const Fixture* f, u8 out[1 << 20], u8 key[16])
{
    static u8 guest[1 << 20];
    rsx_tex_level chain[RSX_MAX_TEXTURE_LEVELS];
    const u32 n = rsx_texture_mip_chain(f->format | 0x20, f->w, f->h, f->levels, 0, chain);
    memset(guest, 0, sizeof guest);
    for (u32 m = 0; m < n; m++) {
        const rsx_tex_level* l = &chain[m];
        const u32 step = f->format == 0x85 ? 1 : 4;     /* compressed: one colour per block */
        for (u32 y = 0; y < l->h; y += step) for (u32 x = 0; x < l->w; x += step) {
            u8 c[4], *to = guest + l->offset + y / step * l->tl.row_bytes;
            texel(f, m, x, y, l->w, l->h, c);
            if (step == 1) {
                const u8 argb[4] = { c[3], c[0], c[1], c[2] };
                memcpy(to + 4 * x, f->rgba ? c : argb, 4);
                continue;
            }
            to += x / 4 * l->tl.block_bytes;
            if (f->format == 0x87) memset(to, c[3], 8);
            if (f->format == 0x88) to[0] = to[1] = c[3];
            to += l->tl.block_bytes - 8;
            const u32 q = (u32)(c[0] >> 3) << 11 | (u32)(c[1] >> 2) << 5 | c[2] >> 3;
            to[0] = to[2] = (u8)q;
            to[1] = to[3] = (u8)(q >> 8);
        }
    }
    const size_t size = rsx_texture_hd_snapshot(out, 1 << 20, guest, sizeof guest, f->format | 0x20,
                                                f->w, f->h, f->levels, 0, f->rgba);
    if (!size) { fprintf(stderr, "FAIL: fixture %s\n", f->name); exit(1); }
    rsx_texture_hd_key(out, size, key);
    return size;
}

static void path_of(char out[1200], const char* dir, const u8 key[16], const char* ext)
{
    int n = snprintf(out, 1100, "%s/", dir);
    for (int i = 0; i < 16; i++) n += snprintf(out + n, 3, "%02x", key[i]);
    snprintf(out + n, 16, "%s", ext);
}

static u32 rd32(const u8* p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 mip(u32 v, u32 m) { return v >> m ? v >> m : 1; }

#define CHECK(ok, ...) do { if (!(ok)) { fprintf(stderr, "FAIL %s: ", f->name); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); return 1; } } while (0)

static int check(const Fixture* f, const char* pack, const char* mode)
{
    static u8 dump[1 << 20], file[1 << 20], src[1 << 18], dst[1 << 20];
    const int authored = !strcmp(mode, "authored"), nearest = !strcmp(mode, "nearest");
    u8 key[16];
    char path[1200];
    make(f, dump, key);
    path_of(path, pack, key, ".rsxbc7");
    if (f->mutable || f->kind == NORMAL) { CHECK(access(path, F_OK), "must not be converted"); return 0; }

    FILE* in = fopen(path, "rb");
    CHECK(in, "no pack entry");
    const size_t size = fread(file, 1, sizeof file, in);
    fclose(in);
    const u32 levels = rd32(dump + 20), w = f->w * 2, h = f->h * 2;
    size_t payload = 0;
    for (u32 m = 0; m < levels; m++) payload += 16ull * ((mip(w, m) + 3) / 4) * ((mip(h, m) + 3) / 4);
    CHECK(size == 80 + payload, "%zu bytes, want %zu", size, 80 + payload);
    CHECK(!memcmp(file, "RSXBC701", 8) && !memcmp(file + 8, key, 16) && !memcmp(file + 24, dump + 8, 24), "identity");
    const u32 want[] = { 2, w, h, levels, 1, 1, (u32)payload, 0 };
    for (u32 i = 0; i < 8; i++) CHECK(rd32(file + 48 + 4 * i) == want[i], "header field %u", i);

    rsx_tex_level chain[RSX_MAX_TEXTURE_LEVELS];
    rsx_texture_mip_chain(f->format | 0x20, f->w, f->h, levels, 0, chain);
    const u8 *from = dump + 32, *block = file + 80;
    for (u32 m = 0; m < levels; m++) {
        const u32 dw = mip(w, m), dh = mip(h, m), bw = (dw + 3) / 4;
        for (u32 y = 0; y < dh; y++) for (u32 x = 0; x < dw; x++) {
            u8 t[64];
            bcdec_bc7(block + 16 * (y / 4 * bw + x / 4), t, 16);
            memcpy(dst + 4 * (y * dw + x), t + 4 * (y % 4 * 4 + x % 4), 4);
        }
        block += 16 * bw * ((dh + 3) / 4);

        if (!authored || m != 1) {      /* authored: level 1 still compares with source level 0 */
            const rsx_tex_level* l = &chain[authored && m ? m - 1 : m];
            if (f->format == 0x85) rsx_texture_decode(src, l->w * 4, from, l->w, l->h, &l->tl, f->rgba);
            else rsx_texture_decode_bc_rgba8(src, l->w * 4, from, l->w, l->h, &l->tl);
            from += (size_t)l->tl.dst_row_bytes * l->tl.rows;
        }
        const u32 at = authored && m ? m - 1 : m, sw = chain[at].w, sh = chain[at].h;
        const int exact = at != m || (nearest && dw == 2 * sw && dh == 2 * sh);
        double sum[4] = { 0 }, ref[4] = { 0 }, covered = 0, solid = 0;
        int worst = 0;
        for (u32 y = 0; y < dh; y++) for (u32 x = 0; x < dw; x++) {
            const u8 *a = dst + 4 * (y * dw + x), *b = src + 4 * (y * sh / dh * sw + x * sw / dw);
            for (int c = 0; c < 4; c++) {
                sum[c] += a[c]; ref[c] += b[c];
                if (c < 3 && abs(a[c] - b[c]) > worst) worst = abs(a[c] - b[c]);
            }
            covered += a[3] >= 128; solid += b[3] >= 128;
        }
        const double count = (double)dw * dh;
        for (int c = 0; c < 4; c++)
            CHECK(fabs(sum[c] - ref[c]) / count < 4, "level %u channel %d mean %.1f, want %.1f", m, c, sum[c] / count, ref[c] / count);
        CHECK(fabs(covered - solid) / count < .02, "level %u alpha coverage %.3f, want %.3f", m, covered / count, solid / count);
        /* One block cannot hold a whole two-axis gradient, so tiny levels only check the means. */
        CHECK(!exact || dw < 8 || worst <= (dw < 32 ? 20 : 12), "level %u is off by %d", m, worst);
    }
    return 0;
}

int main(int argc, char** argv)
{
    static u8 dump[1 << 20];
    if (argc == 4 && !strcmp(argv[1], "check")) {
        int bad = 0;
        for (u32 i = 0; i < FIXTURES; i++) bad += check(&k_fixture[i], argv[2], argv[3]);
        if (!bad) printf("PASS: %s pack contract, decode, coverage and skips\n", argv[3]);
        return bad != 0;
    }
    if (argc != 3 || strcmp(argv[1], "make")) return 2;
    char path[1200];
    snprintf(path, sizeof path, "%s/manifest.jsonl", argv[2]);
    FILE* manifest = fopen(path, "w");
    if (!manifest) return 1;
    for (u32 i = 0; i < FIXTURES; i++) {
        u8 key[16];
        const size_t size = make(&k_fixture[i], dump, key);
        path_of(path, argv[2], key, ".rsxdump");
        FILE* out = fopen(path, "wb");
        if (!out || fwrite(dump, 1, size, out) != size || fclose(out)) return 1;
        const char* name = strrchr(path, '/') + 1;
        fprintf(manifest, "{\"event\":\"candidate\",\"key\":\"%.32s\"}\n", name);
        if (k_fixture[i].mutable)
            fprintf(manifest, "{\"event\":\"mutable\",\"key\":\"%.32s\",\"reason\":\"write\",\"frame\":9}\n", name);
    }
    return fclose(manifest) != 0;
}
