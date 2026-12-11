/*
 * sid_features.c - small demo that checks the simpleidevice features.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 *
 * Build (from the project root):
 *   clang -o build/sid_features examples/sid_features.c \
 *       -I include -I /opt/local/include \
 *       -L build/src/.libs -limobiledevice-1.0 \
 *       -L /opt/local/lib -lplist-2.0
 *
 * Run:
 *   DYLD_LIBRARY_PATH=build/src/.libs:/opt/local/lib build/sid_features list
 *   DYLD_LIBRARY_PATH=build/src/.libs:/opt/local/lib build/sid_features info
 *   DYLD_LIBRARY_PATH=build/src/.libs:/opt/local/lib build/sid_features afc
 *   DYLD_LIBRARY_PATH=build/src/.libs:/opt/local/lib build/sid_features screenshot /tmp/shot.png
 *   DYLD_LIBRARY_PATH=build/src/.libs:/opt/local/lib build/sid_features syslog 5
 *   DYLD_LIBRARY_PATH=build/src/.libs:/opt/local/lib build/sid_features teams you@example.com
 *   DYLD_LIBRARY_PATH=build/src/.libs:/opt/local/lib build/sid_features register you@example.com TEAM_ID UDID
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <simpleidevice/simpleidevice.h>

static int fail(const char *what, sid_error_t error)
{
	fprintf(stderr, "FAIL %s: %s", what, sid_strerror(error));
	if (sid_last_error()[0] != '\0') {
		fprintf(stderr, " (%s)", sid_last_error());
	}
	fprintf(stderr, "\n");
	return 1;
}

static void print_dict_string(plist_t dict, const char *key)
{
	plist_t node = plist_dict_get_item(dict, key);
	char *value = NULL;
	if (node && plist_get_node_type(node) == PLIST_STRING) {
		plist_get_string_val(node, &value);
		printf("%-16s %s\n", key, value ? value : "");
		free(value);
	}
}

static int cmd_list(void)
{
	sid_device_list_t *list = NULL;
	size_t count = 0;
	size_t i;
	sid_error_t error = sid_device_list_new(&list);
	if (error != SID_E_SUCCESS) {
		return fail("device list", error);
	}
	count = sid_device_list_count(list);
	printf("%zu device(s) found\n", count);
	for (i = 0; i < count; i++) {
		const char *udid = NULL;
		sid_connection_t connection = SID_CONNECTION_ANY;
		if (sid_device_list_get(list, i, &udid, &connection) == SID_E_SUCCESS) {
			printf("%s (%s)\n", udid,
			       connection == SID_CONNECTION_USB ? "USB" : "network");
		}
	}
	sid_device_list_free(list);
	return 0;
}

static int cmd_info(void)
{
	sid_device_t *device = NULL;
	plist_t info = NULL;
	int paired = 0;
	sid_error_t error;

	error = sid_device_new(&device, NULL, SID_CONNECTION_ANY);
	if (error != SID_E_SUCCESS) {
		return fail("open device", error);
	}

	error = sid_device_get_info(device, &info);
	if (error != SID_E_SUCCESS) {
		sid_device_free(device);
		return fail("device info", error);
	}

	printf("UDID: %s\n", sid_device_udid(device));
	if (sid_device_is_paired(device, &paired) == SID_E_SUCCESS) {
		printf("Paired: %s\n", paired ? "yes" : "no");
	}
	print_dict_string(info, "DeviceName");
	print_dict_string(info, "ProductType");
	print_dict_string(info, "ProductVersion");
	print_dict_string(info, "BuildVersion");
	print_dict_string(info, "SerialNumber");
	plist_free(info);
	sid_device_free(device);
	return 0;
}

static int cmd_afc(void)
{
	sid_device_t *device = NULL;
	sid_afc_t *afc = NULL;
	char **entries = NULL;
	size_t i;
	sid_error_t error;

	error = sid_device_new(&device, NULL, SID_CONNECTION_ANY);
	if (error != SID_E_SUCCESS) {
		return fail("open device", error);
	}
	error = sid_afc_new(device, &afc);
	if (error != SID_E_SUCCESS) {
		sid_device_free(device);
		return fail("open AFC", error);
	}
	error = sid_afc_listdir(afc, "/", &entries);
	if (error != SID_E_SUCCESS) {
		sid_afc_free(afc);
		sid_device_free(device);
		return fail("list /", error);
	}
	for (i = 0; entries[i]; i++) {
		printf("%s\n", entries[i]);
	}
	sid_free_string_list(entries);
	sid_afc_free(afc);
	sid_device_free(device);
	return 0;
}

static int cmd_screenshot(const char *path)
{
	sid_device_t *device = NULL;
	sid_screenshot_t *shot = NULL;
	sid_error_t error;

	error = sid_device_new(&device, NULL, SID_CONNECTION_ANY);
	if (error != SID_E_SUCCESS) {
		return fail("open device", error);
	}
	error = sid_screenshot_new(device, &shot);
	if (error == SID_E_SUCCESS) {
		error = sid_screenshot_save(shot, path);
	}
	if (error == SID_E_SUCCESS) {
		printf("Saved %s\n", path);
	}
	sid_screenshot_free(shot);
	sid_device_free(device);
	if (error != SID_E_SUCCESS) {
		return fail("screenshot", error);
	}
	return 0;
}

static int cmd_syslog(unsigned int seconds)
{
	sid_device_t *device = NULL;
	sid_syslog_t *syslog = NULL;
	char buffer[4096];
	time_t deadline = time(NULL) + seconds;
	sid_error_t error;

	error = sid_device_new(&device, NULL, SID_CONNECTION_ANY);
	if (error != SID_E_SUCCESS) {
		return fail("open device", error);
	}
	error = sid_syslog_new(device, &syslog);
	if (error != SID_E_SUCCESS) {
		sid_device_free(device);
		return fail("open syslog", error);
	}

	printf("Capturing for %u second(s)...\n", seconds);
	while (time(NULL) < deadline) {
		uint32_t received = 0;
		error = sid_syslog_receive(syslog, buffer, sizeof(buffer) - 1,
		                           &received, 500);
		if (error == SID_E_SUCCESS && received > 0) {
			buffer[received] = '\0';
			fputs(buffer, stdout);
			fflush(stdout);
		} else if (error != SID_E_SUCCESS && error != SID_E_TIMEOUT) {
			break;
		}
	}
	sid_syslog_free(syslog);
	sid_device_free(device);
	return error == SID_E_SUCCESS || error == SID_E_TIMEOUT ? 0 : fail("syslog", error);
}

static sid_error_t two_factor(const sid_two_factor_request_t *request,
                              char *answer, size_t answer_len, void *user)
{
	(void)user;
	if (request->kind == SID_2FA_DEVICE) {
		printf("Apple sent a code to your trusted devices.\n");
	} else {
		printf("Apple sent a code by SMS.\n");
	}
	printf("Enter the 2FA code: ");
	fflush(stdout);
	if (!fgets(answer, (int)answer_len, stdin)) {
		return SID_E_CANCELLED;
	}
	answer[strcspn(answer, "\r\n")] = '\0';
	return SID_E_SUCCESS;
}

static sid_apple_id_t *login(const char *email, sid_anisette_t **anisette_out)
{
	sid_anisette_t *anisette = NULL;
	sid_apple_id_t *account = NULL;
	char *password;
	sid_error_t error;

	printf("Creating anisette provider...\n");
	fflush(stdout);
	error = sid_anisette_new(&anisette);
	if (error != SID_E_SUCCESS) {
		fail("anisette", error);
		return NULL;
	}
	error = sid_apple_id_new(&account, email, anisette, two_factor, NULL);
	if (error != SID_E_SUCCESS) {
		fail("Apple ID", error);
		sid_anisette_free(anisette);
		return NULL;
	}

	/* SID_PASSWORD lets scripts and quick checks skip the prompt. */
	password = getenv("SID_PASSWORD");
	int from_env = password != NULL;
	if (!password) {
		password = getpass("Apple ID password: ");
	}
	printf("Signing in (anisette and gsa.apple.com can take a minute)...\n");
	fflush(stdout);
	error = sid_apple_id_login(account, password ? password : "");
	if (password && !from_env) {
		memset(password, 0, strlen(password));
	}
	if (error != SID_E_SUCCESS) {
		fail("sign-in", error);
		sid_apple_id_free(account);
		sid_anisette_free(anisette);
		return NULL;
	}
	printf("Signed in as %s\n", email);
	*anisette_out = anisette;
	return account;
}

static int cmd_teams(const char *email)
{
	sid_anisette_t *anisette = NULL;
	sid_apple_id_t *account = login(email, &anisette);
	sid_developer_t *developer = NULL;
	plist_t teams = NULL;
	uint32_t i;
	sid_error_t error;

	if (!account) {
		return 1;
	}
	error = sid_developer_new_from_apple_id(&developer, account);
	if (error == SID_E_SUCCESS) {
		error = sid_developer_list_teams(developer, &teams);
	}
	if (error != SID_E_SUCCESS) {
		fail("list teams", error);
		sid_developer_free(developer);
		sid_apple_id_free(account);
		sid_anisette_free(anisette);
		return 1;
	}

	for (i = 0; i < plist_array_get_size(teams); i++) {
		plist_t team = plist_array_get_item(teams, i);
		print_dict_string(team, "teamId");
		print_dict_string(team, "name");
		print_dict_string(team, "type");
		printf("\n");
	}

	plist_free(teams);
	sid_developer_free(developer);
	sid_apple_id_free(account);
	sid_anisette_free(anisette);
	return 0;
}

static int cmd_register(const char *email, const char *team_id, const char *udid)
{
	sid_anisette_t *anisette = NULL;
	sid_apple_id_t *account = login(email, &anisette);
	sid_developer_t *developer = NULL;
	sid_error_t error;

	if (!account) {
		return 1;
	}
	error = sid_developer_new_from_apple_id(&developer, account);
	if (error == SID_E_SUCCESS) {
		error = sid_developer_register_device(developer, team_id, udid,
		                                      "iPhone", "ios");
	}
	if (error != SID_E_SUCCESS) {
		fail("register device", error);
		sid_developer_free(developer);
		sid_apple_id_free(account);
		sid_anisette_free(anisette);
		return 1;
	}

	printf("Registered %s with team %s\n", udid, team_id);
	sid_developer_free(developer);
	sid_apple_id_free(account);
	sid_anisette_free(anisette);
	return 0;
}

static void usage(const char *name)
{
	printf("Usage: %s COMMAND [ARGS]\n\n", name);
	printf("Commands:\n");
	printf("  list                         list connected devices\n");
	printf("  info                         read device information\n");
	printf("  afc                          list the AFC root directory\n");
	printf("  screenshot [PATH]            save a screenshot (default /tmp/shot.png)\n");
	printf("  syslog [SECONDS]             print the syslog (default 5 seconds)\n");
	printf("  teams EMAIL                  sign in and list developer teams\n");
	printf("  register EMAIL TEAM UDID     sign in and register a device\n");
	printf("\nSet SID_PASSWORD to skip the password prompt.\n");
}

int main(int argc, char **argv)
{
	const char *command;

	if (argc < 2) {
		usage(argv[0]);
		return 2;
	}
	command = argv[1];

	if (!strcmp(command, "list")) {
		return cmd_list();
	}
	if (!strcmp(command, "info")) {
		return cmd_info();
	}
	if (!strcmp(command, "afc")) {
		return cmd_afc();
	}
	if (!strcmp(command, "screenshot")) {
		return cmd_screenshot(argc > 2 ? argv[2] : "/tmp/shot.png");
	}
	if (!strcmp(command, "syslog")) {
		unsigned int seconds = argc > 2 ? (unsigned int)atoi(argv[2]) : 5;
		return cmd_syslog(seconds);
	}
	if (!strcmp(command, "teams")) {
		if (argc < 3) {
			usage(argv[0]);
			return 2;
		}
		return cmd_teams(argv[2]);
	}
	if (!strcmp(command, "register")) {
		if (argc < 5) {
			usage(argv[0]);
			return 2;
		}
		return cmd_register(argv[2], argv[3], argv[4]);
	}

	usage(argv[0]);
	return 2;
}
