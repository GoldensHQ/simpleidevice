/*
 * sid_crypto.h
 * Internal OpenSSL helpers for pairing and RemotePairing.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_CRYPTO_H
#define SIMPLEIDEVICE_CRYPTO_H

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stddef.h>
#include <stdint.h>

int sid_crypto_random(void *buffer, size_t length);
int sid_crypto_ed25519_generate(uint8_t private_key[32], uint8_t public_key[32]);
int sid_crypto_ed25519_public(const uint8_t private_key[32], uint8_t public_key[32]);
int sid_crypto_ed25519_sign(const uint8_t private_key[32],
                            const void *message,
                            size_t message_len,
                            uint8_t signature[64]);
int sid_crypto_x25519_generate(uint8_t private_key[32], uint8_t public_key[32]);
int sid_crypto_x25519_public(const uint8_t private_key[32], uint8_t public_key[32]);
int sid_crypto_x25519_shared(const uint8_t private_key[32],
                             const uint8_t peer_public[32],
                             uint8_t shared[32]);
int sid_crypto_hkdf_sha512(const void *salt,
                           size_t salt_len,
                           const void *ikm,
                           size_t ikm_len,
                           const void *info,
                           size_t info_len,
                           void *out,
                           size_t out_len);
/* Output is in_len + 16 bytes (ciphertext followed by the 16-byte tag). */
int sid_crypto_chacha_encrypt(const uint8_t key[32],
                              const uint8_t nonce[12],
                              const void *aad,
                              size_t aad_len,
                              const void *input,
                              size_t input_len,
                              uint8_t *output);
int sid_crypto_chacha_decrypt(const uint8_t key[32],
                              const uint8_t nonce[12],
                              const void *aad,
                              size_t aad_len,
                              const void *input,
                              size_t input_len,
                              uint8_t *output);
int sid_crypto_md5(const void *data, size_t length, uint8_t out[16]);
int sid_crypto_sha512(const void *data, size_t length, uint8_t out[64]);
int sid_crypto_sha384(const void *data, size_t length, uint8_t out[48]);
char *sid_base64_encode(const void *data, size_t length);
uint8_t *sid_base64_decode(const char *text, size_t length, size_t *out_len);

#endif /* SIMPLEIDEVICE_CRYPTO_H */
