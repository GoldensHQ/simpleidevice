/*
 * sid_crypto.c
 * OpenSSL helpers for pairing and RemotePairing.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_crypto.h"

#include <stdlib.h>
#include <string.h>

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

int sid_crypto_random(void *buffer, size_t length)
{
	if (length == 0) {
		return 0;
	}
	return RAND_bytes((unsigned char *)buffer, (int)length) == 1 ? 0 : -1;
}

int sid_crypto_ed25519_public(const uint8_t private_key[32], uint8_t public_key[32])
{
	EVP_PKEY *pkey = NULL;
	size_t length = 32;
	int ok = -1;

	pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, NULL, private_key, 32);
	if (!pkey) {
		return -1;
	}
	if (EVP_PKEY_get_raw_public_key(pkey, public_key, &length) == 1 && length == 32) {
		ok = 0;
	}
	EVP_PKEY_free(pkey);
	return ok;
}

int sid_crypto_ed25519_generate(uint8_t private_key[32], uint8_t public_key[32])
{
	if (sid_crypto_random(private_key, 32) != 0) {
		return -1;
	}
	if (sid_crypto_ed25519_public(private_key, public_key) != 0) {
		/* An arbitrary 32-byte seed is a valid Ed25519 key, but keep a guard. */
		return -1;
	}
	return 0;
}

int sid_crypto_ed25519_sign(const uint8_t private_key[32],
                            const void *message,
                            size_t message_len,
                            uint8_t signature[64])
{
	EVP_PKEY *pkey = NULL;
	EVP_MD_CTX *ctx = NULL;
	size_t sig_len = 64;
	int ok = -1;

	pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, NULL, private_key, 32);
	if (!pkey) {
		return -1;
	}
	ctx = EVP_MD_CTX_new();
	if (ctx) {
		if (EVP_DigestSignInit(ctx, NULL, NULL, NULL, pkey) == 1
		    && EVP_DigestSign(ctx, signature, &sig_len,
		                      (const unsigned char *)message, message_len) == 1
		    && sig_len == 64) {
			ok = 0;
		}
		EVP_MD_CTX_free(ctx);
	}
	EVP_PKEY_free(pkey);
	return ok;
}

int sid_crypto_x25519_public(const uint8_t private_key[32], uint8_t public_key[32])
{
	EVP_PKEY *pkey = NULL;
	size_t length = 32;
	int ok = -1;

	pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, private_key, 32);
	if (!pkey) {
		return -1;
	}
	if (EVP_PKEY_get_raw_public_key(pkey, public_key, &length) == 1 && length == 32) {
		ok = 0;
	}
	EVP_PKEY_free(pkey);
	return ok;
}

int sid_crypto_x25519_generate(uint8_t private_key[32], uint8_t public_key[32])
{
	if (sid_crypto_random(private_key, 32) != 0) {
		return -1;
	}
	return sid_crypto_x25519_public(private_key, public_key);
}

int sid_crypto_x25519_shared(const uint8_t private_key[32],
                             const uint8_t peer_public[32],
                             uint8_t shared[32])
{
	EVP_PKEY *mine = NULL;
	EVP_PKEY *peer = NULL;
	EVP_PKEY_CTX *ctx = NULL;
	size_t length = 32;
	int ok = -1;

	mine = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, private_key, 32);
	peer = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, peer_public, 32);
	if (!mine || !peer) {
		goto done;
	}
	ctx = EVP_PKEY_CTX_new(mine, NULL);
	if (!ctx || EVP_PKEY_derive_init(ctx) != 1
	    || EVP_PKEY_derive_set_peer(ctx, peer) != 1
	    || EVP_PKEY_derive(ctx, shared, &length) != 1 || length != 32) {
		goto done;
	}
	ok = 0;
done:
	EVP_PKEY_CTX_free(ctx);
	EVP_PKEY_free(mine);
	EVP_PKEY_free(peer);
	return ok;
}

static int hkdf_hmac(const void *key,
                     size_t key_len,
                     const void *data,
                     size_t data_len,
                     uint8_t out[64])
{
	unsigned int length = 64;
	return HMAC(EVP_sha512(), key, (int)key_len,
	            (const unsigned char *)data, data_len, out, &length) ? 0 : -1;
}

int sid_crypto_hkdf_sha512(const void *salt,
                           size_t salt_len,
                           const void *ikm,
                           size_t ikm_len,
                           const void *info,
                           size_t info_len,
                           void *out,
                           size_t out_len)
{
	uint8_t zero_salt[64] = {0};
	uint8_t prk[64];
	uint8_t block[64];
	uint8_t *input = NULL;
	uint8_t *output = (uint8_t *)out;
	const uint8_t *effective_salt = salt ? (const uint8_t *)salt : zero_salt;
	size_t effective_salt_len = salt ? salt_len : 0;
	size_t produced = 0;
	uint8_t counter = 1;
	int result = -1;

	if (effective_salt_len == 0) {
		effective_salt = zero_salt;
		effective_salt_len = 64;
	}
	if (hkdf_hmac(effective_salt, effective_salt_len, ikm, ikm_len, prk) != 0) {
		return -1;
	}

	while (produced < out_len) {
		size_t previous_len = (produced == 0) ? 0 : 64;
		size_t offset = 0;
		size_t take;
		size_t block_len;

		input = (uint8_t *)malloc(previous_len + info_len + 1);
		if (!input) {
			return -1;
		}
		if (previous_len) {
			memcpy(input, block, previous_len);
			offset += previous_len;
		}
		if (info_len) {
			memcpy(input + offset, info, info_len);
			offset += info_len;
		}
		input[offset++] = counter++;
		if (hkdf_hmac(prk, 64, input, offset, block) != 0) {
			free(input);
			return -1;
		}
		free(input);
		take = out_len - produced;
		if (take > 64) {
			take = 64;
		}
		block_len = take;
		memcpy(output + produced, block, block_len);
		produced += take;
	}
	result = 0;
	return result;
}

static int chacha(const uint8_t key[32],
                  const uint8_t nonce[12],
                  const void *aad,
                  size_t aad_len,
                  const void *input,
                  size_t input_len,
                  uint8_t *output,
                  int encrypt)
{
	EVP_CIPHER_CTX *ctx = NULL;
	int length = 0;
	int total = 0;
	uint8_t tag[16];
	int ok = -1;

	ctx = EVP_CIPHER_CTX_new();
	if (!ctx) {
		return -1;
	}
	if (EVP_CipherInit_ex(ctx, EVP_chacha20_poly1305(), NULL, NULL, NULL, encrypt) != 1
	    || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_IVLEN, 12, NULL) != 1
	    || EVP_CipherInit_ex(ctx, NULL, NULL, key, nonce, encrypt) != 1) {
		goto done;
	}
	if (aad_len > 0 && EVP_CipherUpdate(ctx, NULL, &length, aad, (int)aad_len) != 1) {
		goto done;
	}
	if (input_len > 0) {
		size_t plain_len = encrypt ? input_len : input_len - 16;
		if (EVP_CipherUpdate(ctx, output, &length, input, (int)plain_len) != 1) {
			goto done;
		}
		total = length;
		if (encrypt) {
			if (EVP_CipherFinal_ex(ctx, output + total, &length) != 1) {
				goto done;
			}
			total += length;
			if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, tag) != 1) {
				goto done;
			}
			memcpy(output + total, tag, 16);
			total += 16;
		} else {
			memcpy(tag, (const uint8_t *)input + plain_len, 16);
			if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_TAG, 16, tag) != 1
			    || EVP_CipherFinal_ex(ctx, output + total, &length) != 1) {
				goto done;
			}
			total += length;
		}
	} else {
		if (encrypt) {
			if (EVP_CipherFinal_ex(ctx, output, &length) != 1
			    || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, tag) != 1) {
				goto done;
			}
			memcpy(output, tag, 16);
			total = 16;
		} else {
			goto done;
		}
	}
	ok = total;
done:
	EVP_CIPHER_CTX_free(ctx);
	return ok;
}

int sid_crypto_chacha_encrypt(const uint8_t key[32],
                              const uint8_t nonce[12],
                              const void *aad,
                              size_t aad_len,
                              const void *input,
                              size_t input_len,
                              uint8_t *output)
{
	return chacha(key, nonce, aad, aad_len, input, input_len, output, 1);
}

int sid_crypto_chacha_decrypt(const uint8_t key[32],
                              const uint8_t nonce[12],
                              const void *aad,
                              size_t aad_len,
                              const void *input,
                              size_t input_len,
                              uint8_t *output)
{
	if (input_len < 16) {
		return -1;
	}
	return chacha(key, nonce, aad, aad_len, input, input_len, output, 0);
}

static int digest_oneshot(const EVP_MD *md, const void *data, size_t length, uint8_t *out, unsigned int expected)
{
	unsigned int written = 0;

	if (EVP_Digest(data, length, out, &written, md, NULL) != 1 || written != expected) {
		return -1;
	}
	return 0;
}

int sid_crypto_sha512(const void *data, size_t length, uint8_t out[64])
{
	return digest_oneshot(EVP_sha512(), data, length, out, 64);
}

int sid_crypto_sha384(const void *data, size_t length, uint8_t out[48])
{
	return digest_oneshot(EVP_sha384(), data, length, out, 48);
}

int sid_crypto_md5(const void *data, size_t length, uint8_t out[16])
{
	EVP_MD_CTX *ctx = EVP_MD_CTX_new();
	unsigned int out_len = 0;
	int ok = -1;

	if (!ctx) {
		return -1;
	}
	/* EVP_Digest with MD5 requires the legacy/default provider; use EVP_MD_fetch. */
	EVP_MD_CTX_free(ctx);
	{
		EVP_MD *md = EVP_MD_fetch(NULL, "MD5", NULL);
		EVP_MD_CTX *c = EVP_MD_CTX_new();
		if (md && c && EVP_DigestInit_ex(c, md, NULL) == 1
		    && EVP_DigestUpdate(c, data, length) == 1
		    && EVP_DigestFinal_ex(c, out, &out_len) == 1 && out_len == 16) {
			ok = 0;
		}
		EVP_MD_CTX_free(c);
		EVP_MD_free(md);
	}
	return ok;
}

char *sid_base64_encode(const void *data, size_t length)
{
	size_t out_len = 4 * ((length + 2) / 3);
	char *out = (char *)malloc(out_len + 1);
	if (!out) {
		return NULL;
	}
	if (length > 0) {
		EVP_EncodeBlock((unsigned char *)out, (const unsigned char *)data, (int)length);
	}
	out[out_len] = '\0';
	return out;
}

uint8_t *sid_base64_decode(const char *text, size_t length, size_t *out_len)
{
	size_t max_len = (length / 4 + 1) * 3;
	uint8_t *out = (uint8_t *)malloc(max_len + 1);
	int decoded;
	if (!out) {
		return NULL;
	}
	decoded = EVP_DecodeBlock(out, (const unsigned char *)text, (int)length);
	if (decoded < 0) {
		free(out);
		return NULL;
	}
	while (decoded > 0 && length > 0 && text[length - 1] == '=') {
		decoded--;
		length--;
	}
	out[decoded] = '\0';
	if (out_len) {
		*out_len = (size_t)decoded;
	}
	return out;
}
