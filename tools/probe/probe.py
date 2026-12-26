import cantools

db = cantools.database.load_file('probe.dbc')
mA = db.get_message_by_name('MsgA')   # 12-bit signed,   0.1 / -40, limits -40..100
mB = db.get_message_by_name('MsgB')   # 12-bit unsigned, 0.1 / -40, limits 0|0
mC = db.get_message_by_name('MsgC')   # 16-bit big-endian unsigned

def probe(label, fn):
    try:
        print(f"{label:38} OK   -> {fn()}")
    except Exception as e:
        print(f"{label:38} {type(e).__name__}: {e}")

print("== outside min/max, raw still fits the field ==")
probe("A 150.0 strict=True",  lambda: mA.encode({'SigA': 150.0}).hex())
probe("A 150.0 strict=False", lambda: mA.encode({'SigA': 150.0}, strict=False).hex())

print("\n== raw overflows the 12-bit field ==")
probe("A 1e6 strict=False",   lambda: mA.encode({'SigA': 1e6},  strict=False).hex())
probe("A -1e6 strict=False",  lambda: mA.encode({'SigA': -1e6}, strict=False).hex())

print("\n== signal declared [0|0] ==")
probe("B 5.0 strict=True",    lambda: mB.encode({'SigB': 5.0}).hex())
probe("B 5.0 strict=False",   lambda: mB.encode({'SigB': 5.0}, strict=False).hex())

print("\n== rounding: these land exactly on raw .5 ==")
for p in (-39.95, -39.85, -39.75, -39.65):
    probe(f"A {p} strict=False",
          lambda p=p: (mA.encode({'SigA': p}, strict=False).hex(),
                       mA.decode(mA.encode({'SigA': p}, strict=False))['SigA']))

print("\n== scaling=False (raw in, raw out) ==")
probe("A raw 1900 scaling=False",
      lambda: mA.encode({'SigA': 1900}, scaling=False, strict=False).hex())
probe("A raw round-trip scaling=False",
      lambda: mA.decode(mA.encode({'SigA': 1900}, scaling=False, strict=False),
                        scaling=False)['SigA'])
probe("A raw -2048 scaling=False",
      lambda: mA.decode(mA.encode({'SigA': -2048}, scaling=False, strict=False),
                        scaling=False)['SigA'])

print("\n== big-endian placement ==")
probe("C 0x1234 -> payload",  lambda: mC.encode({'SigC': 0x1234}).hex())

print("\n== decoding a value outside declared limits ==")
probe("A decode of the 150.0 payload",
      lambda: mA.decode(mA.encode({'SigA': 150.0}, strict=False))['SigA'])
