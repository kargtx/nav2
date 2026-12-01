// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Self-contained SHA-512, HKDF-SHA512, X25519 (RFC 7748), ChaCha20-Poly1305 (RFC 8439), and TLV8.
#include "cp_crypto.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#include <windows.h>
#include <wincrypt.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace cp {

// ---- TLV8 -----------------------------------------------------------------------------------------------------------

std::vector<uint8_t> tlv8Encode(const std::vector<TlvItem>& items) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < items.size(); ++i) {
        const uint8_t tag = items[i].tag;
        const std::vector<uint8_t>& v = items[i].value;
        if (v.empty()) {
            out.push_back(tag);
            out.push_back(0);
            continue;
        }
        size_t off = 0;
        while (off < v.size()) {
            const size_t chunk = (v.size() - off) > 255 ? 255 : (v.size() - off);
            out.push_back(tag);
            out.push_back(static_cast<uint8_t>(chunk));
            out.insert(out.end(), v.begin() + off, v.begin() + off + chunk);
            off += chunk;
        }
    }
    return out;
}

bool tlv8Decode(const uint8_t* data, size_t len, std::map<uint8_t, std::vector<uint8_t> >& out) {
    out.clear();
    if (!data && len > 0) {
        return false;
    }
    size_t pos = 0;
    while (pos < len) {
        if (pos + 2 > len) {
            return false;
        }
        const uint8_t tag = data[pos];
        const uint8_t vlen = data[pos + 1];
        pos += 2;
        if (pos + vlen > len) {
            return false;
        }
        std::vector<uint8_t>& dst = out[tag];
        dst.insert(dst.end(), data + pos, data + pos + vlen);
        pos += vlen;
    }
    return true;
}

// ---- SHA-512 --------------------------------------------------------------------------------------------------------

namespace {

inline uint64_t rotr64(uint64_t x, unsigned n) {
    return (x >> n) | (x << (64 - n));
}

inline uint32_t rotl32(uint32_t x, unsigned n) {
    return (x << n) | (x >> (32 - n));
}

inline uint32_t loadLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void storeLe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

inline uint64_t loadBe64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v = (v << 8) | p[i];
    }
    return v;
}

inline void storeBe64(uint8_t* p, uint64_t v) {
    for (int i = 7; i >= 0; --i) {
        p[i] = static_cast<uint8_t>(v & 0xFF);
        v >>= 8;
    }
}

const uint64_t kSha512K[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

struct Sha512State {
    uint64_t h[8];
    uint64_t totalLow;
    uint64_t totalHigh;
    uint8_t buf[128];
    size_t bufLen;

    void init() {
        h[0] = 0x6a09e667f3bcc908ULL;
        h[1] = 0xbb67ae8584caa73bULL;
        h[2] = 0x3c6ef372fe94f82bULL;
        h[3] = 0xa54ff53a5f1d36f1ULL;
        h[4] = 0x510e527fade682d1ULL;
        h[5] = 0x9b05688c2b3e6c1fULL;
        h[6] = 0x1f83d9abfb41bd6bULL;
        h[7] = 0x5be0cd19137e2179ULL;
        totalLow = totalHigh = 0;
        bufLen = 0;
    }

    void compress(const uint8_t block[128]) {
        uint64_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = loadBe64(block + i * 8);
        }
        for (int i = 16; i < 80; ++i) {
            const uint64_t s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^ (w[i - 15] >> 7);
            const uint64_t s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint64_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint64_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 80; ++i) {
            const uint64_t S1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
            const uint64_t ch = (e & f) ^ ((~e) & g);
            const uint64_t t1 = hh + S1 + ch + kSha512K[i] + w[i];
            const uint64_t S0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
            const uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint64_t t2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    void update(const uint8_t* data, size_t len) {
        const uint64_t addBits = static_cast<uint64_t>(len) << 3;
        totalLow += addBits;
        if (totalLow < addBits) {
            ++totalHigh;
        }
        totalHigh += static_cast<uint64_t>(len) >> 61;
        size_t pos = 0;
        if (bufLen > 0) {
            const size_t take = (128 - bufLen) < len ? (128 - bufLen) : len;
            memcpy(buf + bufLen, data, take);
            bufLen += take;
            pos += take;
            if (bufLen == 128) {
                compress(buf);
                bufLen = 0;
            }
        }
        while (pos + 128 <= len) {
            compress(data + pos);
            pos += 128;
        }
        if (pos < len) {
            bufLen = len - pos;
            memcpy(buf, data + pos, bufLen);
        }
    }

    void finish(uint8_t out64[64]) {
        buf[bufLen++] = 0x80;
        if (bufLen > 112) {
            memset(buf + bufLen, 0, 128 - bufLen);
            compress(buf);
            bufLen = 0;
        }
        memset(buf + bufLen, 0, 112 - bufLen);
        storeBe64(buf + 112, totalHigh);
        storeBe64(buf + 120, totalLow);
        compress(buf);
        for (int i = 0; i < 8; ++i) {
            storeBe64(out64 + i * 8, h[i]);
        }
    }
};

}  // namespace

void sha512(const uint8_t* data, size_t len, uint8_t out64[64]) {
    Sha512State st;
    st.init();
    if (data && len) {
        st.update(data, len);
    }
    st.finish(out64);
}

void hmacSha512(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t len, uint8_t out64[64]) {
    uint8_t k[128];
    memset(k, 0, sizeof(k));
    if (keyLen > 128) {
        sha512(key, keyLen, k);
    } else if (key && keyLen) {
        memcpy(k, key, keyLen);
    }
    uint8_t ipad[128], opad[128];
    for (int i = 0; i < 128; ++i) {
        ipad[i] = k[i] ^ 0x36;
        opad[i] = k[i] ^ 0x5c;
    }
    uint8_t inner[64];
    Sha512State st;
    st.init();
    st.update(ipad, 128);
    if (data && len) {
        st.update(data, len);
    }
    st.finish(inner);

    st.init();
    st.update(opad, 128);
    st.update(inner, 64);
    st.finish(out64);
}

bool hkdfSha512(const uint8_t* ikm, size_t ikmLen, const uint8_t* salt, size_t saltLen, const uint8_t* info,
                size_t infoLen, uint8_t* out, size_t outLen) {
    if (!out || outLen == 0 || outLen > 255 * 64) {
        return false;
    }
    uint8_t zeroSalt[64];
    memset(zeroSalt, 0, sizeof(zeroSalt));
    const uint8_t* actualSalt = (salt && saltLen) ? salt : zeroSalt;
    const size_t actualSaltLen = (salt && saltLen) ? saltLen : sizeof(zeroSalt);

    uint8_t prk[64];
    hmacSha512(actualSalt, actualSaltLen, ikm, ikmLen, prk);

    uint8_t t[64];
    size_t tLen = 0;
    size_t off = 0;
    uint8_t counter = 1;
    while (off < outLen) {
        std::vector<uint8_t> msg;
        msg.insert(msg.end(), t, t + tLen);
        if (info && infoLen) {
            msg.insert(msg.end(), info, info + infoLen);
        }
        msg.push_back(counter++);
        hmacSha512(prk, 64, &msg[0], msg.size(), t);
        tLen = 64;
        const size_t take = (outLen - off) < 64 ? (outLen - off) : 64;
        memcpy(out + off, t, take);
        off += take;
    }
    return true;
}

// ---- X25519 (RFC 7748, TweetNaCl-style 16-limb 64-bit arithmetic) --------------------------------------------------

namespace {

typedef int64_t gf[16];

void set25519(gf r, const gf a) {
    for (int i = 0; i < 16; ++i) r[i] = a[i];
}

void car25519(gf o) {
    for (int i = 0; i < 16; ++i) {
        o[i] += (1LL << 16);
        const int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

void sel25519(gf p, gf q, int b) {
    const int64_t c = ~(b - 1);
    for (int i = 0; i < 16; ++i) {
        const int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void pack25519(uint8_t* o, const gf n) {
    gf m, t;
    for (int i = 0; i < 16; ++i) t[i] = n[i];
    car25519(t);
    car25519(t);
    car25519(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int b = static_cast<int>((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) {
        o[2 * i] = static_cast<uint8_t>(t[i] & 0xff);
        o[2 * i + 1] = static_cast<uint8_t>(t[i] >> 8);
    }
}

void unpack25519(gf o, const uint8_t* n) {
    for (int i = 0; i < 16; ++i) {
        o[i] = static_cast<int64_t>(n[2 * i]) + (static_cast<int64_t>(n[2 * i + 1]) << 8);
    }
    o[15] &= 0x7fff;
}

void A(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i];
}

void Z(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i];
}

void M(gf o, const gf a, const gf b) {
    int64_t t[31];
    for (int i = 0; i < 31; ++i) t[i] = 0;
    for (int i = 0; i < 16; ++i) {
        for (int j = 0; j < 16; ++j) {
            t[i + j] += a[i] * b[j];
        }
    }
    for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i) o[i] = t[i];
    car25519(o);
    car25519(o);
}

void S(gf o, const gf a) {
    M(o, a, a);
}

void inv25519(gf o, const gf i) {
    gf c;
    set25519(c, i);
    for (int a = 253; a >= 0; --a) {
        S(c, c);
        if (a != 2 && a != 4) {
            M(c, c, i);
        }
    }
    set25519(o, c);
}

void scalarmult(uint8_t* q, const uint8_t* n, const uint8_t* p) {
    uint8_t z[32];
    int64_t x[80], r;
    gf a, b, c, d, e, f;
    static const gf k121665 = {0xdb41, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 31; ++i) z[i] = n[i];
    z[31] = (n[31] & 127) | 64;
    z[0] &= 248;
    unpack25519(x, p);
    for (int i = 0; i < 16; ++i) {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        r = (z[i >> 3] >> (i & 7)) & 1;
        sel25519(a, b, static_cast<int>(r));
        sel25519(c, d, static_cast<int>(r));
        A(e, a, c);
        Z(a, a, c);
        A(c, b, d);
        Z(b, b, d);
        S(d, e);
        S(f, a);
        M(a, c, a);
        M(c, b, e);
        A(e, a, c);
        Z(a, a, c);
        S(b, a);
        Z(c, d, f);
        M(a, c, k121665);
        A(a, a, d);
        M(c, c, a);
        M(a, d, f);
        M(d, b, x);
        S(b, e);
        sel25519(a, b, static_cast<int>(r));
        sel25519(c, d, static_cast<int>(r));
    }
    for (int i = 0; i < 16; ++i) {
        x[i + 16] = a[i];
        x[i + 32] = c[i];
        x[i + 48] = b[i];
        x[i + 64] = d[i];
    }
    inv25519(x + 32, x + 32);
    M(x + 16, x + 16, x + 32);
    pack25519(q, x + 16);
}

}  // namespace

void x25519PublicKey(const uint8_t secretKey[32], uint8_t publicKey[32]) {
    static const uint8_t basepoint[32] = {9};
    scalarmult(publicKey, secretKey, basepoint);
}

bool x25519SharedSecret(const uint8_t secretKey[32], const uint8_t peerPublicKey[32], uint8_t shared[32]) {
    scalarmult(shared, secretKey, peerPublicKey);
    uint8_t zeroAcc = 0;
    for (int i = 0; i < 32; ++i) {
        zeroAcc |= shared[i];
    }
    return zeroAcc != 0;  // reject low-order all-zero shared secret
}

// ---- ChaCha20-Poly1305 (RFC 8439) -----------------------------------------------------------------------------------

namespace {

inline void quarterRound(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d) {
    a += b; d ^= a; d = rotl32(d, 16);
    c += d; b ^= c; b = rotl32(b, 12);
    a += b; d ^= a; d = rotl32(d, 8);
    c += d; b ^= c; b = rotl32(b, 7);
}

void chacha20Block(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], uint8_t out[64]) {
    uint32_t s[16];
    s[0] = 0x61707865u;
    s[1] = 0x3320646eu;
    s[2] = 0x79622d32u;
    s[3] = 0x6b206574u;
    for (int i = 0; i < 8; ++i) s[4 + i] = loadLe32(key + i * 4);
    s[12] = counter;
    for (int i = 0; i < 3; ++i) s[13 + i] = loadLe32(nonce + i * 4);

    uint32_t x[16];
    memcpy(x, s, sizeof(x));
    for (int i = 0; i < 10; ++i) {
        quarterRound(x[0], x[4], x[8], x[12]);
        quarterRound(x[1], x[5], x[9], x[13]);
        quarterRound(x[2], x[6], x[10], x[14]);
        quarterRound(x[3], x[7], x[11], x[15]);
        quarterRound(x[0], x[5], x[10], x[15]);
        quarterRound(x[1], x[6], x[11], x[12]);
        quarterRound(x[2], x[7], x[8], x[13]);
        quarterRound(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; ++i) {
        storeLe32(out + i * 4, x[i] + s[i]);
    }
}

void chacha20Xor(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], const uint8_t* in, uint8_t* out,
                 size_t len) {
    uint8_t block[64];
    size_t off = 0;
    while (off < len) {
        chacha20Block(key, counter++, nonce, block);
        const size_t n = (len - off) < 64 ? (len - off) : 64;
        for (size_t i = 0; i < n; ++i) {
            out[off + i] = in[off + i] ^ block[i];
        }
        off += n;
    }
}

// Poly1305 (RFC 8439, 26-bit limbs)
struct Poly1305 {
    uint32_t r[5];
    uint32_t h[5];
    uint32_t pad[4];
    uint8_t buf[16];
    size_t leftover;

    void init(const uint8_t key32[32]) {
        r[0] = (loadLe32(key32 + 0)) & 0x3ffffffu;
        r[1] = (loadLe32(key32 + 3) >> 2) & 0x3ffff03u;
        r[2] = (loadLe32(key32 + 6) >> 4) & 0x3ffc0ffu;
        r[3] = (loadLe32(key32 + 9) >> 6) & 0x3f03fffu;
        r[4] = (loadLe32(key32 + 12) >> 8) & 0x00fffffu;
        for (int i = 0; i < 5; ++i) h[i] = 0;
        for (int i = 0; i < 4; ++i) pad[i] = loadLe32(key32 + 16 + i * 4);
        leftover = 0;
    }

    void block(const uint8_t* m, size_t bytes, bool finalBlock) {
        const uint32_t hibit = finalBlock ? 0 : (1u << 24);
        uint8_t padded[16];
        if (bytes < 16) {
            memset(padded, 0, sizeof(padded));
            memcpy(padded, m, bytes);
            padded[bytes] = 1;
            m = padded;
        }
        const uint32_t r0 = r[0], r1 = r[1], r2 = r[2], r3 = r[3], r4 = r[4];
        const uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
        uint32_t h0 = h[0] + (loadLe32(m + 0) & 0x3ffffffu);
        uint32_t h1 = h[1] + ((loadLe32(m + 3) >> 2) & 0x3ffffffu);
        uint32_t h2 = h[2] + ((loadLe32(m + 6) >> 4) & 0x3ffffffu);
        uint32_t h3 = h[3] + ((loadLe32(m + 9) >> 6) & 0x3ffffffu);
        uint32_t h4 = h[4] + ((loadLe32(m + 12) >> 8) | hibit);

        const uint64_t d0 = static_cast<uint64_t>(h0) * r0 + static_cast<uint64_t>(h1) * s4 +
                            static_cast<uint64_t>(h2) * s3 + static_cast<uint64_t>(h3) * s2 +
                            static_cast<uint64_t>(h4) * s1;
        uint64_t d1 = static_cast<uint64_t>(h0) * r1 + static_cast<uint64_t>(h1) * r0 +
                      static_cast<uint64_t>(h2) * s4 + static_cast<uint64_t>(h3) * s3 +
                      static_cast<uint64_t>(h4) * s2;
        uint64_t d2 = static_cast<uint64_t>(h0) * r2 + static_cast<uint64_t>(h1) * r1 +
                      static_cast<uint64_t>(h2) * r0 + static_cast<uint64_t>(h3) * s4 +
                      static_cast<uint64_t>(h4) * s3;
        uint64_t d3 = static_cast<uint64_t>(h0) * r3 + static_cast<uint64_t>(h1) * r2 +
                      static_cast<uint64_t>(h2) * r1 + static_cast<uint64_t>(h3) * r0 +
                      static_cast<uint64_t>(h4) * s4;
        uint64_t d4 = static_cast<uint64_t>(h0) * r4 + static_cast<uint64_t>(h1) * r3 +
                      static_cast<uint64_t>(h2) * r2 + static_cast<uint64_t>(h3) * r1 +
                      static_cast<uint64_t>(h4) * r0;

        uint32_t c = static_cast<uint32_t>(d0 >> 26); h0 = static_cast<uint32_t>(d0) & 0x3ffffffu;
        d1 += c; c = static_cast<uint32_t>(d1 >> 26); h1 = static_cast<uint32_t>(d1) & 0x3ffffffu;
        d2 += c; c = static_cast<uint32_t>(d2 >> 26); h2 = static_cast<uint32_t>(d2) & 0x3ffffffu;
        d3 += c; c = static_cast<uint32_t>(d3 >> 26); h3 = static_cast<uint32_t>(d3) & 0x3ffffffu;
        d4 += c; c = static_cast<uint32_t>(d4 >> 26); h4 = static_cast<uint32_t>(d4) & 0x3ffffffu;
        h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffffu; h1 += c;

        h[0] = h0; h[1] = h1; h[2] = h2; h[3] = h3; h[4] = h4;
    }

    void update(const uint8_t* m, size_t bytes) {
        if (!bytes) return;
        size_t pos = 0;
        if (leftover) {
            const size_t want = 16 - leftover;
            const size_t take = bytes < want ? bytes : want;
            memcpy(buf + leftover, m, take);
            leftover += take;
            pos += take;
            if (leftover < 16) return;
            block(buf, 16, false);
            leftover = 0;
        }
        while (pos + 16 <= bytes) {
            block(m + pos, 16, false);
            pos += 16;
        }
        if (pos < bytes) {
            leftover = bytes - pos;
            memcpy(buf, m + pos, leftover);
        }
    }

    void finish(uint8_t tag16[16]) {
        if (leftover) {
            block(buf, leftover, true);
        }
        uint32_t h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4];
        uint32_t c = h1 >> 26; h1 &= 0x3ffffffu;
        h2 += c; c = h2 >> 26; h2 &= 0x3ffffffu;
        h3 += c; c = h3 >> 26; h3 &= 0x3ffffffu;
        h4 += c; c = h4 >> 26; h4 &= 0x3ffffffu;
        h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffffu;
        h1 += c;

        uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffffu;
        uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffffu;
        uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffffu;
        uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffffu;
        uint32_t g4 = h4 + c - (1u << 26);

        const uint32_t mask = (g4 >> 31) - 1u;
        g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
        const uint32_t nmask = ~mask;
        h0 = (h0 & nmask) | g0;
        h1 = (h1 & nmask) | g1;
        h2 = (h2 & nmask) | g2;
        h3 = (h3 & nmask) | g3;
        h4 = (h4 & nmask) | g4;

        h0 = (h0 | (h1 << 26));
        h1 = ((h1 >> 6) | (h2 << 20));
        h2 = ((h2 >> 12) | (h3 << 14));
        h3 = ((h3 >> 18) | (h4 << 8));

        uint64_t f = static_cast<uint64_t>(h0) + pad[0]; h0 = static_cast<uint32_t>(f);
        f = static_cast<uint64_t>(h1) + pad[1] + (f >> 32); h1 = static_cast<uint32_t>(f);
        f = static_cast<uint64_t>(h2) + pad[2] + (f >> 32); h2 = static_cast<uint32_t>(f);
        f = static_cast<uint64_t>(h3) + pad[3] + (f >> 32); h3 = static_cast<uint32_t>(f);

        storeLe32(tag16 + 0, h0);
        storeLe32(tag16 + 4, h1);
        storeLe32(tag16 + 8, h2);
        storeLe32(tag16 + 12, h3);
    }
};

void computePoly1305Tag(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen,
                        const uint8_t* ct, size_t ctLen, uint8_t tag16[16]) {
    uint8_t otk[64];
    chacha20Block(key, 0, nonce, otk);
    Poly1305 p;
    p.init(otk);
    static const uint8_t zeros[16] = {0};
    if (aad && aadLen) {
        p.update(aad, aadLen);
        if (aadLen % 16) {
            p.update(zeros, 16 - (aadLen % 16));
        }
    }
    if (ct && ctLen) {
        p.update(ct, ctLen);
        if (ctLen % 16) {
            p.update(zeros, 16 - (ctLen % 16));
        }
    }
    uint8_t lens[16];
    const uint64_t a64 = aadLen;
    const uint64_t c64 = ctLen;
    for (int i = 0; i < 8; ++i) {
        lens[i] = static_cast<uint8_t>((a64 >> (i * 8)) & 0xFF);
        lens[8 + i] = static_cast<uint8_t>((c64 >> (i * 8)) & 0xFF);
    }
    p.update(lens, 16);
    p.finish(tag16);
}

}  // namespace

bool chacha20Poly1305Encrypt(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* plaintext, size_t ptLen, std::vector<uint8_t>& outCiphertextAndTag) {
    outCiphertextAndTag.resize(ptLen + 16);
    if (ptLen > 0) {
        if (!plaintext) return false;
        chacha20Xor(key, 1, nonce, plaintext, &outCiphertextAndTag[0], ptLen);
    }
    computePoly1305Tag(key, nonce, aad, aadLen, ptLen ? &outCiphertextAndTag[0] : nullptr, ptLen,
                       &outCiphertextAndTag[ptLen]);
    return true;
}

bool chacha20Poly1305Decrypt(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* ctAndTag, size_t ctAndTagLen, std::vector<uint8_t>& outPlaintext) {
    if (!ctAndTag || ctAndTagLen < 16) {
        return false;
    }
    const size_t ctLen = ctAndTagLen - 16;
    uint8_t expectedTag[16];
    computePoly1305Tag(key, nonce, aad, aadLen, ctAndTag, ctLen, expectedTag);
    if (!constantTimeEqual(expectedTag, ctAndTag + ctLen, 16)) {
        return false;
    }
    outPlaintext.resize(ctLen);
    if (ctLen > 0) {
        chacha20Xor(key, 1, nonce, ctAndTag, &outPlaintext[0], ctLen);
    }
    return true;
}

bool randomBytes(uint8_t* out, size_t len) {
    if (!out || !len) return len == 0;
#if defined(_WIN32)
    HCRYPTPROV prov = 0;
    if (CryptAcquireContextA(&prov, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        const BOOL ok = CryptGenRandom(prov, static_cast<DWORD>(len), out);
        CryptReleaseContext(prov, 0);
        if (ok) return true;
    }
    return false;
#else
    const int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return false;
    size_t off = 0;
    while (off < len) {
        const ssize_t n = read(fd, out + off, len - off);
        if (n <= 0) {
            close(fd);
            return false;
        }
        off += static_cast<size_t>(n);
    }
    close(fd);
    return true;
#endif
}

bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= a[i] ^ b[i];
    }
    return diff == 0;
}

}  // namespace cp
