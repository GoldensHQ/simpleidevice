AM_CPPFLAGS = \
	-I$(top_srcdir)/include \
	-I$(top_srcdir)/3rd_party/libsrp6a-sha512 \
	-I$(top_srcdir)/3rd_party/ed25519 \
	-I$(top_srcdir)/3rd_party/zsign/src \
	-I$(top_srcdir)/3rd_party/zsign/src/common \
	-I$(top_srcdir)/3rd_party/zsign/src/third-party/zlib \
	-I$(top_srcdir) \
	$(ssl_lib_CFLAGS) \
	$(libplist_CFLAGS) \
	$(libusbmuxd_CFLAGS) \
	$(libcurl_CFLAGS) \
	$(libsecret_CFLAGS) \
	$(limd_glue_CFLAGS)

AM_CFLAGS = \
	$(GLOBAL_CFLAGS) \
	$(ssl_lib_CFLAGS) \
	$(LFS_CFLAGS) \
	$(PTHREAD_CFLAGS) \
	$(libusbmuxd_CFLAGS) \
	$(libplist_CFLAGS) \
	$(libcurl_CFLAGS) \
	$(limd_glue_CFLAGS)

AM_LDFLAGS = \
	$(ssl_lib_LIBS) \
	$(PTHREAD_LIBS) \
	$(libusbmuxd_LIBS) \
	$(libplist_LIBS) \
	$(libcurl_LIBS) \
	$(limd_glue_LIBS)

lib_LTLIBRARIES = libsimpleidevice-1.0.la
libsimpleidevice_1_0_la_LIBADD = $(top_builddir)/common/libinternalcommon.la $(top_builddir)/3rd_party/libzsign.la
if HAVE_WIRELESS_PAIRING
libsimpleidevice_1_0_la_LIBADD += $(top_builddir)/3rd_party/ed25519/libed25519.la $(top_builddir)/3rd_party/libsrp6a-sha512/libsrp6a-sha512.la
endif
if HAVE_KEYRING_LIBSECRET
libsimpleidevice_1_0_la_LIBADD += $(libsecret_LIBS)
endif
if HAVE_KEYRING
if WIN32
libsimpleidevice_1_0_la_LIBADD += -ladvapi32
endif
endif
libsimpleidevice_1_0_la_LDFLAGS = $(AM_LDFLAGS) -version-info $(LIBIMOBILEDEVICE_SO_VERSION) -no-undefined
if DARWIN
libsimpleidevice_1_0_la_LDFLAGS += -framework CoreFoundation -framework SystemConfiguration
endif
if HAVE_KEYRING
if DARWIN
libsimpleidevice_1_0_la_LDFLAGS += -framework Security
endif
endif
libsimpleidevice_1_0_la_SOURCES = \
	idevice.c idevice.h \
	service.c service.h \
	property_list_service.c property_list_service.h \
	device_link_service.c device_link_service.h \
	lockdown.c lockdown.h \
	lockdown-cu.c \
	crypto-common.c crypto-common.h \
	afc.c afc.h \
	file_relay.c file_relay.h \
	notification_proxy.c notification_proxy.h \
	installation_proxy.c installation_proxy.h \
	sbservices.c sbservices.h \
	mobile_image_mounter.c mobile_image_mounter.h \
	screenshotr.c screenshotr.h \
	mobilesync.c mobilesync.h \
	mobilebackup.c mobilebackup.h \
	house_arrest.c house_arrest.h \
	mobilebackup2.c mobilebackup2.h \
	misagent.c misagent.h \
	restore.c restore.h \
	diagnostics_relay.c diagnostics_relay.h \
	heartbeat.c heartbeat.h \
	debugserver.c debugserver.h \
	webinspector.c webinspector.h \
	mobileactivation.c mobileactivation.h \
	preboard.c preboard.h  \
	companion_proxy.c companion_proxy.h \
	reverse_proxy.c reverse_proxy.h \
	syslog_relay.c syslog_relay.h \
	ostrace.c ostrace.h \
	bt_packet_logger.c bt_packet_logger.h \
	backup2.c backup2.h \
	sid_error.c \
	sid_device.c \
	sid_afc.c \
	sid_installation_proxy.c \
	sid_house_arrest.c \
	sid_diagnostics.c \
	sid_mobileconfig.c \
	sid_springboard.c \
	sid_screenshot.c \
	sid_syslog.c \
	sid_notification_proxy.c \
	sid_misagent.c \
	sid_restore.c \
	sid_file_relay.c \
	sid_mobileactivation.c \
	sid_companion_proxy.c \
	sid_preboard.c \
	sid_reverse_proxy.c \
	sid_mounter.c \
	sid_heartbeat.c \
	sid_debugserver.c \
	sid_crypto.c \
	sid_pairing.c \
	sid_log.c \
	sid_stream.c \
	sid_wirejson.c \
	sid_tcpstack.c \
	sid_tunnel.c \
	sid_srp6a.c sid_srp6a.h \
	sid_rppair.c \
	sid_xpc.c \
	sid_rsd.c \
	sid_zsign.cpp \
	sid_json.cpp sid_json.h \
	sid_http.cpp sid_http.h \
	sid_srp.cpp sid_srp.h \
	sid_apple_id.cpp \
	sid_keyring.cpp \
	sid_developer.cpp

if WIN32
libsimpleidevice_1_0_la_LDFLAGS += -avoid-version -static-libgcc
libsimpleidevice_1_0_la_LIBADD += -lole32 -lws2_32 -lgdi32
endif

pkgconfigdir = $(libdir)/pkgconfig
pkgconfig_DATA = simpleidevice-1.0.pc
