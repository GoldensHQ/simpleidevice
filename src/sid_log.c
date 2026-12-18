/*
 * sid_log.c
 * Minimal diagnostic log sinks for simpleidevice.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static int log_console_level = 0;
static int log_file_level = 0;
static FILE *log_file = NULL;
static sid_log_cb_t log_callback = NULL;
static void *log_user = NULL;

sid_error_t sid_log_configure(int console_level, int file_level, const char *path)
{
	FILE *file = NULL;

	if (path && *path && file_level > 0) {
		file = fopen(path, "a");
		if (!file) {
			return sid_fail(SID_E_IO, "could not open log file %s", path);
		}
		setvbuf(file, NULL, _IOLBF, 0);
	}
	pthread_mutex_lock(&log_lock);
	if (log_file) {
		fclose(log_file);
	}
	log_file = file;
	log_console_level = console_level;
	log_file_level = file ? file_level : 0;
	pthread_mutex_unlock(&log_lock);
	return SID_E_SUCCESS;
}

void sid_log_set_callback(sid_log_cb_t callback, void *user)
{
	pthread_mutex_lock(&log_lock);
	log_callback = callback;
	log_user = user;
	pthread_mutex_unlock(&log_lock);
}

void sid_log_write(int level, const char *format, ...)
{
	char message[2048];
	va_list args;
	time_t now;
	struct tm tm_now;
	int to_console;
	int to_file;
	int to_callback;

	va_start(args, format);
	vsnprintf(message, sizeof(message), format, args);
	va_end(args);

	pthread_mutex_lock(&log_lock);
	to_console = log_console_level > 0 && level <= log_console_level;
	to_file = log_file && log_file_level > 0 && level <= log_file_level;
	to_callback = log_callback != NULL;
	if (to_file) {
		now = time(NULL);
#ifdef _WIN32
		localtime_s(&tm_now, &now);
#else
		localtime_r(&now, &tm_now);
#endif
		fprintf(log_file, "%04d-%02d-%02d %02d:%02d:%02d [%d] %s\n",
		        tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
		        tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
		        level, message);
	}
	if (to_callback) {
		sid_log_cb_t callback = log_callback;
		void *user = log_user;
		pthread_mutex_unlock(&log_lock);
		callback(level, message, user);
		pthread_mutex_lock(&log_lock);
	}
	pthread_mutex_unlock(&log_lock);

	if (to_console) {
		fprintf(stderr, "[simpleidevice] %s\n", message);
	}
}
