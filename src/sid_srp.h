/*
 * SRP-6a client used by the Apple ID (GrandSlam) login.
 *
 * Apple uses the 2048-bit RFC 5054 group with SHA-256 and a variant of x
 * that omits the username.  Internal to libimobiledevice; not installed.
 */

#ifndef SID_SRP_H
#define SID_SRP_H

#include <cstddef>
#include <string>

namespace sid {

std::string sha256(const std::string& data);
std::string random_bytes(size_t length);

class Srp {
public:
	Srp();
	~Srp();

	Srp(const Srp&) = delete;
	Srp& operator=(const Srp&) = delete;

	/* A = g^a mod N, returned as trimmed big-endian bytes. */
	std::string public_ephemeral(std::string* a_out);

	/* Computes the client proof, the expected server proof, and S. */
	bool process(const std::string& a, const std::string& username,
	             const std::string& password, const std::string& salt,
	             const std::string& b, std::string* proof,
	             std::string* expected_server_proof, std::string* key);

private:
	void* ctx_;
	void* n_;
	void* g_;
};

} /* namespace sid */

#endif /* SID_SRP_H */
