// BCn texture decoding on the CPU, for GPUs whose Vulkan driver has no block-compressed formats (textureCompressionBC off: PowerVR, Mali).
// PEANUTS: new file. Decodes the BC1, BC2, BC3, BC4, BC5 and BC7 blocks of a texture into the uncompressed texels its image holds instead (vka_tex.c, vka_fmt.dec):
// RGBA8 for BC1, BC2, BC3 and BC7, R8 for BC4, RG8 for BC5 (SNORM for the signed variants). BC6H is not decoded here. Pure C: no Vulkan, no globals, so
// dm/gfx/tests can run it on a PC. The block layouts are those of the Khronos Data Format Specification (section 19, "BC1 to BC7").
//
// Rounding: BC1 to BC5 interpolate with integer division as Direct3D's reference rasterizer does; BC7 with the 64-step weights of its specification.
#ifndef VKA_BCDEC_H
#define VKA_BCDEC_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { BCD_NONE = 0, BCD_BC1_RGB, BCD_BC1_RGBA, BCD_BC2, BCD_BC3, BCD_BC4U, BCD_BC4S, BCD_BC5U, BCD_BC5S, BCD_BC7 };

// Bytes of one decoded texel of kind k (0 for none)
static inline unsigned bcd_texel_bytes(int k) {
    switch (k) {
    case BCD_BC1_RGB: case BCD_BC1_RGBA: case BCD_BC2: case BCD_BC3: case BCD_BC7: return 4;
    case BCD_BC4U: case BCD_BC4S: return 1;
    case BCD_BC5U: case BCD_BC5S: return 2;
    default: return 0;
    }
}
// Bytes of one compressed block of kind k
static inline unsigned bcd_block_bytes(int k) {
    switch (k) {
    case BCD_BC1_RGB: case BCD_BC1_RGBA: case BCD_BC4U: case BCD_BC4S: return 8;
    case BCD_BC2: case BCD_BC3: case BCD_BC5U: case BCD_BC5S: case BCD_BC7: return 16;
    default: return 0;
    }
}

// ---------- BC1 colour block (also the colour half of BC2 and BC3) ----------
// four: BC2 and BC3 colour blocks always use the four-colour mode. rgba_punch: in BC1's three-colour mode index 3 is transparent black (BC1_RGBA) rather than opaque black (BC1_RGB)
static void bcd_color_block(const uint8_t *b, int four, int rgba_punch, uint8_t pal[4][4]) {
    unsigned c0 = b[0] | (unsigned)b[1] << 8, c1 = b[2] | (unsigned)b[3] << 8;
    for (int k = 0; k < 2; k++) {
        unsigned c = k ? c1 : c0, r = (c >> 11) & 31, g = (c >> 5) & 63, bl = c & 31;
        pal[k][0] = (uint8_t)((r << 3) | (r >> 2)); pal[k][1] = (uint8_t)((g << 2) | (g >> 4)); pal[k][2] = (uint8_t)((bl << 3) | (bl >> 2)); pal[k][3] = 255;
    }
    if (c0 > c1 || four) {
        for (int ch = 0; ch < 3; ch++) { pal[2][ch] = (uint8_t)((2 * pal[0][ch] + pal[1][ch]) / 3); pal[3][ch] = (uint8_t)((pal[0][ch] + 2 * pal[1][ch]) / 3); }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int ch = 0; ch < 3; ch++) { pal[2][ch] = (uint8_t)((pal[0][ch] + pal[1][ch]) / 2); pal[3][ch] = 0; }
        pal[2][3] = 255; pal[3][3] = rgba_punch ? 0 : 255;
    }
}
static void bcd_color_pixels(const uint8_t *b, const uint8_t pal[4][4], uint8_t *out /* 16 RGBA texels */) {
    uint32_t idx = b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    for (int i = 0; i < 16; i++) memcpy(out + 4 * i, pal[(idx >> (2 * i)) & 3], 4);
}

// ---------- BC4 / BC5 channel block ----------
static void bcd_chan_u(const uint8_t *b, uint8_t out[16]) {
    unsigned a0 = b[0], a1 = b[1]; uint8_t pal[8]; pal[0] = (uint8_t)a0; pal[1] = (uint8_t)a1;
    if (a0 > a1) for (unsigned i = 1; i < 7; i++) pal[1 + i] = (uint8_t)(((7 - i) * a0 + i * a1) / 7);
    else { for (unsigned i = 1; i < 5; i++) pal[1 + i] = (uint8_t)(((5 - i) * a0 + i * a1) / 5); pal[6] = 0; pal[7] = 255; }
    uint64_t bits = 0; for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
    for (int i = 0; i < 16; i++) out[i] = pal[(bits >> (3 * i)) & 7];
}
static void bcd_chan_s(const uint8_t *b, uint8_t out[16]) {   // out holds the int8 values
    int a0 = (int8_t)b[0], a1 = (int8_t)b[1]; int8_t pal[8];
    if (a0 < -127) a0 = -127;
    if (a1 < -127) a1 = -127;
    pal[0] = (int8_t)a0; pal[1] = (int8_t)a1;
    if (a0 > a1) for (int i = 1; i < 7; i++) pal[1 + i] = (int8_t)(((7 - i) * a0 + i * a1) / 7);
    else { for (int i = 1; i < 5; i++) pal[1 + i] = (int8_t)(((5 - i) * a0 + i * a1) / 5); pal[6] = -127; pal[7] = 127; }
    uint64_t bits = 0; for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
    for (int i = 0; i < 16; i++) out[i] = (uint8_t)pal[(bits >> (3 * i)) & 7];
}

// ---------- BC7 ----------
static const uint32_t bcd_part2[64] = {
    0x50505050, 0x40404040, 0x54545454, 0x54505040,
    0x50404000, 0x55545450, 0x55545040, 0x54504000,
    0x50400000, 0x55555450, 0x55544000, 0x54400000,
    0x55555440, 0x55550000, 0x55555500, 0x55000000,
    0x55150100, 0x00004054, 0x15010000, 0x00405054,
    0x00004050, 0x15050100, 0x05010000, 0x40505054,
    0x00404050, 0x05010100, 0x14141414, 0x05141450,
    0x01155440, 0x00555500, 0x15014054, 0x05414150,
    0x44444444, 0x55005500, 0x11441144, 0x05055050,
    0x05500550, 0x11114444, 0x41144114, 0x44111144,
    0x15055054, 0x01055040, 0x05041050, 0x05455150,
    0x14414114, 0x50050550, 0x41411414, 0x00141400,
    0x00041504, 0x00105410, 0x10541000, 0x04150400,
    0x50410514, 0x41051450, 0x05415014, 0x14054150,
    0x41050514, 0x41505014, 0x40011554, 0x54150140,
    0x50505500, 0x00555050, 0x15151010, 0x54540404,
};
static const uint32_t bcd_part3[64] = {
    0xaa685050, 0x6a5a5040, 0x5a5a4200, 0x5450a0a8,
    0xa5a50000, 0xa0a05050, 0x5555a0a0, 0x5a5a5050,
    0xaa550000, 0xaa555500, 0xaaaa5500, 0x90909090,
    0x94949494, 0xa4a4a4a4, 0xa9a59450, 0x2a0a4250,
    0xa5945040, 0x0a425054, 0xa5a5a500, 0x55a0a0a0,
    0xa8a85454, 0x6a6a4040, 0xa4a45000, 0x1a1a0500,
    0x0050a4a4, 0xaaa59090, 0x14696914, 0x69691400,
    0xa08585a0, 0xaa821414, 0x50a4a450, 0x6a5a0200,
    0xa9a58000, 0x5090a0a8, 0xa8a09050, 0x24242424,
    0x00aa5500, 0x24924924, 0x24499224, 0x50a50a50,
    0x500aa550, 0xaaaa4444, 0x66660000, 0xa5a0a5a0,
    0x50a050a0, 0x69286928, 0x44aaaa44, 0x66666600,
    0xaa444444, 0x54a854a8, 0x95809580, 0x96969600,
    0xa85454a8, 0x80959580, 0xaa141414, 0x96960000,
    0xaaaa1414, 0xa05050a0, 0xa0a5a5a0, 0x96000000,
    0x40804080, 0xa9a8a9a8, 0xaaaaaa44, 0x2a4a5254,
};
static const uint8_t bcd_w2[4] = {0, 21, 43, 64};
static const uint8_t bcd_w3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
static const uint8_t bcd_w4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
// Index of the pixel whose index has one bit fewer, in the second (and third) subset of a partition
static const uint8_t bcd_anchor2[64] = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
                                        15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15};
static const uint8_t bcd_anchor3a[64] = {3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
                                         8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3};
static const uint8_t bcd_anchor3b[64] = {15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8,
                                         15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8};

static inline uint32_t bcd_get(uint64_t lo, uint64_t hi, int pos, int n) {   // n bits at bit pos of the 128-bit block (n <= 32)
    uint64_t m = ((uint64_t)1 << n) - 1;
    if (pos + n <= 64) return (uint32_t)((lo >> pos) & m);
    if (pos >= 64) return (uint32_t)((hi >> (pos - 64)) & m);
    return (uint32_t)(((lo >> pos) | (hi << (64 - pos))) & m);
}
static inline int bcd_lerp(int a, int b, int w) { return ((64 - w) * a + w * b + 32) >> 6; }
static inline int bcd_unq(int v, int bits) { return bits >= 8 ? v : (v << (8 - bits)) | (v >> (2 * bits - 8)); }

static void bcd_bc7(const uint8_t *blk, uint8_t out[64]) {   // out: 16 RGBA texels
    static const uint8_t NS[8] = {3, 2, 3, 2, 1, 1, 1, 2}, PB[8] = {4, 6, 6, 6, 0, 0, 0, 6}, RB[8] = {0, 0, 0, 0, 2, 2, 0, 0}, ISB[8] = {0, 0, 0, 0, 1, 0, 0, 0},
                                 CB[8] = {4, 6, 5, 7, 5, 7, 7, 5}, AB[8] = {0, 0, 0, 0, 6, 8, 7, 5}, EPB[8] = {1, 0, 0, 1, 0, 0, 1, 1}, SPB[8] = {0, 1, 0, 0, 0, 0, 0, 0},
                                 IB[8] = {3, 3, 2, 2, 2, 2, 4, 2}, IB2[8] = {0, 0, 0, 0, 3, 2, 0, 0};
    uint64_t lo, hi; memcpy(&lo, blk, 8); memcpy(&hi, blk + 8, 8);   // (little-endian hosts: Android and the PCs the tests run on)
    int mode = 0; while (mode < 8 && !((lo >> mode) & 1)) mode++;
    if (mode == 8) { memset(out, 0, 64); return; }   // the reserved mode reads as transparent black
    int pos = mode + 1, ns = NS[mode], ne = ns * 2;
    unsigned part = bcd_get(lo, hi, pos, PB[mode]); pos += PB[mode];
    unsigned rot = bcd_get(lo, hi, pos, RB[mode]); pos += RB[mode];
    unsigned isb = bcd_get(lo, hi, pos, ISB[mode]); pos += ISB[mode];
    int ep[6][4];
    for (int ch = 0; ch < 3; ch++) for (int e = 0; e < ne; e++) { ep[e][ch] = (int)bcd_get(lo, hi, pos, CB[mode]); pos += CB[mode]; }
    for (int e = 0; e < ne; e++) ep[e][3] = 255;
    if (AB[mode]) for (int e = 0; e < ne; e++) { ep[e][3] = (int)bcd_get(lo, hi, pos, AB[mode]); pos += AB[mode]; }
    int pbit[6] = {0, 0, 0, 0, 0, 0}, haspb = EPB[mode] || SPB[mode];
    if (EPB[mode]) for (int e = 0; e < ne; e++) { pbit[e] = (int)bcd_get(lo, hi, pos, 1); pos += 1; }
    else if (SPB[mode]) for (int s = 0; s < ns; s++) { pbit[2 * s] = pbit[2 * s + 1] = (int)bcd_get(lo, hi, pos, 1); pos += 1; }
    int cbits = CB[mode] + haspb, abits = AB[mode] ? AB[mode] + haspb : 0;
    for (int e = 0; e < ne; e++) {
        for (int ch = 0; ch < 3; ch++) { int v = ep[e][ch]; if (haspb) v = (v << 1) | pbit[e]; ep[e][ch] = bcd_unq(v, cbits); }
        if (abits) { int v = ep[e][3]; if (haspb) v = (v << 1) | pbit[e]; ep[e][3] = bcd_unq(v, abits); }
    }
    uint32_t pmap = ns == 1 ? 0 : ns == 2 ? bcd_part2[part] : bcd_part3[part];
    int anc[3] = {0, ns == 2 ? bcd_anchor2[part] : ns == 3 ? bcd_anchor3a[part] : 0, ns == 3 ? bcd_anchor3b[part] : 0};
    uint8_t ia[16], ib[16];
    for (int i = 0; i < 16; i++) {   // the first set of indices
        int s = (pmap >> (2 * i)) & 3, n = IB[mode] - (i == anc[s] ? 1 : 0);   // (the anchor texel of each subset has no top bit)
        ia[i] = (uint8_t)bcd_get(lo, hi, pos, n); pos += n;
    }
    if (IB2[mode]) for (int i = 0; i < 16; i++) { int n = IB2[mode] - (i == 0 ? 1 : 0); ib[i] = (uint8_t)bcd_get(lo, hi, pos, n); pos += n; }
    // (the sets as colour and alpha: mode 4's index selection bit gives the colour the 3-bit set)
    const uint8_t *ci = ia, *ai = IB2[mode] ? ib : ia; int cn = IB[mode], an = IB2[mode] ? IB2[mode] : IB[mode];
    if (IB2[mode] && isb) { ci = ib; ai = ia; cn = IB2[mode]; an = IB[mode]; }
    for (int i = 0; i < 16; i++) {
        int s = (pmap >> (2 * i)) & 3;
        int wc = cn == 2 ? bcd_w2[ci[i]] : cn == 3 ? bcd_w3[ci[i]] : bcd_w4[ci[i]];
        int wa = an == 2 ? bcd_w2[ai[i]] : an == 3 ? bcd_w3[ai[i]] : bcd_w4[ai[i]];
        int px[4];
        for (int ch = 0; ch < 3; ch++) px[ch] = bcd_lerp(ep[2 * s][ch], ep[2 * s + 1][ch], wc);
        px[3] = bcd_lerp(ep[2 * s][3], ep[2 * s + 1][3], wa);
        if (rot) { int t = px[3]; px[3] = px[rot - 1]; px[rot - 1] = t; }
        for (int ch = 0; ch < 4; ch++) out[4 * i + ch] = (uint8_t)px[ch];
    }
}

// ---------- One block, and a whole image ----------
// One block into 16 texels of bcd_texel_bytes(k) each, row-major
static void bcd_block(int k, const uint8_t *b, uint8_t *out) {
    uint8_t pal[4][4];
    switch (k) {
    case BCD_BC1_RGB: case BCD_BC1_RGBA: bcd_color_block(b, 0, k == BCD_BC1_RGBA, pal); bcd_color_pixels(b, pal, out); break;
    case BCD_BC2: {
        bcd_color_block(b + 8, 1, 0, pal); bcd_color_pixels(b + 8, pal, out);
        for (int i = 0; i < 16; i++) { unsigned a = (b[i >> 1] >> (4 * (i & 1))) & 15; out[4 * i + 3] = (uint8_t)(a * 17); }
        break; }
    case BCD_BC3: {
        uint8_t al[16]; bcd_color_block(b + 8, 1, 0, pal); bcd_color_pixels(b + 8, pal, out); bcd_chan_u(b, al);
        for (int i = 0; i < 16; i++) out[4 * i + 3] = al[i];
        break; }
    case BCD_BC4U: bcd_chan_u(b, out); break;
    case BCD_BC4S: bcd_chan_s(b, out); break;
    case BCD_BC5U: case BCD_BC5S: {
        uint8_t r[16], g[16];
        if (k == BCD_BC5U) { bcd_chan_u(b, r); bcd_chan_u(b + 8, g); } else { bcd_chan_s(b, r); bcd_chan_s(b + 8, g); }
        for (int i = 0; i < 16; i++) { out[2 * i] = r[i]; out[2 * i + 1] = g[i]; }
        break; }
    case BCD_BC7: bcd_bc7(b, out); break;
    default: break;
    }
}
// A w x h image whose blocks are in src (blocks of a row after one another, ((w + 3) / 4) of them, src_pitch bytes a row of blocks) into dst, dst_pitch bytes a row of texels;
// texels past the edge of an image whose size is not a multiple of 4 are left out. Returns the bytes written a row (0 for a kind it does not decode)
static size_t bcd_image(int k, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, uint8_t *dst, size_t dst_pitch) {
    unsigned tb = bcd_texel_bytes(k), bb = bcd_block_bytes(k);
    if (!tb || !bb || !w || !h) return 0;
    uint32_t bx = (w + 3) / 4, by = (h + 3) / 4; uint8_t tmp[64];
    for (uint32_t y = 0; y < by; y++) {
        const uint8_t *row = src + (size_t)y * src_pitch;
        uint32_t ph = h - y * 4 < 4 ? h - y * 4 : 4;
        for (uint32_t x = 0; x < bx; x++) {
            bcd_block(k, row + (size_t)x * bb, tmp);
            uint32_t pw = w - x * 4 < 4 ? w - x * 4 : 4;
            for (uint32_t j = 0; j < ph; j++) memcpy(dst + (size_t)(y * 4 + j) * dst_pitch + (size_t)x * 4 * tb, tmp + (size_t)j * 4 * tb, (size_t)pw * tb);
        }
    }
    return (size_t)w * tb;
}
#endif
