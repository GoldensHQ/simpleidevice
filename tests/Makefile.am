AM_CPPFLAGS = \
	-I$(top_srcdir)/include \
	-I$(top_srcdir)/src \
	$(ssl_lib_CFLAGS) \
	$(libcurl_CFLAGS)

check_PROGRAMS = test_srp test_json
test_srp_SOURCES = test_srp.cpp ../src/sid_srp.cpp
test_srp_LDADD = $(ssl_lib_LIBS)
test_json_SOURCES = test_json.cpp ../src/sid_json.cpp

TESTS = test_srp test_json
