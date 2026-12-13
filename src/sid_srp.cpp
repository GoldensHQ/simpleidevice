/*
 * sid_srp.cpp - RFC 5054 SRP-6a, SHA-256, Apple's username-less x.
 *
 * Mirrors the client in RustCrypto's `srp` crate with
 * `new_with_options(false)` (username_in_x = false), which is what Apple's
 * GrandSlam service expects.  Hashes are over fixed-width 256-byte values
 * for N, g, A and B as required by RFC 5054.
 */

#include "sid_srp.h"

#include <openssl/bn.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

namespace sid {

std::string sha256(const std::string& data)
{
	unsigned char digest[SHA256_DIGEST_LENGTH];
	SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), digest);
	return std::string(reinterpret_cast<char*>(digest), sizeof(digest));
}

std::string random_bytes(size_t length)
{
	std::string value(length, '\0');
	if (RAND_bytes(reinterpret_cast<unsigned char*>(&value[0]), static_cast<int>(length)) != 1)
		return "";
	return value;
}

/* RFC 3526 group 14 / RFC 5054 2048-bit safe prime. */
static const char* kPrimeN =
	"ac6bdb41324a9a9bf166de5e1389582faf72b6651987ee07fc3192943db56050"
	"a37329cbb4a099ed8193e0757767a13dd52312ab4b03310dcd7f48a9da04fd50"
	"e8083969edb767b0cf6095179a163ab3661a05fbd5faaae82918a9962f0b93b85"
	"5f97993ec975eeaa80d740adbf4ff747359d041d5c33ea71d281e446b14773bca"
	"97b43a23fb801676bd207a436c6481f1d2b9078717461a5b9d32e688f87748544"
	"523b524b0d57d5ea77a2775d2ecfa032cfbdbf52fb3786160279004e57ae6af87"
	"4e7303ce53299ccc041c7bc308d82a5698f3a8d0c38271ae35f8e9dbfbb694b5c"
	"803d89f7ae435de236d525f54759b65e372fcd68ef20fa7111f9e4aff73";

static std::string bn_to_string(const BIGNUM* value)
{
	if (!value) return "";
	int length = BN_num_bytes(value);
	std::string out(static_cast<size_t>(length), '\0');
	BN_bn2bin(value, reinterpret_cast<unsigned char*>(&out[0]));
	return out;
}

static std::string pad_bn(const BIGNUM* value, size_t length)
{
	std::string bytes = bn_to_string(value);
	if (bytes.size() > length) return bytes;
	return std::string(length - bytes.size(), '\0') + bytes;
}

static std::string xor_hashes(const std::string& a, const std::string& b)
{
	std::string out = a;
	for (size_t i = 0; i < out.size() && i < b.size(); i++)
		out[i] = static_cast<char>(static_cast<unsigned char>(out[i])
		                           ^ static_cast<unsigned char>(b[i]));
	return out;
}

Srp::Srp() : ctx_(BN_CTX_new()), n_(BN_new()), g_(BN_new())
{
	if (n_) BN_hex2bn(reinterpret_cast<BIGNUM**>(&n_), kPrimeN);
	if (g_) BN_set_word(reinterpret_cast<BIGNUM*>(g_), 2);
}

Srp::~Srp()
{
	if (ctx_) BN_CTX_free(reinterpret_cast<BN_CTX*>(ctx_));
	if (n_) BN_free(reinterpret_cast<BIGNUM*>(n_));
	if (g_) BN_free(reinterpret_cast<BIGNUM*>(g_));
}

std::string Srp::public_ephemeral(std::string* a_out)
{
	*a_out = random_bytes(32);
	if (a_out->empty() || !ctx_ || !n_ || !g_) return "";
	auto* ctx = reinterpret_cast<BN_CTX*>(ctx_);
	auto* n = reinterpret_cast<BIGNUM*>(n_);
	auto* g = reinterpret_cast<BIGNUM*>(g_);
	BIGNUM* a = BN_bin2bn(reinterpret_cast<const unsigned char*>(a_out->data()),
	                     static_cast<int>(a_out->size()), nullptr);
	BIGNUM* A = BN_new();
	std::string result;
	/* Apple expects A as a fixed-width 256-byte value. */
	if (a && A && BN_mod_exp(A, g, a, n, ctx) == 1) result = pad_bn(A, 256);
	if (A) BN_free(A);
	if (a) BN_free(a);
	return result;
}

bool Srp::process(const std::string& a_bytes, const std::string& username,
                  const std::string& password, const std::string& salt,
                  const std::string& b_bytes, std::string* proof,
                  std::string* expected_server_proof, std::string* key)
{
	if (!ctx_ || !n_ || !g_ || a_bytes.empty() || b_bytes.empty()) return false;
	auto* ctx = reinterpret_cast<BN_CTX*>(ctx_);
	auto* n = reinterpret_cast<BIGNUM*>(n_);
	auto* g = reinterpret_cast<BIGNUM*>(g_);

	BIGNUM* a = BN_bin2bn(reinterpret_cast<const unsigned char*>(a_bytes.data()),
	                     static_cast<int>(a_bytes.size()), nullptr);
	BIGNUM* A = BN_new();
	BIGNUM* B = BN_bin2bn(reinterpret_cast<const unsigned char*>(b_bytes.data()),
	                     static_cast<int>(b_bytes.size()), nullptr);
	BIGNUM* k = nullptr;
	BIGNUM* u = nullptr;
	BIGNUM* x = nullptr;
	BIGNUM* S = nullptr;
	bool ok = false;

	if (!a || !A || !B) goto done;

	/* Reject a malicious B == 0 mod N. */
	{
		BIGNUM* reduced = BN_new();
		if (!reduced || BN_nnmod(reduced, B, n, ctx) != 1 || BN_is_zero(reduced)) {
			if (reduced) BN_free(reduced);
			goto done;
		}
		BN_free(reduced);
	}
	if (BN_mod_exp(A, g, a, n, ctx) != 1) goto done;

	{
		/* k = H(N | PAD(g)), u = H(PAD(A) | PAD(B)), x = H(s | H(":" | P)). */
		/* k = H(N | PAD(g)) - one hash over the concatenation, not H(N)|H(g). */
		std::string kbytes = sha256(pad_bn(n, 256) + pad_bn(g, 256));
		std::string ubytes = sha256(pad_bn(A, 256) + pad_bn(B, 256));
		std::string xbytes = sha256(salt + sha256(std::string(":") + password));
		k = BN_bin2bn(reinterpret_cast<const unsigned char*>(kbytes.data()),
		              static_cast<int>(kbytes.size()), nullptr);
		u = BN_bin2bn(reinterpret_cast<const unsigned char*>(ubytes.data()),
		              static_cast<int>(ubytes.size()), nullptr);
		x = BN_bin2bn(reinterpret_cast<const unsigned char*>(xbytes.data()),
		              static_cast<int>(xbytes.size()), nullptr);
		if (!k || !u || !x) goto done;
	}

	{
		/* S = (B - k*g^x)^(a + u*x) mod N */
		BIGNUM* gx = BN_new();
		BIGNUM* kgx = BN_new();
		BIGNUM* base = BN_new();
		BIGNUM* ux = BN_new();
		BIGNUM* exp = BN_new();
		S = BN_new();
		bool math_ok = gx && kgx && base && ux && exp && S;
		if (math_ok) math_ok = BN_mod_exp(gx, g, x, n, ctx) == 1;
		if (math_ok) math_ok = BN_mod_mul(kgx, k, gx, n, ctx) == 1;
		if (math_ok) math_ok = BN_mod_sub(base, B, kgx, n, ctx) == 1;
		if (math_ok) math_ok = BN_mul(ux, u, x, ctx) == 1;
		if (math_ok) math_ok = BN_add(exp, a, ux) == 1;
		if (math_ok) math_ok = BN_mod_exp(S, base, exp, n, ctx) == 1;
		if (math_ok) {
			/* K = H(PAD(S)), with S padded to the group size. */
			std::string K = sha256(pad_bn(S, 256));
			std::string padded_A = pad_bn(A, 256);
			std::string hn_xor_hg = xor_hashes(sha256(pad_bn(n, 256)),
			                                  sha256(pad_bn(g, 256)));
			*proof = sha256(hn_xor_hg + sha256(username) + salt
			                + padded_A + b_bytes + K);
			*expected_server_proof = sha256(padded_A + *proof + K);
			/* The caller derives the SPD keys from the session key K. */
			*key = K;
		}
		if (gx) BN_free(gx);
		if (kgx) BN_free(kgx);
		if (base) BN_free(base);
		if (ux) BN_free(ux);
		if (exp) BN_free(exp);
		if (!math_ok) goto done;
	}
	ok = true;

done:
	if (a) BN_free(a);
	if (A) BN_free(A);
	if (B) BN_free(B);
	if (k) BN_free(k);
	if (u) BN_free(u);
	if (x) BN_free(x);
	if (S) BN_free(S);
	return ok;
}

} /* namespace sid */
