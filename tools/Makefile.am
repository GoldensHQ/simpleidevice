AM_CPPFLAGS = \
	-I$(top_srcdir)/include \
	-I$(top_srcdir)

AM_CFLAGS = \
	$(GLOBAL_CFLAGS) \
	$(ssl_lib_CFLAGS) \
	$(libplist_CFLAGS) \
	$(LFS_CFLAGS)

AM_LDFLAGS = \
	$(libplist_LIBS)

bin_PROGRAMS = \
	idevicebtlogger\
	idevice_id \
	ideviceinfo \
	idevicename \
	idevicepair \
	idevicesyslog \
	idevicescreenshot\
	ideviceenterrecovery \
	idevicedate \
	idevicebackup \
	idevicebackup2 \
	ideviceprovision \
	idevicedebugserverproxy \
	idevicediagnostics \
	idevicedebug \
	idevicedevmodectl \
	idevicenotificationproxy \
	idevicecrashreport \
	idevicesetlocation \
	afcclient \
	ideviceappleid \
	zsign

# ideviceinstaller is the only tool that needs libzip; the engine does not.
if HAVE_LIBZIP
bin_PROGRAMS += ideviceinstaller
endif

# ideviceimagemounter is the only tool that needs a real libtatsu (the build
# scripts provide a link-free stub for the engine's configure probe).
if HAVE_TATSU
bin_PROGRAMS += ideviceimagemounter
endif

idevicebtlogger_SOURCES = idevicebtlogger.c
idevicebtlogger_CFLAGS = $(AM_CFLAGS)
idevicebtlogger_LDFLAGS = $(top_builddir)/common/libinternalcommon.la $(AM_LDFLAGS)
idevicebtlogger_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

ideviceinfo_SOURCES = ideviceinfo.c
ideviceinfo_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
ideviceinfo_LDFLAGS = $(AM_LDFLAGS) $(limd_glue_LIBS)
ideviceinfo_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

idevicename_SOURCES = idevicename.c
idevicename_CFLAGS = $(AM_CFLAGS)
idevicename_LDFLAGS = $(AM_LDFLAGS)
idevicename_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

idevicepair_SOURCES = idevicepair.c
idevicepair_CFLAGS = $(AM_CFLAGS)
idevicepair_LDFLAGS = $(AM_LDFLAGS)
idevicepair_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(top_builddir)/common/libinternalcommon.la $(limd_glue_LIBS) $(ssl_lib_LIBS) $(libusbmuxd_LIBS)

idevicesyslog_SOURCES = idevicesyslog.c
idevicesyslog_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
idevicesyslog_LDFLAGS = $(AM_LDFLAGS)
idevicesyslog_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS)

idevice_id_SOURCES = idevice_id.c
idevice_id_CFLAGS = $(AM_CFLAGS)
idevice_id_LDFLAGS = $(AM_LDFLAGS)
idevice_id_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

idevicebackup_SOURCES = idevicebackup.c
idevicebackup_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
idevicebackup_LDFLAGS = $(AM_LDFLAGS)
idevicebackup_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS)

idevicebackup2_SOURCES = idevicebackup2.c
idevicebackup2_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
idevicebackup2_LDFLAGS = $(AM_LDFLAGS)
idevicebackup2_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS)

ideviceimagemounter_SOURCES = ideviceimagemounter.c
ideviceimagemounter_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS) $(libtatsu_CFLAGS)
ideviceimagemounter_LDFLAGS = $(AM_LDFLAGS)
ideviceimagemounter_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS) $(libtatsu_LIBS)

idevicescreenshot_SOURCES = idevicescreenshot.c
idevicescreenshot_CFLAGS = $(AM_CFLAGS)
idevicescreenshot_LDFLAGS = $(AM_LDFLAGS)
idevicescreenshot_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

ideviceenterrecovery_SOURCES = ideviceenterrecovery.c
ideviceenterrecovery_CFLAGS = $(AM_CFLAGS)
ideviceenterrecovery_LDFLAGS = $(AM_LDFLAGS)
ideviceenterrecovery_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

idevicedate_SOURCES = idevicedate.c
idevicedate_CFLAGS = $(AM_CFLAGS)
idevicedate_LDFLAGS = $(AM_LDFLAGS)
idevicedate_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

ideviceprovision_SOURCES = ideviceprovision.c
ideviceprovision_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
ideviceprovision_LDFLAGS = $(AM_LDFLAGS)
ideviceprovision_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS)

idevicedebugserverproxy_SOURCES = idevicedebugserverproxy.c
idevicedebugserverproxy_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
idevicedebugserverproxy_LDFLAGS = $(AM_LDFLAGS)
idevicedebugserverproxy_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS)

idevicediagnostics_SOURCES = idevicediagnostics.c
idevicediagnostics_CFLAGS = $(AM_CFLAGS)
idevicediagnostics_LDFLAGS = $(AM_LDFLAGS)
idevicediagnostics_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

idevicedebug_SOURCES = idevicedebug.c
idevicedebug_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
idevicedebug_LDFLAGS = $(AM_LDFLAGS)
idevicedebug_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(top_builddir)/common/libinternalcommon.la $(limd_glue_LIBS)

idevicedevmodectl_SOURCES = idevicedevmodectl.c
idevicedevmodectl_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
idevicedevmodectl_LDFLAGS = $(AM_LDFLAGS)
idevicedevmodectl_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(top_builddir)/common/libinternalcommon.la $(limd_glue_LIBS)

idevicenotificationproxy_SOURCES = idevicenotificationproxy.c
idevicenotificationproxy_CFLAGS = $(AM_CFLAGS)
idevicenotificationproxy_LDFLAGS = $(AM_LDFLAGS)
idevicenotificationproxy_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

idevicecrashreport_SOURCES = idevicecrashreport.c
idevicecrashreport_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
idevicecrashreport_LDFLAGS = $(AM_LDFLAGS)
idevicecrashreport_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS)

idevicesetlocation_SOURCES = idevicesetlocation.c
idevicesetlocation_CFLAGS = $(AM_CFLAGS)
idevicesetlocation_LDFLAGS = $(AM_LDFLAGS)
idevicesetlocation_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la

ideviceinstaller_SOURCES = ideviceinstaller.c
ideviceinstaller_CFLAGS = $(AM_CFLAGS) $(libzip_CFLAGS)
ideviceinstaller_LDFLAGS = $(AM_LDFLAGS)
ideviceinstaller_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(libzip_LIBS)

afcclient_SOURCES = afcclient.c
afcclient_CFLAGS = $(AM_CFLAGS) $(limd_glue_CFLAGS)
afcclient_LDFLAGS = $(AM_LDFLAGS)
if HAVE_READLINE
  afcclient_CFLAGS += $(readline_CFLAGS)
endif
afcclient_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(limd_glue_LIBS)
if HAVE_READLINE
  afcclient_LDADD += $(readline_LIBS)
endif

ideviceappleid_SOURCES = ideviceappleid.c
ideviceappleid_CFLAGS = $(AM_CFLAGS) $(libplist_CFLAGS) $(libcurl_CFLAGS)
ideviceappleid_LDFLAGS = $(AM_LDFLAGS)
ideviceappleid_LDADD = $(top_builddir)/src/libimobiledevice-1.0.la $(libplist_LIBS) $(libcurl_LIBS)

zsign_SOURCES = $(top_srcdir)/3rd_party/zsign/src/zsign.cpp
zsign_CPPFLAGS = $(AM_CPPFLAGS) -I$(top_srcdir)/3rd_party/zsign/src -I$(top_srcdir)/3rd_party/zsign/src/common -I$(top_srcdir)/3rd_party/zsign/src/third-party/zlib -I$(top_srcdir)/3rd_party/zsign/src/third-party/minizip $(ssl_lib_CFLAGS)
zsign_CXXFLAGS = -std=c++11 -O2 -Wno-unused-result -DZSIGN_VERSION=1.1.3
zsign_LDADD = $(top_builddir)/3rd_party/libzsign.la $(ssl_lib_LIBS)
