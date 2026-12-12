#pragma once
// How a gateway keeps the home Wi-Fi login to itself. The gateway has a key that its owner
// types into each tracker once. The login goes out over Bluetooth sealed with that key, so
// a device without the key sees only noise, and a fake gateway that doesn't know the key
// can't hand a tracker a login either. Shared by the tracker and the gateway.
#include <Arduino.h>
#include <esp_random.h>
#include <psa/crypto.h>

namespace gwcrypto {

constexpr size_t KEY_CHARS = 10;        // as typed: ABCDE-FGHJK
constexpr size_t IV_SIZE = 12;
constexpr size_t TAG_SIZE = 16;
constexpr size_t OVERHEAD = IV_SIZE + TAG_SIZE;
constexpr int ROUNDS = 4000;            // slows down anyone trying keys one by one

// Letters and digits that can't be mistaken for each other.
constexpr char ALPHABET[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

// Upper case, without dashes or spaces. Returns false unless it is a well-formed key.
inline bool normalize(const char* typed, char out[KEY_CHARS + 1]) {
    size_t n = 0;
    for (; typed && *typed; typed++) {
        char c = *typed;
        if (c == '-' || c == ' ') continue;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (!strchr(ALPHABET, c) || n >= KEY_CHARS) return false;
        out[n++] = c;
    }
    out[n] = 0;
    return n == KEY_CHARS;
}

inline void makeKey(char out[KEY_CHARS + 1]) {
    for (size_t i = 0; i < KEY_CHARS; i++) out[i] = ALPHABET[esp_random() % 32];
    out[KEY_CHARS] = 0;
}

// "ABCDE-FGHJK"
inline String show(const char* key) {
    String s = String(key).substring(0, 5);
    s += '-';
    s += String(key).substring(5);
    return s;
}

namespace detail {

// HMAC-SHA-256, built on the hash so it needs no key objects.
inline bool hmac(const uint8_t* key, size_t keySize, const uint8_t* a, size_t aSize,
                 const uint8_t* b, size_t bSize, uint8_t out[32]) {
    uint8_t pad[64 + 128 + 8];
    uint8_t block[64] = {};
    memcpy(block, key, keySize);  // keys here are never longer than a block
    uint8_t inner[32];
    size_t n = 0;
    for (int i = 0; i < 64; i++) pad[i] = block[i] ^ 0x36;
    memcpy(pad + 64, a, aSize);
    memcpy(pad + 64 + aSize, b, bSize);
    if (psa_hash_compute(PSA_ALG_SHA_256, pad, 64 + aSize + bSize, inner, 32, &n) != PSA_SUCCESS) {
        return false;
    }
    for (int i = 0; i < 64; i++) pad[i] = block[i] ^ 0x5c;
    memcpy(pad + 64, inner, 32);
    return psa_hash_compute(PSA_ALG_SHA_256, pad, 96, out, 32, &n) == PSA_SUCCESS;
}

// An AES-256 key object for the secret, for one operation.
inline psa_key_id_t aesKey(const uint8_t secret[32], psa_key_usage_t usage) {
    psa_key_attributes_t at = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&at, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&at, 256);
    psa_set_key_usage_flags(&at, usage);
    psa_set_key_algorithm(&at, PSA_ALG_GCM);
    psa_key_id_t id = 0;
    if (psa_import_key(&at, secret, 32, &id) != PSA_SUCCESS) return 0;
    return id;
}

}  // namespace detail

// The 32-byte secret the key stands for (PBKDF2-HMAC-SHA-256). Takes a moment, so do it once.
inline bool derive(const char* key, uint8_t out[32]) {
    if (psa_crypto_init() != PSA_SUCCESS) return false;
    static const uint8_t salt[] = "mtg-life-gateway-v1\0\0\0\1";  // salt, then block number 1
    const uint8_t* k = reinterpret_cast<const uint8_t*>(key);
    const size_t keySize = strlen(key);
    if (keySize > 64) return false;
    uint8_t u[32];
    if (!detail::hmac(k, keySize, salt, sizeof(salt) - 1, nullptr, 0, u)) return false;
    memcpy(out, u, 32);
    for (int i = 1; i < ROUNDS; i++) {
        if (!detail::hmac(k, keySize, u, 32, nullptr, 0, u)) return false;
        for (int j = 0; j < 32; j++) out[j] ^= u[j];
    }
    return true;
}

// iv + encrypted text + tag. `out` must hold size + OVERHEAD bytes.
inline bool seal(const uint8_t secret[32], const uint8_t* text, size_t size, uint8_t* out) {
    if (psa_crypto_init() != PSA_SUCCESS) return false;
    esp_fill_random(out, IV_SIZE);
    const psa_key_id_t id = detail::aesKey(secret, PSA_KEY_USAGE_ENCRYPT);
    if (!id) return false;
    size_t written = 0;
    const psa_status_t status = psa_aead_encrypt(id, PSA_ALG_GCM, out, IV_SIZE, nullptr, 0, text,
                                                  size, out + IV_SIZE, size + TAG_SIZE, &written);
    psa_destroy_key(id);
    return status == PSA_SUCCESS && written == size + TAG_SIZE;
}

// Opens what seal() made. Returns the text length, or -1 if the key is wrong or the data
// was altered.
inline int open(const uint8_t secret[32], const uint8_t* data, size_t size, uint8_t* out) {
    if (size < OVERHEAD || psa_crypto_init() != PSA_SUCCESS) return -1;
    const size_t n = size - OVERHEAD;
    const psa_key_id_t id = detail::aesKey(secret, PSA_KEY_USAGE_DECRYPT);
    if (!id) return -1;
    size_t written = 0;
    const psa_status_t status = psa_aead_decrypt(id, PSA_ALG_GCM, data, IV_SIZE, nullptr, 0,
                                                  data + IV_SIZE, n + TAG_SIZE, out, n, &written);
    psa_destroy_key(id);
    return status == PSA_SUCCESS ? static_cast<int>(written) : -1;
}

// ---- sharing a login between two trackers
// Each side makes a throwaway key pair and they swap public keys (ECDH on P-256); the
// secret both end up with seals the login, so anyone listening in learns nothing.
constexpr size_t PUB_SIZE = 65;

// Makes a key pair; returns its handle (0 on failure) and the public half.
inline psa_key_id_t newPair(uint8_t pub[PUB_SIZE]) {
    if (psa_crypto_init() != PSA_SUCCESS) return 0;
    psa_key_attributes_t at = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&at, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&at, 256);
    psa_set_key_usage_flags(&at, PSA_KEY_USAGE_DERIVE);
    psa_set_key_algorithm(&at, PSA_ALG_ECDH);
    psa_key_id_t id = 0;
    if (psa_generate_key(&at, &id) != PSA_SUCCESS) return 0;
    size_t n = 0;
    if (psa_export_public_key(id, pub, PUB_SIZE, &n) != PSA_SUCCESS || n != PUB_SIZE) {
        psa_destroy_key(id);
        return 0;
    }
    return id;
}

// The shared secret, from our private key and the other side's public key. Both sides pass
// the asker's and the host's public keys in the same order.
inline bool agree(psa_key_id_t mine, const uint8_t peer[PUB_SIZE], const uint8_t asker[PUB_SIZE],
                  const uint8_t host[PUB_SIZE], uint8_t secret[32]) {
    uint8_t buffer[17 + 32 + 2 * PUB_SIZE];
    memcpy(buffer, "mtg-life-share-v1", 17);
    size_t n = 0;
    if (psa_raw_key_agreement(PSA_ALG_ECDH, mine, peer, PUB_SIZE, buffer + 17, 32, &n) !=
            PSA_SUCCESS ||
        n != 32) {
        return false;
    }
    memcpy(buffer + 49, asker, PUB_SIZE);
    memcpy(buffer + 49 + PUB_SIZE, host, PUB_SIZE);
    return psa_hash_compute(PSA_ALG_SHA_256, buffer, sizeof(buffer), secret, 32, &n) ==
           PSA_SUCCESS;
}

}  // namespace gwcrypto
