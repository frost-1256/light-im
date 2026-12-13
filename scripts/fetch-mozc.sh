#!/bin/sh
# Fetches Mozc's dictionary_oss (the source of system.dict) at a pinned
# revision, with a sparse checkout so only the dictionary data is downloaded.
#
#   scripts/fetch-mozc.sh [dest]     (default: third_party/mozc)
#
# Then configure with -DLIGHTIM_MOZC_DIR=<dest>/src/data/dictionary_oss.
set -eu

MOZC_REF=1527a4cd1217cec4611cd4bc8d46f8c66ea79e6a
DEST=${1:-third_party/mozc}

if [ ! -d "$DEST/.git" ]; then
    git init -q "$DEST"
    git -C "$DEST" remote add origin https://github.com/google/mozc.git
fi
git -C "$DEST" sparse-checkout set --no-cone /src/data/dictionary_oss/ /LICENSE
git -C "$DEST" fetch -q --depth 1 --filter=blob:none origin "$MOZC_REF"
git -C "$DEST" checkout -q FETCH_HEAD
echo "$DEST/src/data/dictionary_oss"
