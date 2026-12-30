/*
 * sid_crypto.c
 * OpenSSL helpers for pairing and RemotePairing.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_crypto.h"
#include "sid_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

#include <simpleidevice/ca.h>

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

sid_error_t sid_ca_create_keybag_file(const char *path,
                                      const char *organization_name,
                                      uint8_t **certificate_out,
                                      size_t *certificate_len)
{
	EVP_PKEY_CTX *keygen = NULL;
	EVP_PKEY *key = NULL;
	X509 *certificate = NULL;
	X509_NAME *subject = NULL;
	ASN1_INTEGER *serial = NULL;
	BIGNUM *serial_number = NULL;
	unsigned char serial_bytes[16];
	BIO *bio = NULL;
	uint8_t *der = NULL;
	uint8_t *cursor = NULL;
	int der_len = 0;
	int remove_partial = 0;
	sid_error_t result = SID_E_CRYPTO;

	if (!path || !*path || !certificate_out || !certificate_len) {
		return sid_fail(SID_E_INVALID_ARG, "sid_ca_create_keybag_file: NULL argument");
	}
	*certificate_out = NULL;
	*certificate_len = 0;

	keygen = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, NULL);
	if (!keygen || EVP_PKEY_keygen_init(keygen) != 1
	    || EVP_PKEY_CTX_set_rsa_keygen_bits(keygen, 2048) != 1
	    || EVP_PKEY_keygen(keygen, &key) != 1) {
		result = sid_fail(SID_E_CRYPTO, "could not generate the supervision RSA key");
		goto out;
	}

	certificate = X509_new();
	if (!certificate) {
		result = sid_fail(SID_E_CRYPTO, "could not allocate the supervision certificate");
		goto out;
	}
	if (X509_set_version(certificate, 2) != 1
	    || X509_set_pubkey(certificate, key) != 1) {
		result = sid_fail(SID_E_CRYPTO, "could not initialise the supervision certificate");
		goto out;
	}

	if (RAND_bytes(serial_bytes, sizeof serial_bytes) != 1) {
		result = sid_fail(SID_E_CRYPTO, "could not generate the certificate serial number");
		goto out;
	}
	serial_bytes[0] &= 0x7f;
	serial_number = BN_bin2bn(serial_bytes, sizeof serial_bytes, NULL);
	serial = serial_number ? BN_to_ASN1_INTEGER(serial_number, NULL) : NULL;
	if (!serial || X509_set_serialNumber(certificate, serial) != 1) {
		result = sid_fail(SID_E_CRYPTO, "could not set the certificate serial number");
		goto out;
	}

	if (X509_gmtime_adj(X509_getm_notBefore(certificate), -60) == NULL
	    || X509_gmtime_adj(X509_getm_notAfter(certificate), 60 * 60 * 24 * 365 * 10) == NULL) {
		result = sid_fail(SID_E_CRYPTO, "could not set the certificate validity");
		goto out;
	}

	subject = (X509_NAME *)X509_get_subject_name(certificate);
	/* X.509 commonName is capped at 64 characters by ASN.1 (RFC 5280
	   ub-common-name).  Organization names supplied by callers may be longer
	   than that, so truncate on a UTF-8 character boundary instead of failing
	   the whole keybag creation.  The full name is still carried separately
	   (e.g. in the cloud configuration's OrganizationName field). */
	char cn_buf[64 * 4 + 1];
	cn_buf[0] = '\0';
	if (organization_name && *organization_name) {
		const unsigned char *p = (const unsigned char *)organization_name;
		size_t out = 0;
		size_t chars = 0;
		while (p[0] && chars < 64) {
			size_t clen = 1;
			if ((p[0] & 0x80) == 0) clen = 1;
			else if ((p[0] & 0xE0) == 0xC0) clen = 2;
			else if ((p[0] & 0xF0) == 0xE0) clen = 3;
			else if ((p[0] & 0xF8) == 0xF0) clen = 4;
			if (out + clen >= sizeof(cn_buf)) break;
			/* refuse to split a trailing multi-byte sequence */
			{
				size_t i;
				int complete = 1;
				for (i = 0; i < clen; i++) {
					if (p[i] == '\0') { complete = 0; break; }
				}
				if (!complete) break;
			}
			memcpy(cn_buf + out, p, clen);
			out += clen;
			p += clen;
			chars++;
		}
		cn_buf[out] = '\0';
	}
	if (cn_buf[0]
	    && X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_UTF8,
	                                 (const unsigned char *)cn_buf,
	                                 -1, -1, 0) != 1) {
		result = sid_fail(SID_E_CRYPTO, "could not set the certificate subject");
		goto out;
	}
	if (X509_set_issuer_name(certificate, subject) != 1
	    || X509_sign(certificate, key, EVP_sha256()) <= 0) {
		result = sid_fail(SID_E_CRYPTO, "could not sign the supervision certificate");
		goto out;
	}

	bio = BIO_new_file(path, "wb");
	if (!bio) {
		result = sid_fail(SID_E_IO, "could not open %s for writing", path);
		goto out;
	}
	remove_partial = 1;
	if (!PEM_write_bio_PrivateKey(bio, key, NULL, NULL, 0, NULL, NULL)
	    || !PEM_write_bio_X509(bio, certificate)) {
		result = sid_fail(SID_E_IO, "could not write the supervision keybag to %s", path);
		goto out;
	}
	if (BIO_free(bio) != 1) {
		bio = NULL;
		result = sid_fail(SID_E_IO, "could not write the supervision keybag to %s", path);
		goto out;
	}
	bio = NULL;

	der_len = i2d_X509(certificate, NULL);
	if (der_len <= 0) {
		result = sid_fail(SID_E_CRYPTO, "could not encode the supervision certificate");
		goto out;
	}
	der = (uint8_t *)malloc((size_t)der_len);
	if (!der) {
		result = sid_fail(SID_E_NO_MEMORY, "could not allocate the supervision certificate");
		goto out;
	}
	cursor = der;
	if (i2d_X509(certificate, &cursor) != der_len) {
		result = sid_fail(SID_E_CRYPTO, "could not encode the supervision certificate");
		goto out;
	}
	*certificate_out = der;
	*certificate_len = (size_t)der_len;
	der = NULL;
	result = SID_E_SUCCESS;

out:
	if (bio) {
		BIO_free(bio);
	}
	if (remove_partial && result != SID_E_SUCCESS) {
		remove(path);
	}
	free(der);
	ASN1_INTEGER_free(serial);
	BN_free(serial_number);
	X509_free(certificate);
	EVP_PKEY_free(key);
	EVP_PKEY_CTX_free(keygen);
	return result;
}
