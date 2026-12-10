#!/bin/bash
# Compare the old sscanf() episode line parser (upstream <= 1.4.28) with the
# column parser of episode.c on a directory of eplists files.
#
# usage: run-compare.sh <data-dir> [<build-dir>]
#   data-dir:  eplists files, e.g. downloaded with fetch.py
#   build-dir: where the helper copy and the binary go (default: mktemp)

set -euo pipefail

DATA=${1:?usage: $0 <data-dir> [<build-dir>]}
HERE=$(cd "$(dirname "$0")" && pwd)
SRC="$HERE/../../episode.c"
BUILD=${2:-$(mktemp -d)}

# take splitColumns() and toInt() from the current episode.c

awk '/^\/\/ Split Columns/{f=1} /^\/\/ Store To Table/{exit} f' "$SRC" | sed '$d' \
   | sed '1i //***************************************************************************' > "$BUILD/new_helpers.inc"

g++ -std=c++17 -Wall -Wextra -I"$BUILD" -o "$BUILD/harness" "$HERE/harness.cc"
"$BUILD/harness" "$DATA"/*
