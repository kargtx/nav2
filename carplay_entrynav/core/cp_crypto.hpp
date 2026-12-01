// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay cryptography (SHA-512, HKDF-SHA512, X25519, ChaCha20-Poly1305 AEAD) and TLV8 codec.
// Self-contained C++11: EntryNav2 ships OpenSSL 1.0.0, which lacks X25519 and ChaCha20-Poly1305.
#ifndef CP_ENTRYNAV_CORE_CRYPTO_HPP
#define CP_ENTRYNAV_CORE_CRYPTO_HPP

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <string>
#include <vector>

namespace cp {

// ---- TLV8 (AirPlay / HomeKit / CarPlay pair-setup and pair-verify) --------------------------------------------------
struct TlvItem {
    uint8_t tag;
    std::vector<uint8_t> value;
};

// Encodes TLV8 items, splitting values > 255 bytes into consecutive same-tag chunks.
std::vector<uint8_t> tlv8Encode(const std::vector<TlvItem>& items);

// Decodes TLV8 bytes, merging consecutive chunks with identical tag. False on truncated framing.
bool tlv8Decode(const uint8_t* data, size_t len, std::map<uint8_t, std::vector<uint8_t> >& out);

// ---- SHA-512 / HMAC-SHA512 / HKDF-SHA512 ----------------------------------------------------------------------------
void sha512(const uint8_t* data, size_t len, uint8_t out64[64]);
void hmacSha512(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t len, uint8_t out64[64]);
bool hkdfSha512(const uint8_t* ikm, size_t ikmLen, const uint8_t* salt, size_t saltLen, const uint8_t* info,
                size_t infoLen, uint8_t* out, size_t outLen);

// ---- X25519 (RFC 7748) ----------------------------------------------------------------------------------------------
void x25519PublicKey(const uint8_t secretKey[32], uint8_t publicKey[32]);
bool x25519SharedSecret(const uint8_t secretKey[32], const uint8_t peerPublicKey[32], uint8_t shared[32]);

// ---- ChaCha20-Poly1305 AEAD (RFC 8439) ------------------------------------------------------------------------------
// 12-byte nonce (for HAP/CarPlay 64-bit little-endian counter, put 4 zero bytes followed by 8-byte LE counter).
bool chacha20Poly1305Encrypt(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* plaintext, size_t ptLen, std::vector<uint8_t>& outCiphertextAndTag);

bool chacha20Poly1305Decrypt(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* ctAndTag, size_t ctAndTagLen, std::vector<uint8_t>& outPlaintext);

// Helper: builds 12-byte HAP/CarPlay nonce from 64-bit counter (4 zero bytes + 8-byte LE counter).
inline void makeHapNonce(uint64_t counter, uint8_t nonce[12]) {
    nonce[0] = nonce[1] = nonce[2] = nonce[3] = 0;
    for (int i = 0; i < 8; ++i) {
        nonce[4 + i] = static_cast<uint8_t>((counter >> (i * 8)) & 0xFF);
    }
}

// OS CSPRNG (/dev/urandom on POSIX, CryptGenRandom/BCrypt or rand fallback on Windows host tests).
bool randomBytes(uint8_t* out, size_t len);

// Constant-time memory comparison.
bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len);

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_CRYPTO_HPP
