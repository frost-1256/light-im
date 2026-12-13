#!/bin/sh
# Runs the IBus end-to-end test inside dbus-run-session: a private
# ibus-daemon that finds light-im through its component file (as an
# installed copy would be found) and starts the engine from the build when
# the test client selects it.
#   run.sh <ibus-daemon> <ibus-engine-lightim> <test_ibus> <system.dict> <lightim.xml>
set -eu
DAEMON=$1
ENGINE=$2
CLIENT=$3
TMP=$(mktemp -d /tmp/lightim-ibus-XXXXXX)
export LIGHTIM_DICT=$4
export XDG_DATA_HOME="$TMP/data" XDG_CONFIG_HOME="$TMP/config" XDG_CACHE_HOME="$TMP/cache"
export IBUS_COMPONENT_PATH="$TMP/components"
export IBUS_ADDRESS="unix:path=$TMP/ibus.sock"
mkdir -p "$IBUS_COMPONENT_PATH"
sed "s|<exec>.*</exec>|<exec>$ENGINE --ibus</exec>|" "$5" >"$IBUS_COMPONENT_PATH/lightim.xml"
cleanup() {
    kill "$DAEMON_PID" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -rf "$TMP"
}
"$DAEMON" --single --cache=none --panel=disable --address="$IBUS_ADDRESS" >"$TMP/daemon.log" 2>&1 &
DAEMON_PID=$!
trap cleanup EXIT
i=0
while [ ! -S "$TMP/ibus.sock" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
status=0
"$CLIENT" || status=$?
if [ $status -ne 0 ]; then cat "$TMP/daemon.log"; fi
# The engine saves what it learned when ibus-daemon goes away.
kill "$DAEMON_PID"
wait "$DAEMON_PID" 2>/dev/null || true
i=0
while pgrep -f "$ENGINE --ibus" >/dev/null && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
HISTORY="$XDG_DATA_HOME/light-im/history.tsv"
if [ $status -eq 0 ] && { ! grep -q "確認" "$HISTORY" 2>/dev/null || ! grep -q "^きしゃ" "$HISTORY"; }; then
    echo "learning was not saved" >&2
    status=1
fi
exit $status
