#!/bin/sh
#
# build and run the standalone test of the EPG rules (call from the source root)
#
#   run.sh [regexp.conf]     - additionally read this file and report its lines with errors
#

OUT="${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/epgrules-unit"

g++ -std=c++17 -Wall -Wextra -I. contrib/epgrules-test/test.cc lib/epgrules.c -lpcre2-8 -o "$OUT" && "$OUT" "$@"
