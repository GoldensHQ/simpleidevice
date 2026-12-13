/*
 * Verifies the Apple ID SRP client against an independent server-side
 * implementation of RFC 5054 SRP-6a.  Run with `make check`.
 */

#include "sid_srp.h"

#include <openssl/bn.h>

#include <cstdio>
#include <cstring>
#include <string>

static const char* kPrimeN =
	"ac6bdb41324a9a9bf166de5e1389582faf72b6651987ee07fc3192943db56050"
	"a37329cbb4a099ed8193e0757767a13dd52312ab4b03310dcd7f48a9da04fd50"
	"e8083969edb767b0cf6095179a163ab3661a05fbd5faaae82918a9962f0b93b85"
	"5f97993ec975eeaa80d740adbf4ff747359d041d5c33ea71d281e446b14773bca"
	"97b43a23fb801676bd207a436c6481f1d2b9078717461a5b9d32e688f87748544"
	"523b524b0d57d5ea77a2775d2ecfa032cfbdbf52fb3786160279004e57ae6af87"
	"4e7303ce53299ccc041c7bc308d82a5698f3a8d0c38271ae35f8e9dbfbb694b5c"
	"803d89f7ae435de236d525f54759b65e372fcd68ef20fa7111f9e4aff73";

static std::string bn_bytes(const BIGNUM* value)
{
	std::string out(static_cast<size_t>(BN_num_bytes(value)), '\0');
	BN_bn2bin(value, reinterpret_cast<unsigned char*>(&out[0]));
	return out;
}

static std::string pad(const BIGNUM* value, size_t width)
{
	std::string bytes = bn_bytes(value);
	return std::string(width - bytes.size(), '\0') + bytes;
}

static BIGNUM* bn_from_bytes(const std::string& bytes)
{
	return BN_bin2bn(reinterpret_cast<const unsigned char*>(bytes.data()),
	                 static_cast<int>(bytes.size()), nullptr);
}

static std::string xor_hashes(const std::string& a, const std::string& b)
{
	std::string out = a;
	for (size_t i = 0; i < out.size(); i++)
		out[i] = static_cast<char>(static_cast<unsigned char>(out[i])
		                           ^ static_cast<unsigned char>(b[i]));
	return out;
}

static bool run_case(const std::string& username, const std::string& password,
                     const std::string& salt, const std::string& b_bytes)
{
	BIGNUM* n = nullptr;
	BN_hex2bn(&n, kPrimeN);
	BIGNUM* g = BN_new();
	BN_set_word(g, 2);
	BIGNUM* b = bn_from_bytes(b_bytes);
	BN_CTX* ctx = BN_CTX_new();

	/* x = H(s | H(":" | P)) - Apple omits the username. */
	std::string x_bytes = sid::sha256(salt + sid::sha256(std::string(":") + password));
	BIGNUM* x = bn_from_bytes(x_bytes);
	BIGNUM* v = BN_new();
	BN_mod_exp(v, g, x, n, ctx);

	/* k = H(N | PAD(g)), B = k*v + g^b mod N */
	std::string k_bytes = sid::sha256(pad(n, 256) + pad(g, 256));
	BIGNUM* k = bn_from_bytes(k_bytes);
	BIGNUM* gx = BN_new();
	BN_mod_exp(gx, g, b, n, ctx);
	BIGNUM* kv = BN_new();
	BN_mod_mul(kv, k, v, n, ctx);
	BIGNUM* B = BN_new();
	BN_mod_add(B, kv, gx, n, ctx);
	std::string B_bytes = bn_bytes(B);

	/* Client side. */
	sid::Srp client;
	std::string a_bytes;
	std::string A_bytes = client.public_ephemeral(&a_bytes);
	std::string proof;
	std::string expected_m2;
	std::string key;
	bool client_ok = client.process(a_bytes, username, password, salt, B_bytes,
	                                &proof, &expected_m2, &key);

	/* Server side S = (A * v^u)^b mod N. */
	BIGNUM* A = bn_from_bytes(A_bytes);
	BIGNUM* u_num = bn_from_bytes(sid::sha256(pad(A, 256) + pad(B, 256)));
	BIGNUM* vu = BN_new();
	BN_mod_exp(vu, v, u_num, n, ctx);
	BIGNUM* Avu = BN_new();
	BN_mod_mul(Avu, A, vu, n, ctx);
	BIGNUM* S = BN_new();
	BN_mod_exp(S, Avu, b, n, ctx);
	/* Apple pads S to the group width before hashing it into K. */
	std::string S_server = pad(S, 256);
	std::string K = sid::sha256(S_server);

	std::string m1_server = sid::sha256(
		xor_hashes(sid::sha256(pad(n, 256)), sid::sha256(pad(g, 256)))
		+ sid::sha256(username) + salt + A_bytes + B_bytes + K);
	std::string m2_server = sid::sha256(A_bytes + m1_server + K);

	bool ok = client_ok && key == K && proof == m1_server
	          && expected_m2 == m2_server;
	if (!ok) {
		std::fprintf(stderr, "SRP mismatch: client=%d key=%d m1=%d m2=%d\n",
		             client_ok, key == S_server, proof == m1_server,
		             expected_m2 == m2_server);
		auto hex = [](const std::string& bytes) {
			static const char* d = "0123456789abcdef";
			std::string out;
			for (unsigned char c : bytes) { out += d[c >> 4]; out += d[c & 15]; }
			return out;
		};
		std::fprintf(stderr, "  client S: %s\n  server S: %s\n  client a: %s\n  b: %s\n",
		             hex(key).c_str(), hex(S_server).c_str(), hex(a_bytes).c_str(),
		             hex(b_bytes).c_str());
	}

	BN_free(n); BN_free(g); BN_free(b); BN_free(x); BN_free(v); BN_free(k);
	BN_free(gx); BN_free(kv); BN_free(B); BN_free(A); BN_free(u_num);
	BN_free(vu); BN_free(Avu); BN_free(S);
	BN_CTX_free(ctx);
	return ok;
}

int main()
{
	bool ok = true;
	ok = run_case("user@example.com", std::string(32, '\x5a'),
	              std::string(32, '\x11'), std::string(32, '\x22')) && ok;
	ok = run_case("appleid@icloud.com", sid::sha256("correct horse battery staple"),
	              sid::sha256("salt"), sid::sha256("server secret")) && ok;
	if (!ok) return 1;
	std::printf("test_srp: OK\n");
	return 0;
}
