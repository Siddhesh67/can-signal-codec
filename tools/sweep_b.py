#!/usr/bin/env python3
"""Sweep B: differential test of the physical layer against cantools.

Values are chosen so the resulting raw always lands inside the field,
because cantools raises OverflowError otherwise and there would be
nothing to compare. Out-of-range behaviour is Sweep C, which is a
property test against our own contract, not a differential one.

Includes exact lattice points, exact half-quanta (where the rounding
rule is observable) and arbitrary off-lattice values.
"""
import os, random, struct, subprocess, sys, time
import cantools

SEED  = int(os.environ.get("SWEEP_SEED", "1"))
N     = int(os.environ.get("SWEEP_N", "40000"))
BIN   = os.environ.get("SWEEP_BIN", "build/sweep_phys")
CHUNK = 1000

FACTORS = [1.0, 0.1, 0.01, 0.001, 0.5, 0.25, 0.125, 2.0, 10.0, 100.0,
           1.0/3.0, 3.14159265358979/100.0, 0.05, 7.0, -1.0, -0.1]
OFFSETS = [0.0, -40.0, 100.0, -273.15, 0.5, 1e6, -1e-3]


def dhex(x):
    return struct.pack('>d', x).hex()


def fits(start, length, big):
    if big:
        sb = (start // 8) * 8 + (7 - start % 8)
        return sb + length <= 64
    return start + length <= 64


def field_range(length, signed):
    if signed:
        hi = (1 << (length - 1)) - 1
        return -hi - 1, hi
    return 0, (1 << length) - 1


def gen(rng):
    while True:
        start  = rng.randrange(64)
        length = rng.randint(1, 53)        # keep raw exactly representable
        big    = rng.random() < 0.5
        if not fits(start, length, big):
            continue
        signed = rng.random() < 0.5
        lo, hi = field_range(length, signed)
        if hi - lo < 2:
            continue
        raw = rng.randint(lo + 1, hi - 1)
        factor = rng.choice(FACTORS)
        offset = rng.choice(OFFSETS)
        kind   = rng.random()
        if   kind < 0.30: jitter = 0.0            # exact lattice point
        elif kind < 0.45: jitter = 0.5            # exact half, rounds by rule
        elif kind < 0.60: jitter = -0.5
        else:             jitter = rng.uniform(-0.49, 0.49)
        return start, length, big, signed, factor, offset, raw, jitter


def dbc_for(descs):
    out = ['VERSION ""', '', 'NS_ :', '', 'BS_:', '', 'BU_: ECU1', '']
    for i, (start, length, big, signed, factor, offset) in enumerate(descs):
        out.append(f'BO_ {i} M{i}: 8 ECU1')
        out.append(f' SG_ S : {start}|{length}@{"0" if big else "1"}'
                   f'{"-" if signed else "+"} ({factor!r},{offset!r})'
                   f' [0|0] "" ECU1')
        out.append('')
    return '\n'.join(out)


def main():
    t0    = time.time()
    rng   = random.Random(SEED)
    cases = [gen(rng) for _ in range(N)]

    lines, expected = [], []
    skipped = 0
    for base in range(0, N, CHUNK):
        chunk = cases[base:base + CHUNK]
        descs = [(c[0], c[1], c[2], c[3], c[4], c[5]) for c in chunk]
        db = cantools.database.load_string(dbc_for(descs), 'dbc')
        for i, (start, length, big, signed, factor, offset, raw, jit) in \
                enumerate(chunk):
            m   = db.get_message_by_frame_id(i)
            sig = m.signals[0]
            # use cantools' own parsed doubles so both sides are identical
            f, o = float(sig.scale), float(sig.offset)
            phys = o + f * raw + jit * f
            try:
                pay = m.encode({'S': phys}, strict=False).hex()
                dec = m.decode(bytes.fromhex(pay))['S']
            except Exception:
                skipped += 1
                continue
            lines.append(f"{start} {length} {int(big)} {int(signed)} "
                         f"{dhex(f)} {dhex(o)} {dhex(phys)} {pay}")
            expected.append(((start, length, big, signed, f, o, phys),
                             pay, float(dec)))
    t_ref = time.time()

    proc = subprocess.run([BIN], input="\n".join(lines) + "\n",
                          capture_output=True, text=True)
    if proc.returncode != 0:
        print(proc.stderr, file=sys.stderr)
        sys.exit(f"{BIN} exited {proc.returncode}")

    flat = proc.stdout.split()
    res  = [flat[i:i + 4] for i in range(0, len(flat), 4)]
    if len(res) != len(expected):
        sys.exit(f"expected {len(expected)} results, got {len(res)}")

    enc_bad, dec_bad = [], []
    for (desc, py_pay, py_dec), (c_pay, c_dec, st1, st2) in zip(expected, res):
        if c_pay != py_pay:
            enc_bad.append((desc, py_pay, c_pay))
        if c_dec != dhex(py_dec):
            dec_bad.append((desc, dhex(py_dec) + f" ({py_dec!r})",
                            c_dec + f" ({struct.unpack('>d', bytes.fromhex(c_dec))[0]!r})"))

    def show(title, rows):
        print(f"\n{title}: {len(rows)}")
        for desc, a, b in rows[:10]:
            start, length, big, signed, f, o, phys = desc
            print(f"  start={start:2} len={length:2} "
                  f"{'big   ' if big else 'little'} "
                  f"{'signed  ' if signed else 'unsigned'} "
                  f"factor={f!r} offset={o!r}")
            print(f"    phys     {phys!r}")
            print(f"    cantools {a}")
            print(f"    codec    {b}")

    print(f"Sweep B  seed={SEED}  cantools {cantools.__version__}")
    print(f"  cases compared    : {len(expected)}  (skipped {skipped})")
    print(f"  reference time    : {t_ref - t0:.1f}s")
    print(f"  total time        : {time.time() - t0:.1f}s")
    print(f"  encode mismatches : {len(enc_bad)}")
    print(f"  decode mismatches : {len(dec_bad)}")
    if enc_bad: show("ENCODE MISMATCHES", enc_bad)
    if dec_bad: show("DECODE MISMATCHES", dec_bad)
    sys.exit(1 if (enc_bad or dec_bad) else 0)


if __name__ == "__main__":
    main()
