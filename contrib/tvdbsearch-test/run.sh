#!/bin/sh
#
# build and run the standalone test of the series selection (call from the source root after 'make')
#

OUT="${TMPDIR:-/tmp}/tvdbsearch-test"
SQLCFG=$(command -v mariadb_config || echo mysql_config)

g++ -std=c++17 -Wall -Wextra -Wno-unused-parameter -I. -DUSEJSON $($SQLCFG --include) contrib/tvdbsearch-test/test.cc \
    scraper/tvdbscraper/tvdbscraper.o scraper/tvdbscraper/tvdbseries.o scraper/tvdbscraper/tvdbv4.o \
    -L./lib -lhorchi -lrt -lz -larchive -ldl -lcrypto -luuid -lcurl -ljansson -lpthread -lxslt -lxml2 -lsystemd $($SQLCFG --libs_r) $LIBS \
    -o "$OUT" && "$OUT"
