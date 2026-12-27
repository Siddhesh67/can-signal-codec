#!/usr/bin/env bash
# End-to-end checks on a virtual CAN bus. Linux only, needs can-utils and:
#   sudo modprobe vcan
#   sudo ip link add dev vcan0 type vcan && sudo ip link set up vcan0
# Nothing else should be using the interface while this runs.
set -u
IF=${1:-vcan0}
NODE=./build/can_node
TMP=$(mktemp -d)
trap 'kill $(jobs -p) 2>/dev/null; rm -rf "$TMP"' EXIT
fail=0

check () {   # check <description> <actual> <expected>
    if [ "$2" = "$3" ]; then echo "  pass: $1"
    else echo "  FAIL: $1 (got '$2', expected '$3')"; fail=1; fi
}
count () { grep -c -- "$1" "$2"; }
stop () { kill "$1" 2>/dev/null; wait "$1" 2>/dev/null; }

[ -d "/sys/class/net/$IF" ] || { echo "$IF does not exist, see the top of $0"; exit 2; }
make -s build/can_node || exit 2

echo "Payload bytes (expected values are from cantools 46.0.0)"
candump -L "$IF" > "$TMP/dump" & d=$!
sleep 0.5
$NODE tx "$IF" 25.5 88.4 > /dev/null
sleep 0.5
stop $d
check "temp 25.5, standard ID"  "$(count ' 100#0000804701000000' "$TMP/dump")" 1
check "speed 88.4, extended ID" "$(count ' 18FF50E5#2288000000000000' "$TMP/dump")" 1

echo "Kernel ID filter (six frames sent, two should pass)"
$NODE rx "$IF" temp > "$TMP/filter" & r=$!
sleep 0.3
for f in 100#0000804701000000 00000100#0000804701000000 \
         18FF50E5#2288000000000000 123#DEADBEEF 100#R 100#1122; do
    cansend "$IF" "$f"
done
sleep 0.3
hits=$(awk -v i="$IF" '$1 == i && $2 == "100" { print $(NF-1) }' /proc/net/can/rcvlist_sff)
stop $r
check "frames the kernel let through" "$hits" 2
check "frames reported by the node"   "$(count '^rx' "$TMP/filter")" 2

echo "Stale detection"
$NODE rx "$IF" > "$TMP/stale" & r=$!
$NODE cycle "$IF" 25.5 88.4 > /dev/null & c=$!
sleep 3
check "no false alarms while sending" "$(count STALE "$TMP/stale")" 0
stop $c
sleep 2
check "temp goes stale once"  "$(count 'STALE  temp' "$TMP/stale")" 1
check "speed goes stale once" "$(count 'STALE  speed' "$TMP/stale")" 1
$NODE cycle "$IF" 25.5 88.4 > /dev/null & c=$!
sleep 1
stop $c; stop $r
check "both recover" "$(count recovered "$TMP/stale")" 2

echo
[ "$fail" -eq 0 ] && echo "RESULT: all passed" || echo "RESULT: FAILED"
exit "$fail"
