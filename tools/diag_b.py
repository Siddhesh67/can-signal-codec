#!/usr/bin/env python3
"""Decide what cantools actually does on decode.

For each signal, find raw values where exact-integer arithmetic and
double arithmetic give different results, then see which one cantools
agrees with.
"""
import random
import cantools


def dbc(start, length, big, signed, f, o):
    return '\n'.join([
        'VERSION ""', '', 'NS_ :', '', 'BS_:', '', 'BU_: ECU1', '',
        'BO_ 1 M: 8 ECU1',
        f' SG_ S : {start}|{length}@{"0" if big else "1"}'
        f'{"-" if signed else "+"} ({f!r},{o!r}) [0|0] "" ECU1', ''])


CASES = [
    ("integral  factor=7   offset=100",  6, 53, True,  False, 7.0,     100.0),
    ("integral  factor=100 offset=-40",  5, 53, False, True,  100.0,   -40.0),
    ("integral  factor=10  offset=100", 12, 52, False, False, 10.0,    100.0),
    ("fraction  factor=0.1 offset=100",  6, 53, True,  False, 0.1,     100.0),
    ("fraction  factor=1/3 offset=-40",  5, 53, False, True,  1.0/3.0, -40.0),
]

for label, start, length, big, signed, f, o in CASES:
    db  = cantools.database.load_string(dbc(start, length, big, signed, f, o), 'dbc')
    m   = db.get_message_by_frame_id(1)
    sig = m.signals[0]
    F, O = float(sig.scale), float(sig.offset)

    hi  = (1 << (length - 1)) - 1 if signed else (1 << length) - 1
    rng = random.Random(0)

    differ = n_int = n_flt = n_neither = 0
    integral = (F == int(F) and O == int(O))

    for _ in range(4000):
        raw = rng.randint(hi // 2, hi)
        pay = m.encode({'S': raw}, scaling=False, strict=False)
        got = float(m.decode(pay)['S'])

        flt = float(raw) * F + O
        if not integral:
            if got != flt:
                n_neither += 1
            continue

        ipath = float(raw * int(F) + int(O))
        if ipath == flt:
            continue
        differ += 1
        if   got == ipath: n_int += 1
        elif got == flt:   n_flt += 1
        else:              n_neither += 1

    print(f"{label}")
    if integral:
        print(f"  raw values where the two paths differ : {differ}")
        print(f"    cantools matches exact-integer path : {n_int}")
        print(f"    cantools matches double path        : {n_flt}")
        print(f"    cantools matches neither            : {n_neither}")
    else:
        print(f"  disagreements with the double path    : {n_neither} / 4000")
    print()
