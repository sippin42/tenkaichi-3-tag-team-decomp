/* tt_gcm.c - AES-256-GCM decryption for the shop's files (part T2 of the shop client). See tt_gcm.h.
 * From the recon S3 prototype (branch recon_s3, a285f63: NIST + 200 OpenSSL vectors + real backend blobs), made a
 * module: constant tables (thread-safe, nothing computed at run time), the tag checked first, sealing for tests only.
 * Checked by port/tests/shop (NIST / McGrew-Viega cases 13-16, 200 fixed vectors of node's OpenSSL, the backend's own
 * blobs, tampering refused). */
#include "tt_gcm.h"
#include <string.h>

/* ---- AES-256 (FIPS-197), the forward cipher only (GCM never needs the inverse) ---- */
/* The S-box, and Te0 = (2s, s, s, 3s) of each byte: SubBytes + MixColumns of one column; Te1..3 are its rotations.
   (Generated from the field arithmetic; any wrong entry fails the NIST cases of port/tests/shop.) */
static const uint8_t kSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};
static const uint32_t kTe0[256] = {
    0xc66363a5, 0xf87c7c84, 0xee777799, 0xf67b7b8d, 0xfff2f20d, 0xd66b6bbd, 0xde6f6fb1, 0x91c5c554,
    0x60303050, 0x02010103, 0xce6767a9, 0x562b2b7d, 0xe7fefe19, 0xb5d7d762, 0x4dababe6, 0xec76769a,
    0x8fcaca45, 0x1f82829d, 0x89c9c940, 0xfa7d7d87, 0xeffafa15, 0xb25959eb, 0x8e4747c9, 0xfbf0f00b,
    0x41adadec, 0xb3d4d467, 0x5fa2a2fd, 0x45afafea, 0x239c9cbf, 0x53a4a4f7, 0xe4727296, 0x9bc0c05b,
    0x75b7b7c2, 0xe1fdfd1c, 0x3d9393ae, 0x4c26266a, 0x6c36365a, 0x7e3f3f41, 0xf5f7f702, 0x83cccc4f,
    0x6834345c, 0x51a5a5f4, 0xd1e5e534, 0xf9f1f108, 0xe2717193, 0xabd8d873, 0x62313153, 0x2a15153f,
    0x0804040c, 0x95c7c752, 0x46232365, 0x9dc3c35e, 0x30181828, 0x379696a1, 0x0a05050f, 0x2f9a9ab5,
    0x0e070709, 0x24121236, 0x1b80809b, 0xdfe2e23d, 0xcdebeb26, 0x4e272769, 0x7fb2b2cd, 0xea75759f,
    0x1209091b, 0x1d83839e, 0x582c2c74, 0x341a1a2e, 0x361b1b2d, 0xdc6e6eb2, 0xb45a5aee, 0x5ba0a0fb,
    0xa45252f6, 0x763b3b4d, 0xb7d6d661, 0x7db3b3ce, 0x5229297b, 0xdde3e33e, 0x5e2f2f71, 0x13848497,
    0xa65353f5, 0xb9d1d168, 0x00000000, 0xc1eded2c, 0x40202060, 0xe3fcfc1f, 0x79b1b1c8, 0xb65b5bed,
    0xd46a6abe, 0x8dcbcb46, 0x67bebed9, 0x7239394b, 0x944a4ade, 0x984c4cd4, 0xb05858e8, 0x85cfcf4a,
    0xbbd0d06b, 0xc5efef2a, 0x4faaaae5, 0xedfbfb16, 0x864343c5, 0x9a4d4dd7, 0x66333355, 0x11858594,
    0x8a4545cf, 0xe9f9f910, 0x04020206, 0xfe7f7f81, 0xa05050f0, 0x783c3c44, 0x259f9fba, 0x4ba8a8e3,
    0xa25151f3, 0x5da3a3fe, 0x804040c0, 0x058f8f8a, 0x3f9292ad, 0x219d9dbc, 0x70383848, 0xf1f5f504,
    0x63bcbcdf, 0x77b6b6c1, 0xafdada75, 0x42212163, 0x20101030, 0xe5ffff1a, 0xfdf3f30e, 0xbfd2d26d,
    0x81cdcd4c, 0x180c0c14, 0x26131335, 0xc3ecec2f, 0xbe5f5fe1, 0x359797a2, 0x884444cc, 0x2e171739,
    0x93c4c457, 0x55a7a7f2, 0xfc7e7e82, 0x7a3d3d47, 0xc86464ac, 0xba5d5de7, 0x3219192b, 0xe6737395,
    0xc06060a0, 0x19818198, 0x9e4f4fd1, 0xa3dcdc7f, 0x44222266, 0x542a2a7e, 0x3b9090ab, 0x0b888883,
    0x8c4646ca, 0xc7eeee29, 0x6bb8b8d3, 0x2814143c, 0xa7dede79, 0xbc5e5ee2, 0x160b0b1d, 0xaddbdb76,
    0xdbe0e03b, 0x64323256, 0x743a3a4e, 0x140a0a1e, 0x924949db, 0x0c06060a, 0x4824246c, 0xb85c5ce4,
    0x9fc2c25d, 0xbdd3d36e, 0x43acacef, 0xc46262a6, 0x399191a8, 0x319595a4, 0xd3e4e437, 0xf279798b,
    0xd5e7e732, 0x8bc8c843, 0x6e373759, 0xda6d6db7, 0x018d8d8c, 0xb1d5d564, 0x9c4e4ed2, 0x49a9a9e0,
    0xd86c6cb4, 0xac5656fa, 0xf3f4f407, 0xcfeaea25, 0xca6565af, 0xf47a7a8e, 0x47aeaee9, 0x10080818,
    0x6fbabad5, 0xf0787888, 0x4a25256f, 0x5c2e2e72, 0x381c1c24, 0x57a6a6f1, 0x73b4b4c7, 0x97c6c651,
    0xcbe8e823, 0xa1dddd7c, 0xe874749c, 0x3e1f1f21, 0x964b4bdd, 0x61bdbddc, 0x0d8b8b86, 0x0f8a8a85,
    0xe0707090, 0x7c3e3e42, 0x71b5b5c4, 0xcc6666aa, 0x904848d8, 0x06030305, 0xf7f6f601, 0x1c0e0e12,
    0xc26161a3, 0x6a35355f, 0xae5757f9, 0x69b9b9d0, 0x17868691, 0x99c1c158, 0x3a1d1d27, 0x279e9eb9,
    0xd9e1e138, 0xebf8f813, 0x2b9898b3, 0x22111133, 0xd26969bb, 0xa9d9d970, 0x078e8e89, 0x339494a7,
    0x2d9b9bb6, 0x3c1e1e22, 0x15878792, 0xc9e9e920, 0x87cece49, 0xaa5555ff, 0x50282878, 0xa5dfdf7a,
    0x038c8c8f, 0x59a1a1f8, 0x09898980, 0x1a0d0d17, 0x65bfbfda, 0xd7e6e631, 0x844242c6, 0xd06868b8,
    0x824141c3, 0x299999b0, 0x5a2d2d77, 0x1e0f0f11, 0x7bb0b0cb, 0xa85454fc, 0x6dbbbbd6, 0x2c16163a,
};

#define ROR8(x) ((x) >> 8 | (x) << 24)
#define TE0(x) kTe0[(x)]
#define TE1(x) ROR8(kTe0[(x)])
#define TE2(x) ROR8(ROR8(kTe0[(x)]))
#define TE3(x) ROR8(ROR8(ROR8(kTe0[(x)])))

typedef struct {
    uint32_t rk[60];
} Aes256;

static uint32_t sub_word(uint32_t w) {
    return (uint32_t)kSbox[w >> 24] << 24 | (uint32_t)kSbox[w >> 16 & 255] << 16 | (uint32_t)kSbox[w >> 8 & 255] << 8 | kSbox[w & 255];
}

static void aes_key(Aes256 *a, const uint8_t key[32]) {
    static const uint8_t rcon[8] = {0, 1, 2, 4, 8, 16, 32, 64};
    int i;
    for (i = 0; i < 8; i++) {
        a->rk[i] = (uint32_t)key[4 * i] << 24 | (uint32_t)key[4 * i + 1] << 16 | (uint32_t)key[4 * i + 2] << 8 | key[4 * i + 3];
    }
    for (i = 8; i < 60; i++) {
        uint32_t t = a->rk[i - 1];
        if (i % 8 == 0) {
            t = sub_word(t << 8 | t >> 24) ^ (uint32_t)rcon[i / 8] << 24;
        } else if (i % 8 == 4) {
            t = sub_word(t);
        }
        a->rk[i] = a->rk[i - 8] ^ t;
    }
}

#define LD32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (uint32_t)(p)[3])
#define ST32(p, v) ((p)[0] = (uint8_t)((v) >> 24), (p)[1] = (uint8_t)((v) >> 16), (p)[2] = (uint8_t)((v) >> 8), (p)[3] = (uint8_t)(v))

static void aes_block(const Aes256 *a, const uint8_t in[16], uint8_t out[16]) {
    uint32_t s0, s1, s2, s3, t0, t1, t2, t3;
    const uint32_t *k = a->rk;
    int r;
    s0 = LD32(in) ^ k[0];
    s1 = LD32(in + 4) ^ k[1];
    s2 = LD32(in + 8) ^ k[2];
    s3 = LD32(in + 12) ^ k[3];
    for (r = 1; r < 14; r++) {
        k += 4;
        t0 = TE0(s0 >> 24) ^ TE1(s1 >> 16 & 255) ^ TE2(s2 >> 8 & 255) ^ TE3(s3 & 255) ^ k[0];
        t1 = TE0(s1 >> 24) ^ TE1(s2 >> 16 & 255) ^ TE2(s3 >> 8 & 255) ^ TE3(s0 & 255) ^ k[1];
        t2 = TE0(s2 >> 24) ^ TE1(s3 >> 16 & 255) ^ TE2(s0 >> 8 & 255) ^ TE3(s1 & 255) ^ k[2];
        t3 = TE0(s3 >> 24) ^ TE1(s0 >> 16 & 255) ^ TE2(s1 >> 8 & 255) ^ TE3(s2 & 255) ^ k[3];
        s0 = t0;
        s1 = t1;
        s2 = t2;
        s3 = t3;
    }
    k += 4;
#define LAST(a, b, c, d, kk) (((uint32_t)kSbox[(a) >> 24] << 24 | (uint32_t)kSbox[(b) >> 16 & 255] << 16 | (uint32_t)kSbox[(c) >> 8 & 255] << 8 | kSbox[(d) & 255]) ^ (kk))
    t0 = LAST(s0, s1, s2, s3, k[0]);
    t1 = LAST(s1, s2, s3, s0, k[1]);
    t2 = LAST(s2, s3, s0, s1, k[2]);
    t3 = LAST(s3, s0, s1, s2, k[3]);
#undef LAST
    ST32(out, t0);
    ST32(out + 4, t1);
    ST32(out + 8, t2);
    ST32(out + 12, t3);
}

/* ---- GHASH (SP 800-38D): a 4-bit table (Shoup), 128-bit values as two big-endian halves ---- */
typedef struct {
    uint64_t hi, lo;
} U128;
typedef struct {
    U128 m[16]; /* m[i] = i * H in GCM's reflected bit order */
    U128 y;
} Ghash;

static U128 ld128(const uint8_t *p) {
    U128 v = {0, 0};
    int i;
    for (i = 0; i < 8; i++) {
        v.hi = v.hi << 8 | p[i];
    }
    for (i = 8; i < 16; i++) {
        v.lo = v.lo << 8 | p[i];
    }
    return v;
}

static void gh_init(Ghash *g, const uint8_t h[16]) {
    U128 v = ld128(h);
    int i, j;
    memset(g, 0, sizeof(*g));
    g->m[8] = v; /* m[8] = H, m[4] = H x, m[2] = H x^2, m[1] = H x^3 */
    for (i = 4; i > 0; i >>= 1) {
        uint64_t lsb = v.lo & 1;
        v.lo = v.lo >> 1 | v.hi << 63;
        v.hi = v.hi >> 1 ^ (0xE100000000000000ull & (0 - lsb));
        g->m[i] = v;
    }
    for (i = 2; i < 16; i <<= 1) {
        for (j = 1; j < i; j++) {
            g->m[i + j].hi = g->m[i].hi ^ g->m[j].hi;
            g->m[i + j].lo = g->m[i].lo ^ g->m[j].lo;
        }
    }
}

static const uint64_t kRed4[16] = {0x0000, 0x1C20, 0x3840, 0x2460, 0x7080, 0x6CA0, 0x48C0, 0x54E0,
                                   0xE100, 0xFD20, 0xD940, 0xC560, 0x9180, 0x8DA0, 0xA9C0, 0xB5E0};

static void gh_mul(Ghash *g) { /* y = y * H */
    uint8_t x[16];
    U128 z;
    int i, half;
    for (i = 0; i < 8; i++) {
        x[i] = (uint8_t)(g->y.hi >> (56 - 8 * i));
        x[8 + i] = (uint8_t)(g->y.lo >> (56 - 8 * i));
    }
    z.hi = z.lo = 0;
    for (i = 15; i >= 0; i--) {
        for (half = 0; half < 2; half++) {
            unsigned nib = half == 0 ? x[i] & 15u : (unsigned)x[i] >> 4;
            if (!(i == 15 && half == 0)) {
                unsigned rem = (unsigned)(z.lo & 15);
                z.lo = z.lo >> 4 | z.hi << 60;
                z.hi = z.hi >> 4 ^ kRed4[rem] << 48;
            }
            z.hi ^= g->m[nib].hi;
            z.lo ^= g->m[nib].lo;
        }
    }
    g->y = z;
}

static void gh_add(Ghash *g, const uint8_t *p, size_t n) { /* whole blocks, the last one padded with zeros */
    while (n > 0) {
        uint8_t b[16] = {0};
        size_t k = n < 16 ? n : 16;
        U128 v;
        memcpy(b, p, k);
        v = ld128(b);
        g->y.hi ^= v.hi;
        g->y.lo ^= v.lo;
        gh_mul(g);
        p += k;
        n -= k;
    }
}

/* the counter mode from J0 + 1 (inc32) */
static void ctr_xor(const Aes256 *a, const uint8_t j0[16], const uint8_t *in, size_t n, uint8_t *out) {
    uint8_t ctr[16], ks[16];
    uint32_t c = LD32(j0 + 12);
    size_t i;
    memcpy(ctr, j0, 16);
    while (n > 0) {
        size_t k = n < 16 ? n : 16;
        c++;
        ST32(ctr + 12, c);
        aes_block(a, ctr, ks);
        for (i = 0; i < k; i++) {
            out[i] = in[i] ^ ks[i];
        }
        in += k;
        out += k;
        n -= k;
    }
    TtGcm_Wipe(ks, sizeof(ks));
}

static void gcm_tag(const Aes256 *a, const uint8_t j0[16], const uint8_t h[16], const uint8_t *aad, size_t aadLen,
                    const uint8_t *c, size_t cLen, uint8_t tag[16]) {
    Ghash g;
    uint8_t len[16], ek[16];
    uint64_t ab = (uint64_t)aadLen * 8, cb = (uint64_t)cLen * 8;
    int i;
    gh_init(&g, h);
    gh_add(&g, aad, aadLen);
    gh_add(&g, c, cLen);
    for (i = 0; i < 8; i++) {
        len[i] = (uint8_t)(ab >> (56 - 8 * i));
        len[8 + i] = (uint8_t)(cb >> (56 - 8 * i));
    }
    gh_add(&g, len, 16);
    aes_block(a, j0, ek);
    for (i = 0; i < 8; i++) {
        tag[i] = ek[i] ^ (uint8_t)(g.y.hi >> (56 - 8 * i));
        tag[8 + i] = ek[8 + i] ^ (uint8_t)(g.y.lo >> (56 - 8 * i));
    }
    TtGcm_Wipe(&g, sizeof(g));
    TtGcm_Wipe(ek, sizeof(ek));
}

static void gcm_setup(Aes256 *a, const uint8_t key[32], const uint8_t iv[12], uint8_t j0[16], uint8_t h[16]) {
    static const uint8_t zero[16];
    aes_key(a, key);
    aes_block(a, zero, h);
    memcpy(j0, iv, 12);
    j0[12] = j0[13] = j0[14] = 0;
    j0[15] = 1;
}

void TtGcm_Wipe(void *p, size_t n) {
    volatile uint8_t *q = (volatile uint8_t *)p;
    while (n-- > 0) {
        *q++ = 0;
    }
}

int TtGcm_Open(const uint8_t key[TT_GCM_KEY], const uint8_t iv[TT_GCM_IV], const uint8_t *aad, size_t aadLen,
               const uint8_t *in, size_t inLen, uint8_t *out) {
    Aes256 a;
    uint8_t j0[16], h[16], tag[16];
    volatile uint8_t diff = 0;
    size_t n, i;
    int good;
    if (key == NULL || iv == NULL || in == NULL || inLen < TT_GCM_TAG || (aad == NULL && aadLen != 0)) {
        return 0;
    }
    n = inLen - TT_GCM_TAG;
    if (n > 0 && out == NULL) {
        return 0;
    }
    gcm_setup(&a, key, iv, j0, h);
    gcm_tag(&a, j0, h, aad, aadLen, in, n, tag);
    for (i = 0; i < TT_GCM_TAG; i++) { /* every byte compared: the time does not tell where they differ */
        diff |= (uint8_t)(tag[i] ^ in[n + i]);
    }
    good = diff == 0;
    if (good) {
        ctr_xor(&a, j0, in, n, out);
    }
    TtGcm_Wipe(&a, sizeof(a));
    TtGcm_Wipe(h, sizeof(h));
    TtGcm_Wipe(j0, sizeof(j0));
    TtGcm_Wipe(tag, sizeof(tag));
    return good;
}

#ifdef TT_GCM_SEAL
void TtGcm_Seal(const uint8_t key[TT_GCM_KEY], const uint8_t iv[TT_GCM_IV], const uint8_t *aad, size_t aadLen,
                const uint8_t *in, size_t inLen, uint8_t *out) {
    Aes256 a;
    uint8_t j0[16], h[16];
    gcm_setup(&a, key, iv, j0, h);
    ctr_xor(&a, j0, in, inLen, out);
    gcm_tag(&a, j0, h, aad, aadLen, out, inLen, out + inLen);
    TtGcm_Wipe(&a, sizeof(a));
    TtGcm_Wipe(h, sizeof(h));
}
#endif
