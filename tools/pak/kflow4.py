import sys, struct; sys.path.insert(0,'/tmp/pak')
import kismet
orig = kismet.K.expr
def expr2(s):
    at = s.m; op = s.b[s.i]
    if op == 0x1E:
        s.u8(); v = struct.unpack_from('<f', s.b, s.i)[0]; s.i += 4; s.m += 4; s.items.append((at, 'float', round(v, 3))); return
    if op == 0x27 or op == 0x28:
        s.u8(); s.items.append((at, 'bool', op == 0x27)); return
    if op == 0x24 or op == 0x2C:
        s.u8(); v = s.u8(); s.items.append((at, 'byte', v)); return
    return orig(s)
kismet.K.expr = expr2
src = open('/tmp/pak/kflow2.py').read().replace("orig = kismet.K.expr", "orig = kismet.K.expr").replace("import kismet\n", "", 1)
exec(src.replace("sys.path.insert(0,'/tmp/pak')", ""), {'__name__': '__main__', 'kismet': kismet, 'sys': sys})
