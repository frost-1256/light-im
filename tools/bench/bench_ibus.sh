#!/bin/sh
# Runs bench_ibus against an engine on a private ibus-daemon and bus.
#   bench_ibus.sh <bench_ibus> <component.xml> <engine name> <exec substring> <corpus>
# The component file's <exec> must point at the engine to measure; set the
# engine's own environment (dictionary path and the like) before calling.
set -eu
BENCH=$1
TMP=$(mktemp -d /tmp/bench-ibus-XXXXXX)
export XDG_DATA_HOME="$TMP/data" XDG_CONFIG_HOME="$TMP/config" XDG_CACHE_HOME="$TMP/cache" HOME="$TMP"
export IBUS_COMPONENT_PATH="$TMP/components"
export IBUS_ADDRESS="unix:path=$TMP/ibus.sock"
mkdir -p "$IBUS_COMPONENT_PATH"
cp "$2" "$IBUS_COMPONENT_PATH/"
exec dbus-run-session -- sh -c '
"$(command -v ibus-daemon)" --single --cache=none --panel=disable --address="$IBUS_ADDRESS" >"$1/daemon.log" 2>&1 &
D=$!
i=0
while [ ! -S "$1/ibus.sock" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
"$2" "$3" "$4" "$5"; s=$?
kill $D; wait $D 2>/dev/null
rm -rf "$1"
exit $s' sh "$TMP" "$BENCH" "$3" "$4" "$5"
