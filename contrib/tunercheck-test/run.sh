#!/bin/sh
#
# build and run the standalone test of cTunerCheck and the fit check (call from the source root)
#

g++ -std=c++17 -Wall -I. contrib/tunercheck-test/test.cc lib/tunercheck.c lib/tccfit.c -o "${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/tunercheck-test" && "${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/tunercheck-test"
