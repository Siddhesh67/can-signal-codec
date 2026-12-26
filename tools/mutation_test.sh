#!/usr/bin/env bash
# Every mutation must be caught by the sweep named against it.
set -u
SRC=src/can_signal.c
BAK=$(mktemp)
PY=${PYTHON:-python3}
cp "$SRC" "$BAK"
trap 'cp "$BAK" "$SRC"; rm -f "$BAK"' EXIT
fail=0

mutate () {
    local name="$1" bin=build/sweep_a script=tools/sweep_a.py
    if [ "$2" = b ]; then bin=build/sweep_phys; script=tools/sweep_b.py; fi
    cp "$BAK" "$SRC"
    sed -i "$3" "$SRC"
    if cmp -s "$BAK" "$SRC"; then
        echo "  $name: SED DID NOT MATCH"; fail=1
    elif ! make -s "$bin" >/dev/null 2>&1; then
        echo "  $name: build failed"; fail=1
    elif SWEEP_RANDOM=0 SWEEP_N=8000 $PY "$script" >/dev/null 2>&1; then
        echo "  $name: NOT CAUGHT"; fail=1
    else
        echo "  $name: caught"
    fi
}

mutate "M1 LE bit order" a 's|(s->start_bit + (s->length - 1u - k))|(s->start_bit + k)|'
mutate "M2 BE sawtooth" a 's|return (uint16_t)((idx / 8u).*|return idx;|'
mutate "M3 pack bit index" a 's|(uint8_t)(s->length - 1u - k)|(uint8_t)k|'
mutate "M4 64-bit mask guard" a 's|(length >= 64u)|(length > 64u)|'
mutate "M5 byte order swapped" a 's|s->byte_order == CAN|s->byte_order != CAN|'
mutate "M6 round() not nearbyint()" b 's|d = nearbyint(d);|d = round(d);|'
mutate "M7 integer decode removed" b 's|return (double)sum;|return (double)raw * s->factor + s->offset;|'
mutate "M8 encode order changed" b 's|(phys - s->offset) / s->factor;|phys / s->factor - s->offset / s->factor;|'

[ "$fail" -eq 0 ] && echo "RESULT: all caught" || echo "RESULT: FAILED"
exit "$fail"
