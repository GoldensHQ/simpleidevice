/*
 * sid_srp.c
 * SRP-6a (3072-bit RFC 5054 group, SHA-512) for Apple RemotePairing pair-setup.
 * Matches idevice-srp 0.6.0 (used by AirCard): u = H(A | B) with the minimal
 * big-endian bytes of A and B, M1 = H(H(N)^H(g) | H(user) | salt | PAD(A) |
 * PAD(B) | K), M2 = H(A | M1 | K) with minimal A. The server side also accepts
 * the other padding combinations as fallbacks.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_srp6a.h"
#include "sid_crypto.h"

#include <stdlib.h>
#include <string.h>

#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>

/* RFC 5054 3072-bit group prime. */
static const uint8_t SRP_N[SID_SRP_N_LEN] = {
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xC9, 0x0F, 0xDA, 0xA2, 0x21, 0x68, 0xC2, 0x34,
	0xC4, 0xC6, 0x62, 0x8B, 0x80, 0xDC, 0x1C, 0xD1, 0x29, 0x02, 0x4E, 0x08, 0x8A, 0x67, 0xCC, 0x74,
	0x02, 0x0B, 0xBE, 0xA6, 0x3B, 0x13, 0x9B, 0x22, 0x51, 0x4A, 0x08, 0x79, 0x8E, 0x34, 0x04, 0xDD,
	0xEF, 0x95, 0x19, 0xB3, 0xCD, 0x3A, 0x43, 0x1B, 0x30, 0x2B, 0x0A, 0x6D, 0xF2, 0x5F, 0x14, 0x37,
	0x4F, 0xE1, 0x35, 0x6D, 0x6D, 0x51, 0xC2, 0x45, 0xE4, 0x85, 0xB5, 0x76, 0x62, 0x5E, 0x7E, 0xC6,
	0xF4, 0x4C, 0x42, 0xE9, 0xA6, 0x37, 0xED, 0x6B, 0x0B, 0xFF, 0x5C, 0xB6, 0xF4, 0x06, 0xB7, 0xED,
	0xEE, 0x38, 0x6B, 0xFB, 0x5A, 0x89, 0x9F, 0xA5, 0xAE, 0x9F, 0x24, 0x11, 0x7C, 0x4B, 0x1F, 0xE6,
	0x49, 0x28, 0x66, 0x51, 0xEC, 0xE4, 0x5B, 0x3D, 0xC2, 0x00, 0x7C, 0xB8, 0xA1, 0x63, 0xBF, 0x05,
	0x98, 0xDA, 0x48, 0x36, 0x1C, 0x55, 0xD3, 0x9A, 0x69, 0x16, 0x3F, 0xA8, 0xFD, 0x24, 0xCF, 0x5F,
	0x83, 0x65, 0x5D, 0x23, 0xDC, 0xA3, 0xAD, 0x96, 0x1C, 0x62, 0xF3, 0x56, 0x20, 0x85, 0x52, 0xBB,
	0x9E, 0xD5, 0x29, 0x07, 0x70, 0x96, 0x96, 0x6D, 0x67, 0x0C, 0x35, 0x4E, 0x4A, 0xBC, 0x98, 0x04,
	0xF1, 0x74, 0x6C, 0x08, 0xCA, 0x18, 0x21, 0x7C, 0x32, 0x90, 0x5E, 0x46, 0x2E, 0x36, 0xCE, 0x3B,
	0xE3, 0x9E, 0x77, 0x2C, 0x18, 0x0E, 0x86, 0x03, 0x9B, 0x27, 0x83, 0xA2, 0xEC, 0x07, 0xA2, 0x8F,
	0xB5, 0xC5, 0x5D, 0xF0, 0x6F, 0x4C, 0x52, 0xC9, 0xDE, 0x2B, 0xCB, 0xF6, 0x95, 0x58, 0x17, 0x18,
	0x39, 0x95, 0x49, 0x7C, 0xEA, 0x95, 0x6A, 0xE5, 0x15, 0xD2, 0x26, 0x18, 0x98, 0xFA, 0x05, 0x10,
	0x15, 0x72, 0x8E, 0x5A, 0x8A, 0xAC, 0xAA, 0xC4, 0x2D, 0xAD, 0x33, 0x17, 0x0D, 0x04, 0x50, 0x7A,
	0x33, 0xA8, 0x55, 0x21, 0xAB, 0xDF, 0x1C, 0xBA, 0x64, 0xEC, 0xFB, 0x85, 0x04, 0x58, 0xDB, 0xEF,
	0x0A, 0x8A, 0xEA, 0x71, 0x57, 0x5D, 0x06, 0x0C, 0x7D, 0xB3, 0x97, 0x0F, 0x85, 0xA6, 0xE1, 0xE4,
	0xC7, 0xAB, 0xF5, 0xAE, 0x8C, 0xDB, 0x09, 0x33, 0xD7, 0x1E, 0x8C, 0x94, 0xE0, 0x4A, 0x25, 0x61,
	0x9D, 0xCE, 0xE3, 0xD2, 0x26, 0x1A, 0xD2, 0xEE, 0x6B, 0xF1, 0x2F, 0xFA, 0x06, 0xD9, 0x8A, 0x08,
	0x64, 0xD8, 0x76, 0x02, 0x73, 0x3E, 0xC8, 0x6A, 0x64, 0x52, 0x1F, 0x2B, 0x18, 0x17, 0x7B, 0x20,
	0x0C, 0xBB, 0xE1, 0x17, 0x57, 0x7A, 0x61, 0x5D, 0x6C, 0x77, 0x09, 0x88, 0xC0, 0xBA, 0xD9, 0x46,
	0xE2, 0x08, 0xE2, 0x4F, 0xA0, 0x74, 0xE5, 0xAB, 0x31, 0x43, 0xDB, 0x5B, 0xFC, 0xE0, 0xFD, 0x10,
	0x8E, 0x4B, 0x82, 0xD1, 0x20, 0xA9, 0x3A, 0xD2, 0xCA, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

static BIGNUM *bn_from_bytes(const uint8_t *data, size_t length)
{
	return BN_bin2bn(data, (int)length, NULL);
}

/* Writes the canonical (no leading zero) big-endian form. */
static int bn_to_bytes(const BIGNUM *value, uint8_t *out, size_t out_size, size_t *out_len)
{
	int length = BN_num_bytes(value);

	if (length <= 0) {
		if (out_size < 1) {
			return -1;
		}
		out[0] = 0;
		*out_len = 1;
		return 0;
	}
	if ((size_t)length > out_size) {
		return -1;
	}
	BN_bn2bin(value, out);
	*out_len = (size_t)length;
	return 0;
}

static void pad_to_n(const uint8_t *value, size_t length, uint8_t out[SID_SRP_N_LEN])
{
	memset(out, 0, SID_SRP_N_LEN);
	if (length > SID_SRP_N_LEN) {
		memcpy(out, value + (length - SID_SRP_N_LEN), SID_SRP_N_LEN);
	} else if (length > 0) {
		memcpy(out + (SID_SRP_N_LEN - length), value, length);
	}
}

static int hash_init(EVP_MD_CTX **ctx)
{
	*ctx = EVP_MD_CTX_new();
	if (!*ctx) {
		return -1;
	}
	if (EVP_DigestInit_ex(*ctx, EVP_sha512(), NULL) != 1) {
		EVP_MD_CTX_free(*ctx);
		*ctx = NULL;
		return -1;
	}
	return 0;
}

static int hash_update(EVP_MD_CTX *ctx, const void *data, size_t length)
{
	if (length == 0) {
		return 0;
	}
	return EVP_DigestUpdate(ctx, data, length) == 1 ? 0 : -1;
}

static int hash_final(EVP_MD_CTX *ctx, uint8_t out[SID_SRP_HASH_LEN])
{
	unsigned int length = 0;
	int ok = EVP_DigestFinal_ex(ctx, out, &length) == 1 && length == SID_SRP_HASH_LEN ? 0 : -1;
	EVP_MD_CTX_free(ctx);
	return ok;
}

typedef struct srp_context {
	BN_CTX *bn;
	BIGNUM *n;
	BIGNUM *g;
	BIGNUM *k;
} srp_context_t;

static void srp_context_free(srp_context_t *context)
{
	BN_free(context->n);
	BN_free(context->g);
	BN_free(context->k);
	BN_CTX_free(context->bn);
	memset(context, 0, sizeof(*context));
}

static int srp_context_init(srp_context_t *context)
{
	static const uint8_t g = 5;
	uint8_t padded_g[SID_SRP_N_LEN];
	uint8_t digest[SID_SRP_HASH_LEN];
	EVP_MD_CTX *ctx = NULL;

	memset(context, 0, sizeof(*context));
	context->bn = BN_CTX_new();
	context->n = bn_from_bytes(SRP_N, sizeof(SRP_N));
	context->g = bn_from_bytes(&g, 1);
	if (!context->bn || !context->n || !context->g) {
		srp_context_free(context);
		return -1;
	}
	memset(padded_g, 0, sizeof(padded_g));
	padded_g[SID_SRP_N_LEN - 1] = g;
	if (hash_init(&ctx) != 0
	    || hash_update(ctx, SRP_N, SID_SRP_N_LEN) != 0
	    || hash_update(ctx, padded_g, sizeof(padded_g)) != 0
	    || hash_final(ctx, digest) != 0) {
		srp_context_free(context);
		return -1;
	}
	context->k = bn_from_bytes(digest, sizeof(digest));
	if (!context->k) {
		srp_context_free(context);
		return -1;
	}
	return 0;
}

/* x = H(salt || H(username || ":" || pin)) */
static BIGNUM *compute_x(const char *pin, const uint8_t *salt, size_t salt_len)
{
	EVP_MD_CTX *ctx = NULL;
	uint8_t identity[SID_SRP_HASH_LEN];
	uint8_t digest[SID_SRP_HASH_LEN];
	BIGNUM *x = NULL;

	if (!pin || strlen(pin) < 6 || !salt) {
		return NULL;
	}
	if (hash_init(&ctx) != 0
	    || hash_update(ctx, "Pair-Setup", 10) != 0
	    || hash_update(ctx, ":", 1) != 0
	    || hash_update(ctx, pin, 6) != 0
	    || hash_final(ctx, identity) != 0) {
		return NULL;
	}
	if (hash_init(&ctx) != 0
	    || hash_update(ctx, salt, salt_len) != 0
	    || hash_update(ctx, identity, sizeof(identity)) != 0
	    || hash_final(ctx, digest) != 0) {
		return NULL;
	}
	x = bn_from_bytes(digest, sizeof(digest));
	return x;
}

/* u = H(A | B): minimal big-endian, or zero-padded to the group width when
 * padded is non-zero. */
static int compute_u(const BIGNUM *a, const BIGNUM *b, int padded, BIGNUM **out)
{
	uint8_t a_bytes[SID_SRP_N_LEN];
	uint8_t b_bytes[SID_SRP_N_LEN];
	uint8_t a_pad[SID_SRP_N_LEN];
	uint8_t b_pad[SID_SRP_N_LEN];
	uint8_t digest[SID_SRP_HASH_LEN];
	size_t a_len = 0;
	size_t b_len = 0;
	EVP_MD_CTX *ctx = NULL;
	const uint8_t *a_in;
	const uint8_t *b_in;
	size_t a_in_len;
	size_t b_in_len;

	if (bn_to_bytes(a, a_bytes, sizeof(a_bytes), &a_len) != 0
	    || bn_to_bytes(b, b_bytes, sizeof(b_bytes), &b_len) != 0) {
		return -1;
	}
	if (padded) {
		pad_to_n(a_bytes, a_len, a_pad);
		pad_to_n(b_bytes, b_len, b_pad);
		a_in = a_pad;
		a_in_len = sizeof(a_pad);
		b_in = b_pad;
		b_in_len = sizeof(b_pad);
	} else {
		a_in = a_bytes;
		a_in_len = a_len;
		b_in = b_bytes;
		b_in_len = b_len;
	}
	if (hash_init(&ctx) != 0
	    || hash_update(ctx, a_in, a_in_len) != 0
	    || hash_update(ctx, b_in, b_in_len) != 0
	    || hash_final(ctx, digest) != 0) {
		return -1;
	}
	*out = bn_from_bytes(digest, sizeof(digest));
	return *out ? 0 : -1;
}

static int compute_proofs_impl(const BIGNUM *a,
                               const BIGNUM *b,
                               const uint8_t key[SID_SRP_HASH_LEN],
                               int padded_ab_for_m1,
                               const uint8_t *salt,
                               size_t salt_len,
                               uint8_t m1[SID_SRP_HASH_LEN],
                               uint8_t m2[SID_SRP_HASH_LEN],
                               const srp_context_t *context)
{
	uint8_t n_hash[SID_SRP_HASH_LEN];
	uint8_t g_hash[SID_SRP_HASH_LEN];
	uint8_t hng[SID_SRP_HASH_LEN];
	static const uint8_t g_byte = 5;
	uint8_t h_user[SID_SRP_HASH_LEN];
	uint8_t a_bytes[SID_SRP_N_LEN];
	uint8_t b_bytes[SID_SRP_N_LEN];
	uint8_t a_pad[SID_SRP_N_LEN];
	uint8_t b_pad[SID_SRP_N_LEN];
	size_t a_len = 0;
	size_t b_len = 0;
	size_t i;
	EVP_MD_CTX *ctx = NULL;

	(void)context;
	if (sid_crypto_sha512(SRP_N, SID_SRP_N_LEN, n_hash) != 0
	    || sid_crypto_sha512(&g_byte, 1, g_hash) != 0
	    || sid_crypto_sha512("Pair-Setup", 10, h_user) != 0) {
		return -1;
	}
	for (i = 0; i < sizeof(hng); i++) {
		hng[i] = (uint8_t)(n_hash[i] ^ g_hash[i]);
	}
	if (bn_to_bytes(a, a_bytes, sizeof(a_bytes), &a_len) != 0
	    || bn_to_bytes(b, b_bytes, sizeof(b_bytes), &b_len) != 0) {
		return -1;
	}

	/* M1 hashes A and B padded to the group width (idevice-srp 0.6.0). */
	if (hash_init(&ctx) != 0
	    || hash_update(ctx, hng, sizeof(hng)) != 0
	    || hash_update(ctx, h_user, sizeof(h_user)) != 0
	    || hash_update(ctx, salt, salt_len) != 0) {
		return -1;
	}
	if (padded_ab_for_m1) {
		pad_to_n(a_bytes, a_len, a_pad);
		pad_to_n(b_bytes, b_len, b_pad);
		if (hash_update(ctx, a_pad, sizeof(a_pad)) != 0
		    || hash_update(ctx, b_pad, sizeof(b_pad)) != 0) {
			EVP_MD_CTX_free(ctx);
			return -1;
		}
	} else if (hash_update(ctx, a_bytes, a_len) != 0
	           || hash_update(ctx, b_bytes, b_len) != 0) {
		EVP_MD_CTX_free(ctx);
		return -1;
	}
	if (hash_update(ctx, key, SID_SRP_HASH_LEN) != 0
	    || hash_final(ctx, m1) != 0) {
		return -1;
	}
	if (hash_init(&ctx) != 0
	    || hash_update(ctx, a_bytes, a_len) != 0
	    || hash_update(ctx, m1, SID_SRP_HASH_LEN) != 0
	    || hash_update(ctx, key, SID_SRP_HASH_LEN) != 0
	    || hash_final(ctx, m2) != 0) {
		return -1;
	}
	return 0;
}

int sid_srp_client_start(sid_srp_client_t *client)
{
	srp_context_t context;
	BIGNUM *a = NULL;
	BIGNUM *a_pub = NULL;
	uint8_t a_bytes[SID_SRP_N_LEN];
	size_t a_len = 0;

	if (!client || sid_crypto_random(client->a_private, sizeof(client->a_private)) != 0) {
		return -1;
	}
	if (srp_context_init(&context) != 0) {
		return -1;
	}
	a = bn_from_bytes(client->a_private, sizeof(client->a_private));
	a_pub = BN_new();
	if (!a || !a_pub || BN_mod_exp(a_pub, context.g, a, context.n, context.bn) != 1
	    || bn_to_bytes(a_pub, a_bytes, sizeof(a_bytes), &a_len) != 0) {
		BN_free(a);
		BN_free(a_pub);
		srp_context_free(&context);
		return -1;
	}
	pad_to_n(a_bytes, a_len, client->a_public);
	BN_free(a);
	BN_free(a_pub);
	srp_context_free(&context);
	return 0;
}

int sid_srp_client_process(sid_srp_client_t *client,
                           const char *pin,
                           const uint8_t *salt,
                           size_t salt_len,
                           const uint8_t *b_public,
                           size_t b_public_len)
{
	srp_context_t context;
	BIGNUM *a = NULL;
	BIGNUM *a_pub = NULL;
	BIGNUM *b = NULL;
	BIGNUM *k = NULL;
	BIGNUM *x = NULL;
	BIGNUM *u = NULL;
	BIGNUM *gx = NULL;
	BIGNUM *kgx = NULL;
	BIGNUM *base = NULL;
	BIGNUM *ux = NULL;
	BIGNUM *exp = NULL;
	BIGNUM *s = NULL;
	uint8_t s_bytes[SID_SRP_N_LEN];
	size_t s_len = 0;
	int ok = -1;

	if (!client || !pin || !salt || !b_public || b_public_len == 0) {
		return -1;
	}
	if (srp_context_init(&context) != 0) {
		return -1;
	}
	a = bn_from_bytes(client->a_private, sizeof(client->a_private));
	/* A is recomputed from a; the stored a_public is padded and not used. */
	a_pub = BN_new();
	b = bn_from_bytes(b_public, b_public_len);
	k = BN_dup(context.k);
	x = compute_x(pin, salt, salt_len);
	if (!a || !a_pub || !b || !k || !x
	    || BN_mod_exp(a_pub, context.g, a, context.n, context.bn) != 1) {
		goto done;
	}
	if (BN_mod(b, b, context.n, context.bn) != 1 || BN_is_zero(b)) {
		goto done;
	}
	if (compute_u(a_pub, b, 0, &u) != 0) {
		goto done;
	}
	gx = BN_new();
	kgx = BN_new();
	base = BN_new();
	ux = BN_new();
	exp = BN_new();
	s = BN_new();
	if (!gx || !kgx || !base || !ux || !exp || !s) {
		goto done;
	}
	if (BN_mod_exp(gx, context.g, x, context.n, context.bn) != 1
	    || BN_mod_mul(kgx, k, gx, context.n, context.bn) != 1
	    || BN_mod_sub(base, b, kgx, context.n, context.bn) != 1
	    || BN_mul(ux, u, x, context.bn) != 1
	    || BN_add(exp, ux, a) != 1
	    || BN_mod_exp(s, base, exp, context.n, context.bn) != 1) {
		goto done;
	}
	if (bn_to_bytes(s, s_bytes, sizeof(s_bytes), &s_len) != 0) {
		goto done;
	}
	if (sid_crypto_sha512(s_bytes, s_len, client->key) != 0) {
		goto done;
	}
	if (compute_proofs_impl(a_pub, b, client->key, 1, salt, salt_len,
	                        client->m1, client->m2, &context) != 0) {
		goto done;
	}
	ok = 0;
done:
	BN_free(a);
	BN_free(a_pub);
	BN_free(b);
	BN_free(k);
	BN_free(x);
	BN_free(u);
	BN_free(gx);
	BN_free(kgx);
	BN_free(base);
	BN_free(ux);
	BN_free(exp);
	BN_free(s);
	srp_context_free(&context);
	return ok;
}

int sid_srp_verifier(const char *pin,
                     const uint8_t *salt,
                     size_t salt_len,
                     uint8_t *out,
                     size_t out_size,
                     size_t *out_len)
{
	srp_context_t context;
	BIGNUM *x = NULL;
	BIGNUM *v = NULL;
	int ok = -1;

	if (!pin || strlen(pin) < 6 || !salt || !out || !out_len) {
		return -1;
	}
	if (srp_context_init(&context) != 0) {
		return -1;
	}
	x = compute_x(pin, salt, salt_len);
	v = BN_new();
	if (x && v && BN_mod_exp(v, context.g, x, context.n, context.bn) == 1
	    && bn_to_bytes(v, out, out_size, out_len) == 0) {
		ok = 0;
	}
	BN_free(x);
	BN_free(v);
	srp_context_free(&context);
	return ok;
}

int sid_srp_server_start(sid_srp_server_t *server,
                         const uint8_t *verifier,
                         size_t verifier_len)
{
	srp_context_t context;
	BIGNUM *v = NULL;
	BIGNUM *b = NULL;
	BIGNUM *kv = NULL;
	BIGNUM *gb = NULL;
	BIGNUM *b_pub = NULL;
	uint8_t bytes[SID_SRP_N_LEN];
	size_t len = 0;
	int attempt;
	int ok = -1;

	if (!server || !verifier || verifier_len == 0) {
		return -1;
	}
	if (srp_context_init(&context) != 0) {
		return -1;
	}
	v = bn_from_bytes(verifier, verifier_len);
	if (!v) {
		goto done;
	}
	for (attempt = 0; attempt < 64; attempt++) {
		if (sid_crypto_random(server->b_private, sizeof(server->b_private)) != 0) {
			goto done;
		}
		b = bn_from_bytes(server->b_private, sizeof(server->b_private));
		kv = BN_new();
		gb = BN_new();
		b_pub = BN_new();
		if (!b || !kv || !gb || !b_pub) {
			goto done;
		}
		if (BN_mod_mul(kv, context.k, v, context.n, context.bn) != 1
		    || BN_mod_exp(gb, context.g, b, context.n, context.bn) != 1
		    || BN_mod_add(b_pub, kv, gb, context.n, context.bn) != 1) {
			goto done;
		}
		if (BN_num_bytes(b_pub) != SID_SRP_N_LEN) {
			BN_free(b);
			b = NULL;
			BN_free(kv);
			kv = NULL;
			BN_free(gb);
			gb = NULL;
			BN_free(b_pub);
			b_pub = NULL;
			continue;
		}
		if (bn_to_bytes(b_pub, bytes, sizeof(bytes), &len) != 0) {
			goto done;
		}
		memset(server->b_public, 0, sizeof(server->b_public));
		memcpy(server->b_public + (SID_SRP_N_LEN - len), bytes, len);
		ok = 0;
		break;
	}
done:
	BN_free(v);
	BN_free(b);
	BN_free(kv);
	BN_free(gb);
	BN_free(b_pub);
	srp_context_free(&context);
	return ok;
}

static int server_compute_variant(const srp_context_t *context,
                                  const BIGNUM *v,
                                  const BIGNUM *b,
                                  const BIGNUM *a,
                                  const BIGNUM *b_pub,
                                  const uint8_t *salt,
                                  size_t salt_len,
                                  int u_padded,
                                  int m1_padded,
                                  uint8_t key[SID_SRP_HASH_LEN],
                                  uint8_t m1[SID_SRP_HASH_LEN],
                                  uint8_t m2[SID_SRP_HASH_LEN])
{
	BIGNUM *u = NULL;
	BIGNUM *vu = NULL;
	BIGNUM *base = NULL;
	BIGNUM *s = NULL;
	uint8_t bytes[SID_SRP_N_LEN];
	size_t len = 0;
	int ok = -1;

	if (compute_u(a, b_pub, u_padded, &u) != 0) {
		goto done;
	}
	vu = BN_new();
	base = BN_new();
	s = BN_new();
	if (!vu || !base || !s) {
		goto done;
	}
	if (BN_mod_exp(vu, v, u, context->n, context->bn) != 1
	    || BN_mod_mul(base, a, vu, context->n, context->bn) != 1
	    || BN_mod_exp(s, base, b, context->n, context->bn) != 1) {
		goto done;
	}
	if (bn_to_bytes(s, bytes, sizeof(bytes), &len) != 0
	    || sid_crypto_sha512(bytes, len, key) != 0) {
		goto done;
	}
	if (compute_proofs_impl(a, b_pub, key, m1_padded, salt, salt_len,
	                        m1, m2, context) != 0) {
		goto done;
	}
	ok = 0;
done:
	BN_free(u);
	BN_free(vu);
	BN_free(base);
	BN_free(s);
	return ok;
}

int sid_srp_server_process(sid_srp_server_t *server,
                           const uint8_t *verifier,
                           size_t verifier_len,
                           const uint8_t *a_public,
                           size_t a_public_len,
                           const uint8_t *salt,
                           size_t salt_len)
{
	static const int variants[4][2] = {
		{0, 1}, /* idevice-srp 0.6.0 / AirCard: u minimal, M1 padded */
		{1, 1}, /* u padded, M1 padded */
		{0, 0}, /* u minimal, M1 minimal */
		{1, 0}, /* BariStore: u padded, M1 minimal */
	};
	srp_context_t context;
	BIGNUM *v = NULL;
	BIGNUM *b = NULL;
	BIGNUM *a = NULL;
	BIGNUM *b_pub = NULL;
	int index;
	int ok = -1;

	if (!server || !verifier || verifier_len == 0 || !a_public || a_public_len == 0) {
		return -1;
	}
	if (srp_context_init(&context) != 0) {
		return -1;
	}
	v = bn_from_bytes(verifier, verifier_len);
	b = bn_from_bytes(server->b_private, sizeof(server->b_private));
	a = bn_from_bytes(a_public, a_public_len);
	b_pub = bn_from_bytes(server->b_public, sizeof(server->b_public));
	if (!v || !b || !a || !b_pub) {
		goto done;
	}
	if (BN_mod(a, a, context.n, context.bn) != 1 || BN_is_zero(a)) {
		goto done;
	}
	/* Variant 0 lives in the main fields; variants 1..3 in alt_*. */
	if (server_compute_variant(&context, v, b, a, b_pub, salt, salt_len,
	                           variants[0][0], variants[0][1],
	                           server->key, server->m1, server->m2) != 0) {
		goto done;
	}
	for (index = 1; index < 4; index++) {
		if (server_compute_variant(&context, v, b, a, b_pub, salt, salt_len,
		                           variants[index][0], variants[index][1],
		                           server->alt_key[index - 1],
		                           server->alt_m1[index - 1],
		                           server->alt_m2[index - 1]) != 0) {
			goto done;
		}
	}
	server->matched_variant = 0;
	ok = 0;
done:
	BN_free(v);
	BN_free(b);
	BN_free(a);
	BN_free(b_pub);
	srp_context_free(&context);
	return ok;
}

int sid_srp_server_verify_client(sid_srp_server_t *server,
                                 const uint8_t *proof,
                                 size_t proof_len)
{
	int index;

	if (!server || !proof || proof_len != SID_SRP_HASH_LEN) {
		return -1;
	}
	if (CRYPTO_memcmp(server->m1, proof, SID_SRP_HASH_LEN) == 0) {
		server->matched_variant = 0;
		return 0;
	}
	for (index = 1; index < 4; index++) {
		if (CRYPTO_memcmp(server->alt_m1[index - 1], proof,
		                  SID_SRP_HASH_LEN) == 0) {
			memcpy(server->m1, server->alt_m1[index - 1], SID_SRP_HASH_LEN);
			memcpy(server->m2, server->alt_m2[index - 1], SID_SRP_HASH_LEN);
			memcpy(server->key, server->alt_key[index - 1], SID_SRP_HASH_LEN);
			server->matched_variant = index;
			return 0;
		}
	}
	return -1;
}
