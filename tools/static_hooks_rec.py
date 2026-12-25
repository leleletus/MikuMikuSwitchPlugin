#!/usr/bin/env python3
"""exlaunch -> static hooks, from a record (mmsp_static: MikuMikuSwitchPlugin under nx2-flow's game loader; GPL-2.0).

nx2-flow's game loader can't let a module write the game's code once it is loaded, so exlaunch's runtime hooks and
CodePatcher writes are made beforehand instead: an .ips32 per module patched, and stubs linked into the mod's subsdk9.
The list of what to make comes from a RECORD run (EXL_RECORD build: every hook install and every CodePatcher write is
logged to the game's log as "[mmsp_rec] ..." lines and nothing is written) or from a hand-written JSON.

  parse LOG.txt OUT.json                 the "[mmsp_rec]" lines of nx2-flow's log.txt -> hooks and writes (JSON)
  gen   LIST.json EXEFS OUT.s            stubs for every hook: dispatch, trampoline, callback slot (exl_static.s)
  ips   LIST.json EXEFS ELF NSO OUTDIR   .ips32 per patched module: a branch at each hook site to its dispatch stub
                                         (through a bridge in the module's padding when too far) and every write

LIST.json: {"hooks": [{"module": 1, "offset": 0x.., "kind": 0..3}], "writes": [{"offset": .., "size": 4, "value": ..}]}
(module: exl's ModuleIndex: 1 main, 2..10 subsdk0..8, 12 sdk; kind: 0 trampoline, 1 replace, 2 inline, 3 inline+floats;
writes are main-relative, as CodePatcher's; only phases E and M are made, R ones are reported).

How a hook runs (see source/lib/hook/static_hooks.cpp):
  site (b) -> [bridge: adrp x16 / add x16 / br x16] -> exl_static_dispatch_N
  dispatch_N: callback slot set (installed at start) ? callback : trampoline_N        (only x17 changed, as exlaunch's
  trampoline_N: the site's original instruction (moved; pc-relative ones rewritten),  own far hooks change it)
                then back to site + 4 (its address is in a slot filled at start: any module, any layout)
  inline: dispatch_N saves x0-x29 (+ q0-q31) and lr as exlaunch's InlineCtx, calls the callback, restores, then trampoline_N.
"""
import json, os, re, struct, subprocess, sys

PAGE = 0x1000
NM = os.path.join(os.environ.get('DEVKITPRO', '/opt/devkitpro'), 'devkitA64/bin/aarch64-none-elf-nm')
MODULE_FILES = {1: 'main', **{2 + i: f'subsdk{i}' for i in range(9)}, 12: 'sdk'}
SELF = 11   # subsdk9


def nso_header(path):
    head = open(path, 'rb').read(0x100)
    if head[:4] != b'NSO0':
        sys.exit(f'{path}: not an NSO')
    segs = [struct.unpack_from('<III', head, 0x10 + i * 0x10) for i in range(3)]
    bss = struct.unpack_from('<I', head, 0x3c)[0]
    end = max(segs[0][1] + segs[0][2], segs[1][1] + segs[1][2], segs[2][1] + segs[2][2] + bss)
    return {'segs': segs, 'flags': struct.unpack_from('<I', head, 0xC)[0], 'csizes': struct.unpack_from('<III', head, 0x60),
            'size': (end + PAGE - 1) & ~(PAGE - 1), 'build_id': head[0x40:0x60]}


def text_bytes(path, h):
    fo, mo, size = h['segs'][0]
    with open(path, 'rb') as f:
        f.seek(fo)
        raw = f.read(h['csizes'][0])
    if h['flags'] & 1:
        import lz4.block
        return lz4.block.decompress(raw, uncompressed_size=size)
    return raw


def layout(exefs, self_nso=None):
    """module index -> base relative to main, as the console places them: rtld, main, subsdk0..8, subsdk9 (ours), sdk"""
    at, out = 0, {}
    for k in [1] + list(range(2, 11)):
        p = os.path.join(exefs, MODULE_FILES[k])
        if os.path.exists(p):
            out[k] = at
            at += nso_header(p)['size']
    out[SELF] = at
    if self_nso:
        at += nso_header(self_nso)['size']
        if os.path.exists(os.path.join(exefs, 'sdk')):
            out[12] = at
    return out


# ---------------------------------------------------------------- parse
def parse(log, out):
    hooks, writes, info = [], [], []
    rx_h = re.compile(r'\[mmsp_rec\] (\d+) (\w) H (\d) rel 0x([0-9a-f]+) mod (-?\d+) 0x([0-9a-f]+) cb 0x([0-9a-f]+)')
    rx_w = re.compile(r'\[mmsp_rec\] (\d+) (\w) W 0x([0-9a-f]+) (\d) 0x([0-9a-f]+)')
    for line in open(log, errors='replace'):
        if '[mmsp_rec]' not in line:
            continue
        m = rx_h.search(line)
        if m:
            seq, ph, kind, rel, mod, off, cb = m.groups()
            hooks.append({'seq': int(seq), 'phase': ph, 'kind': int(kind), 'module': int(mod), 'offset': int(off, 16),
                          'rel': int(rel, 16), 'callback': int(cb, 16)})
            continue
        m = rx_w.search(line)
        if m:
            seq, ph, off, size, val = m.groups()
            writes.append({'seq': int(seq), 'phase': ph, 'offset': int(off, 16), 'size': int(size), 'value': int(val, 16)})
            continue
        info.append(line.split('[mmsp_rec]', 1)[1].strip())
    json.dump({'hooks': hooks, 'writes': writes, 'info': info}, open(out, 'w'), indent=1)
    ph = lambda xs, p: sum(1 for x in xs if x['phase'] == p)
    print(f'parse: {len(hooks)} hooks (E {ph(hooks, "E")}, M {ph(hooks, "M")}, R {ph(hooks, "R")}), '
          f'{len(writes)} writes (E {ph(writes, "E")}, M {ph(writes, "M")}, R {ph(writes, "R")}); {len(info)} other lines')


def load_list(path):
    d = json.load(open(path))
    seen, hooks = set(), []
    for h in d.get('hooks', []):
        if h.get('module', 1) < 0:
            print(f'  skipped: hook in no known module (kind {h["kind"]}, 0x{h["offset"]:x})')
            continue
        key = (h.get('module', 1), h['offset'])
        if key in seen:
            continue   # (installed twice: one stub)
        seen.add(key)
        hooks.append({'module': h.get('module', 1), 'offset': h['offset'], 'kind': h['kind'], 'seq': h.get('seq', 1 << 30)})
    hooks.sort(key=lambda h: (h['module'], h['offset']))
    return hooks, d.get('writes', [])


def site_writes(hooks, writes):
    """writes over a main hook site: made before the hook (exlaunch's trampoline then moves the written instruction: it
    goes into the trampoline) or after it (it overwrote exlaunch's branch: the hook is lost at run time; an error here)"""
    out = {}
    sites = {h['offset']: h for h in hooks if h['module'] == 1}
    for w in writes:
        if w.get('phase', 'E') not in ('E', 'M') or w['offset'] not in sites:
            continue
        h = sites[w['offset']]
        if w['size'] != 4:
            sys.exit(f'main+0x{w["offset"]:x}: a {w["size"]}-byte write over a hook site')
        if w.get('seq', -1) > h['seq']:
            sys.exit(f'main+0x{w["offset"]:x}: written after its hook was installed (the hook would be lost)')
        out[w['offset']] = w['value']
    return out


# ---------------------------------------------------------------- gen
def mov_imm(reg, value):
    """movz/movk of a 64-bit value into reg"""
    value &= (1 << 64) - 1
    out = [f'    movz {reg}, #0x{value & 0xffff:x}']
    for s in (16, 32, 48):
        part = (value >> s) & 0xffff
        if part:
            out.append(f'    movk {reg}, #0x{part:x}, lsl #{s}')
    return out


def sext(v, bits):
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def relocate(insn, i):
    """adrp / adr / b / bl at the site, rewritten for trampoline i (x17 free; the site's address in exl_static_site_i).
    Returns (lines, falls through to the jump back)"""
    site = f'exl_static_site_{i}'
    load_site = [f'    adrp x17, {site}', f'    ldr x17, [x17, #:lo12:{site}]']
    rd = insn & 0x1F
    if (insn & 0x9F000000) in (0x90000000, 0x10000000):   # adrp / adr
        imm = sext(((insn >> 29) & 3) | (((insn >> 5) & 0x7FFFF) << 2), 21)
        page = (insn & 0x80000000) != 0
        if page:
            imm <<= 12
        if rd == 17:
            return load_site + (['    and x17, x17, #~0xfff'] if page else []) + _add_imm('x17', imm), True
        return [f'    adrp x{rd}, {site}', f'    ldr x{rd}, [x{rd}, #:lo12:{site}]'] + \
            ([f'    and x{rd}, x{rd}, #~0xfff'] if page else []) + mov_imm('x17', imm) + [f'    add x{rd}, x{rd}, x17'], True
    if (insn & 0x7C000000) == 0x14000000:   # b / bl
        call = (insn & 0x80000000) != 0
        return load_site + _add_imm('x17', sext(insn & 0x3FFFFFF, 26) * 4) + ['    blr x17' if call else '    br x17'], call
    return None, None


def _add_imm(reg, delta):
    """reg += delta (signed) with add/sub immediates only (no other register)"""
    out, op, d = [], 'add' if delta >= 0 else 'sub', abs(delta)
    hi, lo = d >> 12, d & 0xFFF
    while hi:
        step = min(hi, 0xFFF)
        out.append(f'    {op} {reg}, {reg}, #0x{step:x}, lsl #12')
        hi -= step
    if lo:
        out.append(f'    {op} {reg}, {reg}, #0x{lo:x}')
    return out


def branch_like(insn, i):
    """b.cond / cbz / cbnz / tbz / tbnz / ldr literal at the site: rewritten for trampoline i"""
    site = f'exl_static_site_{i}'
    load_site = [f'    adrp x17, {site}', f'    ldr x17, [x17, #:lo12:{site}]']
    if (insn & 0xFF000010) == 0x54000000:   # b.cond -> b.!cond over the far jump
        delta = sext((insn >> 5) & 0x7FFFF, 19) * 4
        far = load_site + _add_imm('x17', delta) + ['    br x17']
        return [f'    .inst 0x{(0x54000000 | ((len(far) + 1) << 5) | ((insn & 0xF) ^ 1)):08x}   // b.!cond over the jump'] + far, True
    if (insn & 0x7E000000) == 0x34000000:   # cbz/cbnz -> inverted over the far jump
        delta = sext((insn >> 5) & 0x7FFFF, 19) * 4
        far = load_site + _add_imm('x17', delta) + ['    br x17']
        inv = (insn ^ 0x01000000) & ~(0x7FFFF << 5) | ((len(far) + 1) << 5)
        return [f'    .inst 0x{inv:08x}   // cb(n)z inverted over the jump'] + far, True
    if (insn & 0x7E000000) == 0x36000000:   # tbz/tbnz -> inverted over the far jump
        delta = sext((insn >> 5) & 0x3FFF, 14) * 4
        far = load_site + _add_imm('x17', delta) + ['    br x17']
        inv = (insn ^ 0x01000000) & ~(0x3FFF << 5) | ((len(far) + 1) << 5)
        return [f'    .inst 0x{inv:08x}   // tb(n)z inverted over the jump'] + far, True
    if (insn & 0x3B000000) == 0x18000000:   # ldr literal: x17 = address, then the load from it
        delta = sext((insn >> 5) & 0x7FFFF, 19) * 4
        rt, opc, v = insn & 0x1F, insn >> 30, (insn >> 26) & 1
        if v:
            r = {0: 's', 1: 'd', 2: 'q'}[opc]
            load = f'    ldr {r}{rt}, [x17]'
        else:
            load = {0: f'    ldr w{rt}, [x17]', 1: f'    ldr x{rt}, [x17]', 2: f'    ldrsw x{rt}, [x17]', 3: '    nop   // prfm'}[opc]
        return load_site + _add_imm('x17', delta) + [load], True
    return None, None


def uses_x17(insn, reg=17):
    """whether the instruction may read or write x17 (the site's branch changes it, as exlaunch's own far hooks do), or
    another register (reg: x16, which the bridge changes)"""
    if (insn & 0x1F000000) == 0x11000000: fields = (0, 5)            # add/sub immediate
    elif (insn & 0x3A000000) == 0x28000000: fields = (0, 5, 10)      # load/store pair
    elif (insn & 0x3B000000) == 0x39000000: fields = (0, 5)          # load/store, unsigned offset
    elif (insn & 0x1F800000) in (0x12800000, 0x12000000): fields = (0, 5)   # move wide / logical immediate
    else: fields = (0, 5, 16)                                         # register forms: Rd, Rn, Rm
    return any(((insn >> s) & 0x1F) == reg for s in fields)


def gen(listpath, exefs, out):
    hooks, writes = load_list(listpath)
    over = site_writes(hooks, writes)
    texts = {}
    lines = ['// Generated by tools/static_hooks_rec.py: do not edit.', '    .hidden __module_start', '']
    for i, h in enumerate(hooks):
        mod, off, kind = h['module'], h['offset'], h['kind']
        if mod not in texts:
            p = os.path.join(exefs, MODULE_FILES[mod])
            texts[mod] = text_bytes(p, nso_header(p))
        insn = struct.unpack_from('<I', texts[mod], off)[0]
        if mod == 1 and off in over:
            insn = over[off]   # (written before the hook: the trampoline runs the written instruction)
        site = f'exl_static_site_{i}'
        tag = f'{MODULE_FILES[mod]}+0x{off:x}'
        # the trampoline: the instruction (rewritten when pc-relative), then back to site + 4
        body, falls = branch_like(insn, i)
        if body is None:
            if (insn & 0x9F000000) in (0x90000000, 0x10000000) or (insn & 0x7C000000) == 0x14000000:
                body, falls = relocate(insn, i)
            else:
                if uses_x17(insn):
                    sys.exit(f'{tag}: 0x{insn:08x} uses x17, which the site\'s branch changes')
                if uses_x17(insn, 16):
                    sys.exit(f'{tag}: 0x{insn:08x} uses x16, which a bridge to the stub changes')
                body, falls = [f'    .inst 0x{insn:08x}'], True
        tramp = [f'exl_static_tramp_{i}:   // {tag}, kind {kind}'] + body
        if falls:
            tramp += [f'    adrp x17, {site}', f'    ldr x17, [x17, #:lo12:{site}]', '    add x17, x17, #4', '    br x17']
        cb = f'exl_static_cb_{i}'
        if kind <= 1:
            disp = [f'    .global exl_static_dispatch_{i}', f'    .hidden exl_static_dispatch_{i}', f'exl_static_dispatch_{i}:',
                    f'    adrp x17, {cb}', f'    ldr x17, [x17, #:lo12:{cb}]',
                    f'    cbz x17, exl_static_tramp_{i}', '    br x17']
        else:
            impl = 'exl_static_inline_impl' if kind == 2 else 'exl_static_inline_float_impl'
            disp = [f'    .global exl_static_dispatch_{i}', f'    .hidden exl_static_dispatch_{i}', f'exl_static_dispatch_{i}:',
                    '    stur x30, [sp, #-0x10]',
                    f'    adrp x17, {cb}', f'    ldr x17, [x17, #:lo12:{cb}]',
                    '    cbz x17, 1f', f'    bl {impl}', '1:',
                    '    ldur x30, [sp, #-0x10]', f'    b exl_static_tramp_{i}']
        lines += [f'    .section .text.exl_static.h{i}, "ax", %progbits', '    .balign 4'] + disp + tramp + ['']
    # the one door from main (see ips): x17 is the hook's number. Branches only: nothing here waits for relocations
    lines += ['    .section .text.exl_static.gate, "ax", %progbits', '    .balign 4', '    .global exl_static_gate', 'exl_static_gate:',
              *(GATE_TRACE if os.environ.get('MMSP_HOOKTRACE') else []),
              '    adr x16, 1f', '    add x16, x16, x17, lsl #2', '    br x16', '1:']
    lines += [f'    b exl_static_dispatch_{i}' for i in range(len(hooks))] + ['']
    lines += [INLINE_IMPL, '    .section .data.exl_static, "aw", %progbits', '    .balign 8']
    for i in range(len(hooks)):
        lines += [f'exl_static_cb_{i}: .quad 0', f'exl_static_site_{i}: .quad 0']
    lines += ['', '    .global exl_static_hook_count', '    .hidden exl_static_hook_count', 'exl_static_hook_count:',
              f'    .quad {len(hooks)}', '    .global exl_static_hooks', '    .hidden exl_static_hooks', 'exl_static_hooks:']
    for i, h in enumerate(hooks):   # module, offset, trampoline, callback slot, site slot, kind
        lines += [f'    .quad {h["module"]}, 0x{h["offset"]:x}, exl_static_tramp_{i}, exl_static_cb_{i}, exl_static_site_{i}, {h["kind"]}']
    dist = layout(exefs)[SELF]
    data_start = nso_header(os.path.join(exefs, 'main'))['segs'][2][1]
    lines += ['', '    .global exl_static_main_data_start', '    .hidden exl_static_main_data_start', 'exl_static_main_data_start:',
              f'    .quad 0x{data_start:x}   // writes from here on (data, bss) are made at run time, not by the .ips32']
    lines += ['', '    .global exl_static_main_ptr', '    .hidden exl_static_main_ptr', 'exl_static_main_ptr:',
              f'    .quad __module_start - 0x{dist:x}   // main, at the console distance from subsdk9', '']
    open(out, 'w').write('\n'.join(lines) + '\n')
    kinds = [sum(1 for h in hooks if h['kind'] == k) for k in range(4)]
    print(f'gen: {len(hooks)} hooks (trampoline {kinds[0]}, replace {kinds[1]}, inline {kinds[2]}, inline+floats {kinds[3]}), '
          f'subsdk9 at main+0x{dist:x}')


# MMSP_HOOKTRACE=1: each hook's first calls (since the last song began to load) are told to exl_static_trace, all registers kept
_RP = [(a, a + 1) for a in range(0, 18, 2)]
GATE_TRACE = (['    stp x0, x1, [sp, #-0x10]!', '    adrp x0, exl_static_trace_count', '    add x0, x0, #:lo12:exl_static_trace_count',
               '    ldrb w1, [x0, x17]', '    sub w1, w1, #3', '    tbnz w1, #31, 2f', '    ldp x0, x1, [sp], #0x10', '    b 3f', '2:',
               '    ldp x0, x1, [sp], #0x10', '    sub sp, sp, #0x260']
              + [f'    stp x{a}, x{b}, [sp, #0x{a * 8:x}]' for a, b in _RP] + ['    mrs x16, nzcv', '    stp x18, x16, [sp, #0x90]', '    stp x29, x30, [sp, #0xa0]']
              + [f'    stp q{a}, q{a + 1}, [sp, #0x{0xc0 + k * 0x20:x}]' for k, a in enumerate([0, 2, 4, 6, 16, 18, 20, 22, 24, 26, 28, 30])]
              + ['    mov x3, x1', '    mov x2, x0', '    mov x1, x30', '    mov w0, w17', '    bl exl_static_trace']
              + [f'    ldp q{a}, q{a + 1}, [sp, #0x{0xc0 + k * 0x20:x}]' for k, a in enumerate([0, 2, 4, 6, 16, 18, 20, 22, 24, 26, 28, 30])]
              + ['    ldp x29, x30, [sp, #0xa0]', '    ldp x18, x16, [sp, #0x90]', '    msr nzcv, x16'] + [f'    ldp x{a}, x{b}, [sp, #0x{a * 8:x}]' for a, b in _RP]
              + ['    add sp, sp, #0x260', '3:'])

INLINE_IMPL = r'''
// exlaunch's InlineCtx on the stack: x0..x29 at 0x00..0xe8, lr at 0xf0 (the dispatch stub stored it at sp - 0x10);
// InlineFloatCtx: the same, then q0..q31 at 0x100..0x2f0. x17: the callback.
    .section .text.exl_static.inline, "ax", %progbits
    .balign 4
.macro gp_save
    stp x0, x1, [sp, #0x00]
    stp x2, x3, [sp, #0x10]
    stp x4, x5, [sp, #0x20]
    stp x6, x7, [sp, #0x30]
    stp x8, x9, [sp, #0x40]
    stp x10, x11, [sp, #0x50]
    stp x12, x13, [sp, #0x60]
    stp x14, x15, [sp, #0x70]
    stp x16, x17, [sp, #0x80]
    stp x18, x19, [sp, #0x90]
    stp x20, x21, [sp, #0xA0]
    stp x22, x23, [sp, #0xB0]
    stp x24, x25, [sp, #0xC0]
    stp x26, x27, [sp, #0xD0]
    stp x28, x29, [sp, #0xE0]
.endm
.macro gp_load
    ldp x0, x1, [sp, #0x00]
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x16, x17, [sp, #0x80]
    ldp x18, x19, [sp, #0x90]
    ldp x20, x21, [sp, #0xA0]
    ldp x22, x23, [sp, #0xB0]
    ldp x24, x25, [sp, #0xC0]
    ldp x26, x27, [sp, #0xD0]
    ldp x28, x29, [sp, #0xE0]
.endm
exl_static_inline_impl:
    sub sp, sp, #0x100
    gp_save
    mov x19, x30
    mov x0, sp
    blr x17
    mov x30, x19
    gp_load
    add sp, sp, #0x100
    ret
exl_static_inline_float_impl:
    // the stub's lr is at the caller's sp - 0x10; here the context is 0x300 long, so it is moved to 0xf0 and back
    sub sp, sp, #0x300
    gp_save
    stp q0, q1, [sp, #0x100]
    stp q2, q3, [sp, #0x120]
    stp q4, q5, [sp, #0x140]
    stp q6, q7, [sp, #0x160]
    stp q8, q9, [sp, #0x180]
    stp q10, q11, [sp, #0x1A0]
    stp q12, q13, [sp, #0x1C0]
    stp q14, q15, [sp, #0x1E0]
    stp q16, q17, [sp, #0x200]
    stp q18, q19, [sp, #0x220]
    stp q20, q21, [sp, #0x240]
    stp q22, q23, [sp, #0x260]
    stp q24, q25, [sp, #0x280]
    stp q26, q27, [sp, #0x2A0]
    stp q28, q29, [sp, #0x2C0]
    stp q30, q31, [sp, #0x2E0]
    ldr x16, [sp, #0x2F0]
    str x16, [sp, #0xF0]
    mov x19, x30
    mov x0, sp
    blr x17
    mov x30, x19
    ldr x16, [sp, #0xF0]
    str x16, [sp, #0x2F0]
    ldp q0, q1, [sp, #0x100]
    ldp q2, q3, [sp, #0x120]
    ldp q4, q5, [sp, #0x140]
    ldp q6, q7, [sp, #0x160]
    ldp q8, q9, [sp, #0x180]
    ldp q10, q11, [sp, #0x1A0]
    ldp q12, q13, [sp, #0x1C0]
    ldp q14, q15, [sp, #0x1E0]
    ldp q16, q17, [sp, #0x200]
    ldp q18, q19, [sp, #0x220]
    ldp q20, q21, [sp, #0x240]
    ldp q22, q23, [sp, #0x260]
    ldp q24, q25, [sp, #0x280]
    ldp q26, q27, [sp, #0x2A0]
    ldp q28, q29, [sp, #0x2C0]
    ldp q30, q31, [sp, #0x2E0]
    gp_load
    add sp, sp, #0x300
    ret
'''


# ---------------------------------------------------------------- ips
def gaps(text):
    """12-byte runs of zero words right after a ret or an unconditional b (padding between functions)"""
    out, z, n, i = [], b'\0' * 4, len(text), 4
    while i < n - 12:
        if text[i:i + 4] == z:
            j = i
            while j < n and text[j:j + 4] == z:
                j += 4
            prev = struct.unpack_from('<I', text, i - 4)[0]
            if prev == 0xD65F03C0 or (prev & 0xFC000000) == 0x14000000:
                for k in range(i, j - 8, 12):
                    out.append(k)
            i = j
        else:
            i += 4
    return out


def ips(listpath, exefs, elf, self_nso, outdir):
    hooks, writes = load_list(listpath)
    over = site_writes(hooks, writes)
    lay = layout(exefs, self_nso)
    syms = {}
    for l in subprocess.run([NM, elf], check=True, capture_output=True, text=True).stdout.splitlines():
        p = l.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    per_mod = {}   # module -> [(offset, bytes)]
    free = {}
    gate = {}   # module -> where its bridge is
    sites = set()
    for i, h in enumerate(hooks):
        mod, off = h['module'], h['offset']
        if mod not in lay:
            sys.exit(f'{MODULE_FILES[mod]}: not in the layout')
        if mod not in free:
            p = os.path.join(exefs, MODULE_FILES[mod])
            free[mod] = (text_bytes(p, nso_header(p)), gaps(text_bytes(p, nso_header(p))), set())
        text, gl, used = free[mod]
        target = lay[SELF] + syms[f'exl_static_dispatch_{i}'] - lay[mod]   # the stub, from the module's base
        delta = target - off
        rec = per_mod.setdefault(mod, [])
        if not -(1 << 27) <= delta < (1 << 27):
            cand = [g for g in gl if g not in used and abs(g - off) < (1 << 27)]
            if not cand:
                sys.exit(f'{MODULE_FILES[mod]}+0x{off:x}: no padding within branch range for a bridge')
            g = min(cand, key=lambda g: abs(g - off))
            used.add(g)
            # One bridge for the whole module: nx2-flow takes no more than 64 branches from main to a merged module such as
            # subsdk9 (runtime/whole.c, xmod_slots; "no veneer room" in its log), and there are 158 hooks (2026-12-24). So each
            # hook's piece of padding only says its number and goes to the bridge: movz w17, #i; b bridge
            if mod not in gate:
                door = min((c for c in cand if c != g), key=lambda c: abs(c - off))
                used.add(door)
                gate[mod] = door
                to = lay[SELF] + syms['exl_static_gate'] - lay[mod]
                page = (to >> 12) - (door >> 12)
                if not -(1 << 20) <= page < (1 << 20):
                    sys.exit(f'{MODULE_FILES[mod]}+0x{off:x}: the gate is out of adrp range')
                # x16, as miku_mod's: nx2-flow finds main's bridges by adrp x16 / add x16 / br x16 and sends them to the module
                # where its loader put it (runtime/whole.c, "cross-module static-hook branch")
                adrp = 0x90000010 | ((page & 3) << 29) | (((page >> 2) & 0x7FFFF) << 5)   # adrp x16
                add = 0x91000210 | ((to & 0xFFF) << 10)                                   # add x16, x16, #lo12
                rec.append((door, struct.pack('<III', adrp, add, 0xD61F0200)))            # br x16
            if abs(gate[mod] - g) >= (1 << 27):
                sys.exit(f'{MODULE_FILES[mod]}+0x{off:x}: the bridge is out of branch range')
            rec.append((g, struct.pack('<II', 0x52800011 | i << 5, 0x14000000 | (((gate[mod] - g - 4) >> 2) & 0x3FFFFFF))))
            delta = g - off
        rec.append((off, struct.pack('<I', 0x14000000 | ((delta >> 2) & 0x3FFFFFF))))
        sites.add((mod, off))
    late = [w for w in writes if w.get('phase', 'E') not in ('E', 'M')]
    made = {}
    data_start = nso_header(os.path.join(exefs, 'main'))['segs'][2][1]
    at_run = 0
    for w in writes:
        if w.get('phase', 'E') not in ('E', 'M'):
            continue
        if w['offset'] >= data_start:
            at_run += 1   # (data or bss: writable, static_hooks.cpp makes it as MMSP runs)
            continue
        if (1, w['offset']) in sites and w['offset'] in over:
            continue   # (in the hook's trampoline, gen)
        for k in range(0, w['size'], 4) if w['size'] >= 4 else [0]:
            if (1, (w['offset'] + k) & ~3) in sites:
                sys.exit(f'write at main+0x{w["offset"]:x} over a hook site')
        made[w['offset']] = w   # (the last write at an offset wins, as at run time)
    for w in made.values():
        per_mod.setdefault(1, []).append((w['offset'], w['value'].to_bytes(w['size'], 'little')))
    os.makedirs(outdir, exist_ok=True)
    for mod, recs in sorted(per_mod.items()):
        h = nso_header(os.path.join(exefs, MODULE_FILES[mod]))
        data = b'IPS32' + b''.join(struct.pack('>IH', o + 0x100, len(d)) + d for o, d in sorted(recs)) + b'EEOF'
        bid = h['build_id'].rstrip(b'\0')
        if len(bid) < 16: bid = h['build_id'][:16]
        path = os.path.join(outdir, bid.hex().upper() + '.ips')
        open(path, 'wb').write(data)
        print(f'ips: {MODULE_FILES[mod]}: {len(recs)} records -> {path}')
    if at_run:
        print(f'ips: {at_run} writes into main\'s data/bss: made at run time (static_hooks.cpp)')
    if late:
        print(f'ips: {len(late)} writes made while the game runs (phase R) left out: they need a hook of their own')


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == 'parse': parse(*a[1:])
    elif len(a) == 4 and a[0] == 'gen': gen(*a[1:])
    elif len(a) == 6 and a[0] == 'ips': ips(*a[1:])
    else: sys.exit(__doc__)
