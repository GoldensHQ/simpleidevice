/*
 * idevicebackup2.c
 * Command line interface to use the device's backup and restore service
 *
 * Copyright (c) 2010-2022 Nikias Bassen, All Rights Reserved.
 * Copyright (c) 2009-2010 Martin Szulecki, All Rights Reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <getopt.h>
#include <sys/stat.h>

#ifndef _WIN32
#include <unistd.h>
#include <termios.h>
#endif

#include <libimobiledevice/libimobiledevice.h>

#include <simpleidevice/simpleidevice.h>

#define TOOL_NAME "idevicebackup2"

/* The engine is part of the library now; this tool is only the command line
 * front-end that turns argv into sid_backup2_options_t and renders the
 * callbacks.  Everything protocol related lives in src/backup2.c. */

static volatile int cancel_requested = 0;

static void clean_exit(int sig)
{
	(void)sig;
	fprintf(stderr, "Exiting...\n");
	cancel_requested = 1;
}

static void log_cb(int level, const char *message, void *user)
{
	(void)level;
	(void)user;
	fputs(message, stdout);
	fflush(stdout);
}

static void progress_cb(uint64_t done, uint64_t total, void *user)
{
	double progress = 0.0;
	int i;

	(void)user;
	if (total == 0) {
		return;
	}
	progress = ((double)done / (double)total) * 100.0;
	if (progress < 0.0) {
		return;
	}
	if (progress > 100.0) {
		progress = 100.0;
	}

	printf("\r[");
	for (i = 0; i < 50; i++) {
		putchar(i < (int)(progress / 2) ? '=' : ' ');
	}
	printf("] %3.0f%%", progress);
	if (progress >= 100.0) {
		putchar('\n');
	}
	fflush(stdout);
}

#ifdef _WIN32
#define BS_CC '\b'
#include <conio.h>
static int my_getch(void)
{
	return getch();
}
#else
#define BS_CC 0x7f
static int my_getch(void)
{
	struct termios oldt, newt;
	int ch;
	tcgetattr(STDIN_FILENO, &oldt);
	newt = oldt;
	newt.c_lflag &= ~(ICANON | ECHO);
	tcsetattr(STDIN_FILENO, TCSANOW, &newt);
	ch = getchar();
	tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
	return ch;
}
#endif

static void get_hidden_input(char *buf, int maxlen)
{
	int pwlen = 0;
	int c;

	while ((c = my_getch())) {
		if ((c == '\r') || (c == '\n')) {
			break;
		}
		if (c == EOF) {
			break;
		}
		if (c >= 0x20 && c < 0x7f) {
			if (pwlen < maxlen - 1) {
				buf[pwlen++] = (char)c;
			}
			fputc('*', stderr);
		} else if (c == BS_CC) {
			if (pwlen > 0) {
				fputs("\b \b", stderr);
				pwlen--;
			}
		}
	}
	buf[pwlen] = 0;
}

static char *ask_for_password(const char *msg, int type_again)
{
	char pwbuf[256];

	fprintf(stderr, "%s: ", msg);
	fflush(stderr);
	get_hidden_input(pwbuf, 256);
	fputc('\n', stderr);

	if (type_again) {
		char pwrep[256];

		fprintf(stderr, "%s (repeat): ", msg);
		fflush(stderr);
		get_hidden_input(pwrep, 256);
		fputc('\n', stderr);

		if (strcmp(pwbuf, pwrep) != 0) {
			printf("ERROR: passwords don't match\n");
			return NULL;
		}
	}
	return strdup(pwbuf);
}

static void print_usage(int argc, char **argv, int is_error)
{
	char *name = strrchr(argv[0], '/');
	fprintf(is_error ? stderr : stdout, "Usage: %s [OPTIONS] CMD [CMDOPTIONS] DIRECTORY\n", (name ? name + 1 : argv[0]));
	fprintf(is_error ? stderr : stdout,
		"\n"
		"Create or restore backup in/from the specified directory.\n"
		"\n"
		"CMD:\n"
		"  backup        create backup for the device\n"
		"    --full              force full backup from device.\n"
		"  restore       restore last backup to the device\n"
		"    --system            restore system files, too.\n"
		"    --no-reboot         do NOT reboot the device when done (default: yes).\n"
		"    --copy              create a copy of backup folder before restoring.\n"
		"    --settings          restore device settings from the backup.\n"
		"    --remove            remove items which are not being restored\n"
		"    --skip-apps         do not trigger re-installation of apps after restore\n"
		"    --password PWD      supply the password for the encrypted source backup\n"
		"  info          show details about last completed backup of device\n"
		"  list          list files of last completed backup in CSV format\n"
		"  unback        unpack a completed backup in DIRECTORY/_unback_/\n"
		"  encryption on|off [PWD]       enable or disable backup encryption\n"
		"  changepw OLD NEW     change backup password on target device\n"
		"  cloud on|off          enable or disable cloud use (requires iCloud account)\n"
		"\n"
		"NOTE: Passwords will be requested in interactive mode (-i) if omitted, or can\n"
		"be passed via environment variable BACKUP_PASSWORD/BACKUP_PASSWORD_NEW.\n"
		"See man page for further details.\n"
		"\n"
		"OPTIONS:\n"
		"  -u, --udid UDID       target specific device by UDID\n"
		"  -s, --source UDID     use backup data from device specified by UDID\n"
		"  -n, --network         connect to network device\n"
		"  -i, --interactive     request passwords interactively\n"
		"  -d, --debug           enable communication debugging\n"
		"  -h, --help            prints usage information\n"
		"  -v, --version         prints version information\n"
		"\n"
		"Homepage:    <" PACKAGE_URL ">\n"
		"Bug Reports: <" PACKAGE_BUGREPORT ">\n"
	);
}

int main(int argc, char *argv[])
{
	int c = 0;
	int interactive_mode = 0;
	int use_network = 0;
	char *udid = NULL;
	char *source_udid = NULL;
	char *backup_directory = NULL;
	char *backup_password = NULL;
	char *newpw = NULL;
	struct stat st;
	sid_backup2_options_t options;
	sid_error_t result;
	int rc = 0;

#define OPT_SYSTEM 1
#define OPT_REBOOT 2
#define OPT_NO_REBOOT 3
#define OPT_COPY 4
#define OPT_SETTINGS 5
#define OPT_REMOVE 6
#define OPT_SKIP_APPS 7
#define OPT_PASSWORD 8
#define OPT_FULL 9

	const struct option longopts[] = {
		{ "debug", no_argument, NULL, 'd' },
		{ "help", no_argument, NULL, 'h' },
		{ "udid", required_argument, NULL, 'u' },
		{ "source", required_argument, NULL, 's' },
		{ "interactive", no_argument, NULL, 'i' },
		{ "network", no_argument, NULL, 'n' },
		{ "version", no_argument, NULL, 'v' },
		/* command options */
		{ "system", no_argument, NULL, OPT_SYSTEM },
		{ "reboot", no_argument, NULL, OPT_REBOOT },
		{ "no-reboot", no_argument, NULL, OPT_NO_REBOOT },
		{ "copy", no_argument, NULL, OPT_COPY },
		{ "settings", no_argument, NULL, OPT_SETTINGS },
		{ "remove", no_argument, NULL, OPT_REMOVE },
		{ "skip-apps", no_argument, NULL, OPT_SKIP_APPS },
		{ "password", required_argument, NULL, OPT_PASSWORD },
		{ "full", no_argument, NULL, OPT_FULL },
		{ NULL, 0, NULL, 0 }
	};

	/* we need to exit cleanly on running backups and restores or we cause havoc */
	signal(SIGINT, clean_exit);
	signal(SIGTERM, clean_exit);
#ifndef _WIN32
	signal(SIGQUIT, clean_exit);
	signal(SIGPIPE, SIG_IGN);
#endif

	memset(&options, 0, sizeof(options));
	options.connection = SID_CONNECTION_USB;
	options.log = log_cb;
	options.progress = progress_cb;
	options.cancel = &cancel_requested;
	options.no_reboot = 0;
	options.command = SID_BACKUP2_BACKUP;

	while ((c = getopt_long(argc, argv, "dhu:s:inv", longopts, NULL)) != -1) {
		switch (c) {
		case 'd':
			idevice_set_debug_level(1);
			options.verbose = 1;
			break;
		case 'u':
			if (!*optarg) {
				fprintf(stderr, "ERROR: UDID argument must not be empty!\n");
				print_usage(argc, argv, 1);
				return 2;
			}
			udid = optarg;
			break;
		case 's':
			if (!*optarg) {
				fprintf(stderr, "ERROR: SOURCE argument must not be empty!\n");
				print_usage(argc, argv, 1);
				return 2;
			}
			source_udid = optarg;
			break;
		case 'i':
			interactive_mode = 1;
			break;
		case 'n':
			use_network = 1;
			break;
		case 'h':
			print_usage(argc, argv, 0);
			return 0;
		case 'v':
			printf("%s %s\n", TOOL_NAME, PACKAGE_VERSION);
			return 0;
		case OPT_SYSTEM:
			options.restore_system_files = 1;
			break;
		case OPT_REBOOT:
			options.no_reboot = 0;
			break;
		case OPT_NO_REBOOT:
			options.no_reboot = 1;
			break;
		case OPT_COPY:
			options.copy_backup = 1;
			break;
		case OPT_SETTINGS:
			options.restore_settings = 1;
			break;
		case OPT_REMOVE:
			options.remove_items = 1;
			break;
		case OPT_SKIP_APPS:
			options.skip_apps = 1;
			break;
		case OPT_PASSWORD:
			backup_password = optarg;
			break;
		case OPT_FULL:
			options.force_full = 1;
			break;
		default:
			print_usage(argc, argv, 1);
			return 2;
		}
	}
	argc -= optind;
	argv += optind;

	if (!argv[0]) {
		fprintf(stderr, "ERROR: No command specified.\n");
		print_usage(argc + optind, argv - optind, 1);
		return 2;
	}

	if (!strcmp(argv[0], "backup")) {
		options.command = SID_BACKUP2_BACKUP;
	} else if (!strcmp(argv[0], "restore")) {
		options.command = SID_BACKUP2_RESTORE;
	} else if (!strcmp(argv[0], "info")) {
		options.command = SID_BACKUP2_INFO;
		options.verbose = 0;
	} else if (!strcmp(argv[0], "list")) {
		options.command = SID_BACKUP2_LIST;
		options.verbose = 0;
	} else if (!strcmp(argv[0], "unback")) {
		options.command = SID_BACKUP2_UNBACK;
	} else if (!strcmp(argv[0], "cloud")) {
		if (!argv[1]) {
			fprintf(stderr, "ERROR: No argument given for cloud command; requires either 'on' or 'off'.\n");
			print_usage(argc + optind, argv - optind, 1);
			return 2;
		}
		if (!strcmp(argv[1], "on")) {
			options.command = SID_BACKUP2_CLOUD_ENABLE;
		} else if (!strcmp(argv[1], "off")) {
			options.command = SID_BACKUP2_CLOUD_DISABLE;
		} else {
			fprintf(stderr, "ERROR: Invalid argument '%s' for cloud command; must be either 'on' or 'off'.\n", argv[1]);
			print_usage(argc + optind, argv - optind, 1);
			return 2;
		}
		argc--;
		argv++;
	} else if (!strcmp(argv[0], "encryption")) {
		if (!argv[1]) {
			fprintf(stderr, "ERROR: No argument given for encryption command; requires either 'on' or 'off'.\n");
			print_usage(argc + optind, argv - optind, 1);
			return 2;
		}
		if (!strcmp(argv[1], "on")) {
			options.command = SID_BACKUP2_ENCRYPTION_ENABLE;
		} else if (!strcmp(argv[1], "off")) {
			options.command = SID_BACKUP2_ENCRYPTION_DISABLE;
		} else {
			fprintf(stderr, "ERROR: Invalid argument '%s' for encryption command; must be either 'on' or 'off'.\n", argv[1]);
			print_usage(argc + optind, argv - optind, 1);
			return 2;
		}
		/* an optional password may follow the on/off argument */
		argc--;
		argv++;
		if (argv[1]) {
			if (options.command == SID_BACKUP2_ENCRYPTION_ENABLE) {
				newpw = argv[1];
			} else {
				backup_password = argv[1];
			}
			argc--;
			argv++;
		}
	} else if (!strcmp(argv[0], "changepw")) {
		options.command = SID_BACKUP2_CHANGE_PASSWORD;
	} else {
		fprintf(stderr, "ERROR: Unsupported command '%s'.\n", argv[0]);
		print_usage(argc + optind, argv - optind, 1);
		return 2;
	}

	argc--;
	argv++;
	if (argv[0]) {
		backup_directory = argv[0];
	}

	if (options.command == SID_BACKUP2_CHANGE_PASSWORD) {
		/* old and new password are positional for changepw */
		if (backup_directory) {
			backup_password = backup_directory;
			backup_directory = NULL;
			if (argv[1]) {
				newpw = argv[1];
			}
		}
	} else if (options.command == SID_BACKUP2_CLOUD_ENABLE
	           || options.command == SID_BACKUP2_CLOUD_DISABLE
	           || options.command == SID_BACKUP2_ENCRYPTION_ENABLE
	           || options.command == SID_BACKUP2_ENCRYPTION_DISABLE) {
		backup_directory = NULL;
	} else {
		if (!backup_directory) {
			fprintf(stderr, "ERROR: No target backup directory specified.\n");
			print_usage(argc + optind, argv - optind, 1);
			return 2;
		}
		if (stat(backup_directory, &st) != 0) {
			fprintf(stderr, "ERROR: Backup directory \"%s\" does not exist!\n", backup_directory);
			return 1;
		}
	}

	if (use_network) {
		options.connection = SID_CONNECTION_NETWORK;
	}

	/* Passwords: positional first, then environment, then interactive. */
	if (options.command == SID_BACKUP2_RESTORE
	    || options.command == SID_BACKUP2_ENCRYPTION_DISABLE) {
		if (!backup_password) {
			backup_password = getenv("BACKUP_PASSWORD");
		}
		if (!backup_password && interactive_mode) {
			backup_password = ask_for_password("Enter backup password", 0);
			if (!backup_password) {
				return 2;
			}
		}
	}
	if (options.command == SID_BACKUP2_ENCRYPTION_ENABLE) {
		if (!newpw) {
			newpw = getenv("BACKUP_PASSWORD_NEW");
		}
		if (!newpw && interactive_mode) {
			newpw = ask_for_password("Enter new backup password", 1);
			if (!newpw) {
				return 2;
			}
		}
	}
	if (options.command == SID_BACKUP2_CHANGE_PASSWORD) {
		if (!backup_password) {
			backup_password = getenv("BACKUP_PASSWORD");
		}
		if (!newpw) {
			newpw = getenv("BACKUP_PASSWORD_NEW");
		}
		if (!backup_password && interactive_mode) {
			backup_password = ask_for_password("Enter old backup password", 0);
			if (!backup_password) {
				return 2;
			}
		}
		if (!newpw && interactive_mode) {
			newpw = ask_for_password("Enter new backup password", 1);
			if (!newpw) {
				return 2;
			}
		}
	}

	options.udid = udid;
	options.source_udid = source_udid;
	options.backup_directory = backup_directory;
	options.password = backup_password;
	options.new_password = newpw;

	result = sid_backup2_run(&options);
	if (result != SID_E_SUCCESS) {
		fprintf(stderr, "ERROR: %s\n", sid_last_error() ? sid_last_error() : sid_strerror(result));
		rc = (result == SID_E_CANCELLED) ? 130 : 1;
	}

	return rc;
}
