import sys; sys.path.insert(0,'/tmp/pak')
src=open('/tmp/pak/kflow2.py').read()
src=src.replace("    return orig(s)\n","    if op == 0x24 or op == 0x2C:\n        s.u8(); v = s.u8(); s.items.append((at, 'byte', v)); return\n    return orig(s)\n")
exec(src)
