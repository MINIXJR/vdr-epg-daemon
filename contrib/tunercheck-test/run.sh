#!/bin/sh
#
# build and run the standalone test of cTunerCheck (call from the source root)
#

g++ -std=c++17 -Wall -I. contrib/tunercheck-test/test.cc lib/tunercheck.c -o "${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/tunercheck-test" && "${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/tunercheck-test"
