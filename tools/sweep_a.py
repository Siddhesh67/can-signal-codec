#!/usr/bin/env python3
"""Sweep A: differential test of the raw bit layer against cantools.

Default mode enumerates every valid signal descriptor that fits in an
8-byte payload and tests each with a fixed set of bit patterns plus
seeded random ones. Comparison is exact. No tolerance, no floating
point anywhere on this path.

  SWEEP_MODE=exhaustive|random   default exhaustive
  SWEEP_RANDOM=<n>               extra random patterns per descriptor
  SWEEP_SEED=<n>                 seed for those
  SWEEP_N=<n>                    case count in random mode
"""
import os
import random
import subprocess
import sys
import time
from collections import Counter

import cantools

MODE     = os.environ.get("SWEEP_MODE", "exhaustive")
SEED     = int(os.environ.get("SWEEP_SEED", "1"))
N_RANDOM = int(os.environ.get("SWEEP_N", "20000"))
EXTRA    = int(os.environ.get("SWEEP_RANDOM", "2"))
BIN      = os.environ.get("SWEEP_BIN", "build/sweep_a")
CHUNK    = 2000


def fits(start, length, big):
    if big:
        sb = (start // 8) * 8 + (7 - start % 8)
        return sb + length <= 64
    return start + length <= 64


def all_descriptors():
    for length in range(1, 65):
        for start in range(64):
            for big in (False, True):
                if fits(start, length, big):
                    yield (start, length, big, False)
                    yield (start, length, big, True)


def fixed_patterns(length):
    m = (1 << length) - 1
    cand = [0, m, 1, m >> 1,
            m & 0xAAAAAAAAAAAAAAAA,
            m & 0x5555555555555555,
            1 << (length - 1)]
    out = []
    for p in cand:
        if p not in out:
            out.append(p)
    return out


def to_signed(bits, length):
    return bits - (1 << length) if bits >> (length - 1) else bits


def dbc_for(descs):
    out = ['VERSION ""', '', 'NS_ :', '', 'BS_:', '', 'BU_: ECU1', '']
    for i, (start, length, big, signed) in enumerate(descs):
        out.append(f'BO_ {i} M{i}: 8 ECU1')
        out.append(f' SG_ S : {start}|{length}@{"0" if big else "1"}'
                   f'{"-" if signed else "+"} (1,0) [0|0] "" ECU1')
        out.append('')
    return '\n'.join(out)


def build_plan(rng):
    """descriptor -> list of bit patterns"""
    plan = {}
    if MODE == "random":
        for _ in range(N_RANDOM):
            while True:
                start  = rng.randrange(64)
                length = rng.randint(1, 64)
                big    = rng.random() < 0.5
                if fits(start, length, big):
                    break
            d = (start, length, big, rng.random() < 0.5)
            plan.setdefault(d, []).append(rng.randrange(1 << length))
        return plan

    for d in all_descriptors():
        length = d[1]
        pats = fixed_patterns(length)
        pats += [rng.randrange(1 << length) for _ in range(EXTRA)]
        plan[d] = pats
    return plan


def bucket(length):
    if length == 1:  return "1"
    if length <= 8:  return "2-8"
    if length <= 16: return "9-16"
    if length <= 32: return "17-32"
    if length <= 63: return "33-63"
    return "64"


def report_coverage(plan):
    total_possible = sum(1 for _ in all_descriptors())
    seen = len(plan)
    d_by_bucket, c_by_bucket = Counter(), Counter()
    order, sign = Counter(), Counter()
    cases = 0
    for (start, length, big, signed), pats in plan.items():
        b = bucket(length)
        d_by_bucket[b] += 1
        c_by_bucket[b] += len(pats)
        order["big" if big else "little"] += len(pats)
        sign["signed" if signed else "unsigned"] += len(pats)
        cases += len(pats)

    print(f"  descriptors covered : {seen} / {total_possible} "
          f"({100.0 * seen / total_possible:.1f}%)")
    print(f"  total cases         : {cases}")
    print("  by signal length:")
    for b in ("1", "2-8", "9-16", "17-32", "33-63", "64"):
        print(f"    {b:>6} bits   {d_by_bucket[b]:>5} descriptors"
              f"   {c_by_bucket[b]:>7} cases")
    print(f"  byte order          : little {order['little']}"
          f"   big {order['big']}")
    print(f"  signedness          : unsigned {sign['unsigned']}"
          f"   signed {sign['signed']}")
    return cases


def main():
    t0   = time.time()
    rng  = random.Random(SEED)
    plan = build_plan(rng)

    stdin_lines, expected = [], []
    descs = list(plan.keys())
    for base in range(0, len(descs), CHUNK):
        chunk = descs[base:base + CHUNK]
        db = cantools.database.load_string(dbc_for(chunk), 'dbc')
        for i, d in enumerate(chunk):
            start, length, big, signed = d
            m = db.get_message_by_frame_id(i)
            for bits in plan[d]:
                raw = to_signed(bits, length) if signed else bits
                pay = m.encode({'S': raw}, scaling=False,
                               strict=False).hex()
                stdin_lines.append(
                    f"{start} {length} {int(big)} {int(signed)} "
                    f"{bits:016x} {pay}")
                expected.append((d, bits, pay))
    t_ref = time.time()

    proc = subprocess.run([BIN], input="\n".join(stdin_lines) + "\n",
                          capture_output=True, text=True)
    if proc.returncode != 0:
        print(proc.stderr, file=sys.stderr)
        sys.exit(f"{BIN} exited {proc.returncode}")

    flat = proc.stdout.split()
    results = [flat[i:i + 4] for i in range(0, len(flat), 4)]
    if len(results) != len(expected):
        sys.exit(f"expected {len(expected)} results, got {len(results)}")

    enc_bad, dec_bad = [], []
    for (d, bits, py_pay), (c_pay, c_bits, st1, st2) in zip(expected, results):
        if c_pay != py_pay:
            enc_bad.append((d, bits, py_pay, c_pay))
        if int(c_bits, 16) != bits or st1 != "0" or st2 != "0":
            dec_bad.append((d, bits, f"{bits:#018x}",
                            f"{int(c_bits, 16):#018x} status {st1}/{st2}"))

    def show(title, rows):
        print(f"\n{title}: {len(rows)}")
        for (start, length, big, signed), bits, a, b in rows[:10]:
            print(f"  start={start:2} len={length:2} "
                  f"{'big   ' if big else 'little'} "
                  f"{'signed  ' if signed else 'unsigned'} "
                  f"bits={bits:#018x}")
            print(f"    cantools {a}")
            print(f"    codec    {b}")

    print(f"Sweep A  mode={MODE}  seed={SEED}  cantools {cantools.__version__}")
    cases = report_coverage(plan)
    print(f"  reference time      : {t_ref - t0:.1f}s")
    print(f"  total time          : {time.time() - t0:.1f}s")
    print(f"  encode mismatches   : {len(enc_bad)}")
    print(f"  decode mismatches   : {len(dec_bad)}")
    if enc_bad: show("ENCODE MISMATCHES", enc_bad)
    if dec_bad: show("DECODE MISMATCHES", dec_bad)
    sys.exit(1 if (enc_bad or dec_bad) else 0)


if __name__ == "__main__":
    main()
