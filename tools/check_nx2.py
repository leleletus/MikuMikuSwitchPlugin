#!/usr/bin/env python3
"""Does on the computer what nx2-flow's loader (runtime/whole.c) does with main's jumps to other modules: finds the bridges in the
patched main, sees which module they go to and if they fit in the page of trampolines. Fails if the console would refuse it.
Use: GAME_EXEFS=DIR check_nx2.py OUT"""
import glob, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.realpath(__file__))); import static_hooks_rec as r
EX = os.environ['GAME_EXEFS']; D = sys.argv[1]; PAGE = 4096; SLOTS = 64   # (whole.c: xmod_slots)
p = os.path.join(EX, 'main'); h = r.nso_header(p); text = bytearray(r.text_bytes(p, h))
bid = h['build_id'].rstrip(b'\0').hex().upper()
for f in glob.glob(f'{D}/exefs_patches/*/{bid}.ips'):
    d = open(f, 'rb').read(); i = 5
    while d[i:i + 4] != b'EEOF':
        o, n = struct.unpack_from('>IH', d, i); i += 6
        if o - 0x100 < len(text): text[o - 0x100:o - 0x100 + n] = d[i:i + n]
        i += n
lay = r.layout(EX, D + '/subsdk9'); W = struct.unpack(f'<{len(text) // 4}I', text)
svcs = sum((w & 0xFFE0001F) == 0xD4000001 for w in W)
near = 0x80 + svcs * 24; at = (near + 8 + 7) & ~7; shift = (near + 8 + PAGE - 1) & ~(PAGE - 1)
fuera = []
for k, w in enumerate(W):
    a = k * 4
    if w >> 26 == 5: t = a + r.sext(w & 0x3FFFFFF, 26) * 4
    elif (w & 0x9F00001F) == 0x90000010 and k + 2 < len(W) and (W[k + 1] & 0xFFC003FF) == 0x91000210 and W[k + 2] == 0xD61F0200:
        t = (a & ~0xFFF) + (r.sext((w >> 5 & 0x7FFFF) << 2 | w >> 29 & 3, 21) << 12) + (W[k + 1] >> 10 & 0xFFF)
    else: continue
    if t >= len(text): fuera.append((a, t))
self_at = lay[r.SELF] - lay[1]
propios = [x for x in fuera if x[1] >= self_at]
need = at + 24 * len(fuera)
print(f'main: {svcs} system calls, {len(fuera)} jumps out of main ({len(propios)} to subsdk9); trampolines {need} of {shift} bytes')
for a, t in fuera[:3]: print(f'  main+0x{a:x} -> main+0x{t:x}' + (f' = subsdk9+0x{t - self_at:x}' if t >= self_at else ''))
if len(fuera) > SLOTS: print(f'jump {SLOTS + 1} is main+0x{fuera[SLOTS][0]:x}: over the limit of {SLOTS}')
sys.exit('It does not fit: the console would not start it' if need > shift or not propios or len(fuera) > SLOTS else 0)
