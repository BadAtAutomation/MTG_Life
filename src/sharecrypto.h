#pragma once
// Sharing the Wi-Fi login between two trackers: it crosses Bluetooth sealed with a secret
// that only the host and the asking board have, so anyone listening in learns nothing.
#include <Arduino.h>
#include <esp_random.h>
#include <psa/crypto.h>

namespace sharecrypto {

constexpr size_t IV_SIZE = 12;
constexpr size_t TAG_SIZE = 16;
constexpr size_t OVERHEAD = IV_SIZE + TAG_SIZE;

namespace detail {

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

}  // namespace sharecrypto
