/*
 * sid_srp.h
 * SRP-6a (3072-bit RFC 5054 group, SHA-512) for Apple RemotePairing pair-setup.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_SRP6A_H
#define SIMPLEIDEVICE_SRP6A_H

#include <stddef.h>
#include <stdint.h>

#define SID_SRP_N_LEN 384
#define SID_SRP_HASH_LEN 64

typedef struct sid_srp_client {
	uint8_t a_private[32];
	uint8_t a_public[SID_SRP_N_LEN];
	uint8_t m1[SID_SRP_HASH_LEN];
	uint8_t m2[SID_SRP_HASH_LEN];
	uint8_t key[SID_SRP_HASH_LEN];
} sid_srp_client_t;

typedef struct sid_srp_server {
	uint8_t b_private[32];
	uint8_t b_public[SID_SRP_N_LEN];
	uint8_t m1[SID_SRP_HASH_LEN];
	uint8_t m2[SID_SRP_HASH_LEN];
	uint8_t key[SID_SRP_HASH_LEN];
	/* Alternative proof/key variants for peers that hash A/B differently. */
	uint8_t alt_m1[3][SID_SRP_HASH_LEN];
	uint8_t alt_m2[3][SID_SRP_HASH_LEN];
	uint8_t alt_key[3][SID_SRP_HASH_LEN];
	int matched_variant;
} sid_srp_server_t;

/* Starts the client side: generates a and A. */
int sid_srp_client_start(sid_srp_client_t *client);

/* Processes the server reply (salt + B) and computes M1, M2 and K. */
int sid_srp_client_process(sid_srp_client_t *client,
                           const char *pin,
                           const uint8_t *salt,
                           size_t salt_len,
                           const uint8_t *b_public,
                           size_t b_public_len);

/* Computes the password verifier v = g^x for pin and salt (minimal bytes). */
int sid_srp_verifier(const char *pin,
                     const uint8_t *salt,
                     size_t salt_len,
                     uint8_t *out,
                     size_t out_size,
                     size_t *out_len);

/* Server side: given verifier v, generates b and a 384-byte B. */
int sid_srp_server_start(sid_srp_server_t *server,
                         const uint8_t *verifier,
                         size_t verifier_len);

/* Server side: processes client A and computes expecting client M1/M2/key. */
int sid_srp_server_process(sid_srp_server_t *server,
                           const uint8_t *verifier,
                           size_t verifier_len,
                           const uint8_t *a_public,
                           size_t a_public_len,
                           const uint8_t *salt,
                           size_t salt_len);

int sid_srp_server_verify_client(sid_srp_server_t *server,
                                 const uint8_t *proof,
                                 size_t proof_len);

#endif /* SIMPLEIDEVICE_SRP6A_H */
