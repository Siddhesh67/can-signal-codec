# can-signal-codec

[![ci](https://github.com/Siddhesh67/can-signal-codec/actions/workflows/ci.yml/badge.svg)](https://github.com/Siddhesh67/can-signal-codec/actions/workflows/ci.yml)

**Can a CAN signal codec be proven correct, rather than just asserted?**

A DBC file might say a signal starts at bit 23, is 12 bits long, little-endian,
signed, with scale 0.1 and offset -40. Turning that into the right bits, across
byte boundaries and in both byte orders, is code that often looks right and
isn't. Testing it only against itself doesn't help: if encode and decode share
the same mistake, every round trip still passes.

So this C codec is compared with an independent implementation,
[cantools](https://github.com/cantools/cantools) 46.0.0, in both directions.
The tests are then checked by breaking the code on purpose.

**Status:** everything here has run on a host and on `vcan`, Linux's virtual CAN
interface. Nothing has run on a physical CAN bus yet.

## Results

| Check | Size | Result |
|---|---|---|
| **Sweep A:** raw bits against cantools | All 8,320 signal layouts that fit in 8 bytes, 72,844 cases (seed 1) | 0 mismatches |
| **Sweep B:** scaled values against cantools, signals up to 53 bits | 40,000 random cases per seed, seeds 1 to 6 | 0 mismatches, after the fix below |
| **Sweep C:** out-of-range behaviour against this codec's own rules | 199,780 checks over all 8,320 layouts | 0 failures, after the fixes below |
| **Mutation test:** deliberate bugs | 18 | 18 caught |

A layout is one combination of start bit, length (1 to 64), byte order and
signedness. Sweeps A and B require bit-for-bit equality, with no tolerance.

### What the testing found

**No bug in the bit packing.** Sweep A was clean from its first run.

**A difference in decode rounding.** Sweep B first reported 11 mismatches in
40,000, each in the last bit of a very large value. When scale and offset are
both whole numbers, cantools computes `raw * scale + offset` in exact integers
and rounds once. The codec used doubles, which round twice.
`tools/diag_b.py` confirms it: in all 4,740 cases where the two methods differ,
cantools matches the integer one. The codec now does the same.

**Three out-of-range bugs in this codec**, all found by Sweep C:

1. A finite input whose division overflowed to infinity returned an error
   instead of saturating.
2. Unsigned 64-bit signals were capped at 2^63 - 1, because values passed
   through `int64_t`.
3. An infinite scale factor encoded 0 and reported success.

### Known limits

- Above 53 bits, scaled decode can differ from cantools in the last bit, because
  the exact integer path falls back to doubles when it would overflow
  `int64_t`. A trial with 54 to 64-bit signals gave 40 such cases in 40,000. A
  scale much larger than those tested (up to 100) could cause it on shorter
  signals. Raw bits are exact at every length.
- The sweeps only use layouts that fit in the payload. They don't test whether
  cantools rejects the same invalid ones.
- Each sweep case has one signal per message. Multiplexed signals and CAN FD
  are not supported.

## Where it differs from cantools on purpose

| Case | cantools | This codec |
|---|---|---|
| Outside the declared min/max | Raises an error (unless `strict=False`) | Clamps, sets `CAN_SIG_CLAMPED_LIMIT` |
| Doesn't fit in the field | Raises an error | Clamps, sets `CAN_SIG_CLAMPED_FIELD` |

Rounding is half-to-even, as measured in cantools with `tools/probe`.

## Run it

Needs a C11 compiler, make and Python 3.

```sh
make test                              # unit tests and Sweep C

python3 -m venv .venv && . .venv/bin/activate
pip install -r tools/requirements.txt
make sweep                             # Sweep A
make sweep-b                           # Sweep B, set SWEEP_SEED to change seed
./tools/mutation_test.sh               # break the code 18 ways
```

CI runs all of these on every push, plus debug and release builds and cppcheck.
Debug builds use the address and undefined-behaviour sanitizers.

### On a virtual CAN bus (Linux)

`can_node` sends and receives two example messages over SocketCAN, one with a
standard ID and one with an extended ID. It sends on a fixed cycle and reports a
message as stale after three missed cycles.

```sh
sudo apt install can-utils
sudo modprobe vcan
sudo ip link add dev vcan0 type vcan
sudo ip link set up vcan0
./tools/vcan_test.sh
```

Output from Ubuntu 26.04 on arm64, kernel 7.0.0-31:

```
Payload bytes (expected values are from cantools 46.0.0)
  pass: temp 25.5, standard ID
  pass: speed 88.4, extended ID
Kernel ID filter (six frames sent, two should pass)
  pass: frames the kernel let through
  pass: frames reported by the node
Stale detection
  pass: no false alarms while sending
  pass: temp goes stale once
  pass: speed goes stale once
  pass: both recover

RESULT: all passed
```

This script is run by hand. It is not part of CI.

## Layout

| Path | Contents |
|---|---|
| `src/can_signal.c` | Codec: an integer-only bit layer, with scaling and saturation on top |
| `src/can_sched.c` | Transmit scheduling and stale detection. Time is passed in, so tests control the clock |
| `app/can_node.c` | SocketCAN sender and receiver |
| `tests/` | Unit tests and Sweep C |
| `tools/` | Sweeps A and B, mutation test, vcan test, cantools probes |

## License

MIT
