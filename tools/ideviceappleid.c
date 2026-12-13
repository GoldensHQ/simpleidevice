/*
 * ideviceappleid - Apple ID sign-in for the sideloading flow.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 *
 * Lists the anisette servers published by SideStore, or signs in with an
 * Apple ID and prints the App Store token a sideloader needs to request a
 * free development certificate.  The password is read from a prompt or
 * stdin and is never written to disk.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <plist/plist.h>

#include <simpleidevice/apple_id.h>
#include <simpleidevice/keyring.h>

#define SID_KEYRING_SERVICE "simpleidevice.appleid"

static void usage(const char *name)
{
	printf("Usage: %s [OPTIONS]\n"
	       "  --list-servers              print the SideStore anisette server list\n"
	       "  --check-anisette            fetch client info and machine headers\n"
	       "  --apple-id ID               Apple ID to sign in with\n"
	       "  --password PASSWORD         password (visible in the process list!)\n"
	       "  --password-stdin            read the password from stdin\n"
	       "  --keyring                   read the password from the system keyring\n"
	       "  --save-password             store the password in the system keyring\n"
	       "  --forget                    delete the stored password and exit\n"
	       "  --app APP                   request an app token (default: none)\n"
	       "  --state PATH                anisette provisioning state file\n"
	       "  --help                      show this help\n", name);
}

static void check_anisette(const char *state_path)
{
	sid_anisette_t *anisette = NULL;
	sid_error_t err = sid_anisette_new(&anisette);
	char *info = NULL;
	char *agent = NULL;
	plist_t headers = NULL;

	if (err == SID_E_SUCCESS && state_path)
		err = sid_anisette_set_state_path(anisette, state_path);
	if (err == SID_E_SUCCESS)
		err = sid_anisette_get_client_info(anisette, &info, &agent);
	if (err == SID_E_SUCCESS) {
		printf("CLIENT_INFO %s\n", info);
		printf("USER_AGENT %s\n", agent);
		err = sid_anisette_get_headers(anisette, &headers);
	}
	if (err == SID_E_SUCCESS) {
		printf("ANISETTE OK\n");
		plist_dict_iter iter = NULL;
		plist_dict_new_iter(headers, &iter);
		if (iter) {
			char *key = NULL;
			plist_t value = NULL;
			do {
				plist_dict_next_item(headers, iter, &key, &value);
				if (key) printf("  %s: <redacted>\n", key);
				free(key);
			} while (value);
			free(iter);
		}
	} else {
		fprintf(stderr, "ERROR: %s: %s\n", sid_strerror(err), sid_last_error());
	}
	if (headers) plist_free(headers);
	sid_anisette_free_string(info);
	sid_anisette_free_string(agent);
	sid_anisette_free(anisette);
}

static void print_servers(void)
{
	sid_anisette_server_t *servers = NULL;
	size_t count = 0;
	sid_error_t err = sid_anisette_fetch_servers(&servers, &count);
	if (err != SID_E_SUCCESS) {
		fprintf(stderr, "ERROR: %s: %s\n", sid_strerror(err), sid_last_error());
		return;
	}
	for (size_t i = 0; i < count; i++) {
		printf("%zu\t%s\t%s\tkind=%d\n", i + 1, servers[i].name,
		       servers[i].address, servers[i].kind);
	}
	sid_anisette_servers_free(servers, count);
}

static char *read_line(void)
{
	char buffer[512] = {0};
	if (!fgets(buffer, sizeof(buffer), stdin)) return NULL;
	size_t length = strlen(buffer);
	while (length && (buffer[length - 1] == '\n' || buffer[length - 1] == '\r'))
		buffer[--length] = '\0';
	return strdup(buffer);
}

static sid_error_t two_factor(const sid_two_factor_request_t *request,
                              char *answer, size_t answer_len, void *user)
{
	(void)user;
	const char *kind = request->kind == SID_2FA_DEVICE ? "trusted device" : "SMS";
	printf("Two-factor authentication (%s) is required.\n", kind);
	if (request->details) {
		plist_t message = plist_dict_get_item(request->details, "message");
		if (message) {
			char *text = NULL;
			plist_get_string_val(message, &text);
			if (text && *text) printf("  %s\n", text);
			free(text);
		}
		plist_t numbers = plist_dict_get_item(request->details, "trusted_numbers");
		if (numbers) {
			uint32_t n = plist_array_get_size(numbers);
			for (uint32_t i = 0; i < n; i++) {
				plist_t item = plist_array_get_item(numbers, i);
				plist_t id_node = plist_dict_get_item(item, "id");
				plist_t number_node = plist_dict_get_item(item, "number");
				uint64_t id = 0;
				char *number = NULL;
				if (id_node) plist_get_uint_val(id_node, &id);
				if (number_node) plist_get_string_val(number_node, &number);
				printf("  %llu: %s\n", (unsigned long long)id,
				       number ? number : "?");
				free(number);
			}
		}
	}
	printf("Enter a code, 'd' (send to devices), 'p<id>' (send SMS), "
	       "'r' (resend) or 'q' (abort): ");
	fflush(stdout);
	char *line = read_line();
	if (!line) {
		snprintf(answer, answer_len, "q");
		return SID_E_SUCCESS;
	}
	snprintf(answer, answer_len, "%s", line);
	free(line);
	return SID_E_SUCCESS;
}

int main(int argc, char **argv)
{
	const char *apple_id = NULL;
	const char *password = NULL;
	const char *app = NULL;
	const char *state_path = NULL;
	int password_stdin = 0;
	int use_keyring = 0;
	int save_password = 0;
	int forget = 0;
	int list_servers = 0;
	int check = 0;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--help")) { usage(argv[0]); return 0; }
		else if (!strcmp(argv[i], "--list-servers")) list_servers = 1;
		else if (!strcmp(argv[i], "--check-anisette")) check = 1;
		else if (!strcmp(argv[i], "--password-stdin")) password_stdin = 1;
		else if (!strcmp(argv[i], "--keyring")) use_keyring = 1;
		else if (!strcmp(argv[i], "--save-password")) save_password = 1;
		else if (!strcmp(argv[i], "--forget")) forget = 1;
		else if (!strcmp(argv[i], "--apple-id") && i + 1 < argc) apple_id = argv[++i];
		else if (!strcmp(argv[i], "--password") && i + 1 < argc) password = argv[++i];
		else if (!strcmp(argv[i], "--app") && i + 1 < argc) app = argv[++i];
		else if (!strcmp(argv[i], "--state") && i + 1 < argc) state_path = argv[++i];
		else {
			fprintf(stderr, "ERROR: unknown option: %s\n", argv[i]);
			usage(argv[0]);
			return 2;
		}
	}

	if (list_servers) {
		print_servers();
		return 0;
	}
	if (check) {
		check_anisette(state_path);
		return 0;
	}
	if (!apple_id) {
		fprintf(stderr, "ERROR: --apple-id is required.\n");
		usage(argv[0]);
		return 2;
	}

	sid_error_t err;
	if (forget) {
		if (!sid_keyring_available()) {
			fprintf(stderr, "ERROR: no system keyring backend in this build.\n");
			return 1;
		}
		err = sid_keyring_delete(SID_KEYRING_SERVICE, apple_id);
		if (err != SID_E_SUCCESS) {
			fprintf(stderr, "ERROR: %s: %s\n", sid_strerror(err), sid_last_error());
			return 1;
		}
		printf("PASSWORD_FORGOTTEN %s\n", apple_id);
		return 0;
	}

	if (!password && !password_stdin && !use_keyring) {
		fprintf(stderr, "ERROR: a password (or --keyring) is required.\n");
		usage(argv[0]);
		return 2;
	}

	char *secret = NULL;
	char *keyring_password = NULL;
	if (use_keyring) {
		if (!sid_keyring_available()) {
			fprintf(stderr, "ERROR: no system keyring backend in this build.\n");
			return 1;
		}
		err = sid_keyring_get(SID_KEYRING_SERVICE, apple_id, &keyring_password);
		if (err != SID_E_SUCCESS) {
			fprintf(stderr, "ERROR: %s: %s\n", sid_strerror(err), sid_last_error());
			return 1;
		}
		password = keyring_password;
	} else if (password_stdin) {
		printf("Apple ID password: ");
		fflush(stdout);
		secret = read_line();
		if (!secret) {
			fprintf(stderr, "ERROR: could not read the password.\n");
			return 1;
		}
		password = secret;
	}

	sid_anisette_t *anisette = NULL;
	sid_apple_id_t *account = NULL;
	char *token = NULL;
	int result = 0;

	if ((err = sid_anisette_new(&anisette)) != SID_E_SUCCESS) goto fail;
	if (state_path && (err = sid_anisette_set_state_path(anisette, state_path)) != SID_E_SUCCESS)
		goto fail;
	if ((err = sid_apple_id_new(&account, apple_id, anisette, two_factor, NULL)) != SID_E_SUCCESS)
		goto fail;

	printf("Signing in...\n");
	fflush(stdout);
	if ((err = sid_apple_id_login(account, password)) != SID_E_SUCCESS) goto fail;
	printf("Signed in.\n");

	if (save_password) {
		if (!sid_keyring_available()) {
			fprintf(stderr, "ERROR: no system keyring backend in this build.\n");
			result = 1;
			goto cleanup;
		}
		err = sid_keyring_set(SID_KEYRING_SERVICE, apple_id, password);
		if (err != SID_E_SUCCESS) goto fail;
		printf("PASSWORD_SAVED %s\n", apple_id);
	}

	if (app) {
		if ((err = sid_apple_id_get_app_token(account, app, &token)) != SID_E_SUCCESS)
			goto fail;
		printf("APP_TOKEN %s\n", token);
	}

	goto cleanup;

fail:
	fprintf(stderr, "ERROR: %s: %s\n", sid_strerror(err), sid_last_error());
	result = 1;

cleanup:
	sid_apple_id_free_string(token);
	sid_apple_id_free(account);
	sid_anisette_free(anisette);
	if (secret) {
		memset(secret, 0, strlen(secret));
		free(secret);
	}
	if (keyring_password) {
		memset(keyring_password, 0, strlen(keyring_password));
		sid_keyring_free_string(keyring_password);
	}
	return result;
}
