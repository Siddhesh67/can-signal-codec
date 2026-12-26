import cantools

db = cantools.database.load_file('probe.dbc')
mD = db.get_message_by_name('MsgD')   # factor 1,   offset 0
mE = db.get_message_by_name('MsgE')   # factor 0.5, offset 0

def raw_of(m, name, phys):
    enc = m.encode({name: phys}, strict=False)
    return m.decode(enc, scaling=False)[name]

print("factor 1.0  (raw_exact == phys, exactly representable)")
for p in (0.5, 1.5, 2.5, 3.5, 4.5, -0.5, -1.5, -2.5, -3.5):
    print(f"  phys {p:5}  ->  raw {raw_of(mD,'SigD',p)}")

print("\nfactor 0.5  (raw_exact == phys/0.5, division path)")
for p in (0.25, 0.75, 1.25, 1.75, -0.25, -0.75):
    print(f"  phys {p:5}  ->  raw {raw_of(mE,'SigE',p)}")
