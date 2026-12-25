AUTOMAKE_OPTIONS = foreign subdir-objects
ACLOCAL_AMFLAGS = -I m4
SUBDIRS =
if HAVE_WIRELESS_PAIRING
SUBDIRS += ed25519 libsrp6a-sha512
endif

AM_CPPFLAGS = \
	-I$(top_srcdir)/3rd_party/zsign/src \
	-I$(top_srcdir)/3rd_party/zsign/src/common \
	-I$(top_srcdir)/3rd_party/zsign/src/third-party/zlib \
	-I$(top_srcdir)/3rd_party/zsign/src/third-party/minizip \
	$(ssl_lib_CFLAGS)

AM_CFLAGS = $(GLOBAL_CFLAGS)
AM_CXXFLAGS = -std=c++11 -O2 -Wno-unused-result -DZSIGN_VERSION=1.1.3

noinst_LTLIBRARIES = libzsign.la

libzsign_la_SOURCES = \
	zsign/src/archo.cpp \
	zsign/src/bundle.cpp \
	zsign/src/certcheck.cpp \
	zsign/src/macho.cpp \
	zsign/src/metadata.cpp \
	zsign/src/openssl.cpp \
	zsign/src/signing.cpp \
	zsign/src/common/archive.cpp \
	zsign/src/common/fs.cpp \
	zsign/src/common/json.cpp \
	zsign/src/common/log.cpp \
	zsign/src/common/sha.cpp \
	zsign/src/common/timer.cpp \
	zsign/src/common/util.cpp \
	zsign/src/third-party/minizip/ioapi.c \
	zsign/src/third-party/minizip/zip.c \
	zsign/src/third-party/minizip/unzip.c \
	zsign/src/third-party/zlib/adler32.c \
	zsign/src/third-party/zlib/compress.c \
	zsign/src/third-party/zlib/crc32.c \
	zsign/src/third-party/zlib/deflate.c \
	zsign/src/third-party/zlib/gzclose.c \
	zsign/src/third-party/zlib/gzlib.c \
	zsign/src/third-party/zlib/gzread.c \
	zsign/src/third-party/zlib/gzwrite.c \
	zsign/src/third-party/zlib/infback.c \
	zsign/src/third-party/zlib/inffast.c \
	zsign/src/third-party/zlib/inflate.c \
	zsign/src/third-party/zlib/inftrees.c \
	zsign/src/third-party/zlib/trees.c \
	zsign/src/third-party/zlib/uncompr.c \
	zsign/src/third-party/zlib/zutil.c

libzsign_la_LIBADD = $(ssl_lib_LIBS)

if WIN32
# zsign uses PathIsDirectoryA/PathFileExistsA (shlwapi),
# SHCreateDirectoryExA/SHFileOperationA (shell32), and Winsock for OCSP
# certificate checks (ws2_32).
libzsign_la_LIBADD += -lshlwapi -lshell32 -lws2_32
endif

