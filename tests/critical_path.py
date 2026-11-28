#!/usr/bin/env python3
"""
Static timing check for the cartridge emulation loops.

For each emulation function in an objdump -d disassembly, find the PHI2
poll loop (ldr rX,[rS,#4]; tst rX,rM; b<cond> back to the ldr) and walk
every path from its exit to the first store to SIO GPIO_OUT_XOR ([rS,#28],
the data bus write in gpio_put_masked) or a return to the poll. Reports the
worst-case cycles from "PHI2 seen" to "data on the bus" with a Cortex-M0+
model: 1 cycle per instruction, +1 for loads/stores to RAM, +1 for a taken
branch, ldr/str to the SIO base register (single-cycle IOPORT) 1 cycle.

Usage: critical_path.py base.dis new.dis name[:suffix] ...
Compares name in base.dis with name+suffix in new.dis; exits 1 if any new
path is slower than the base.
"""
import re
import sys

LINE = re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$')


def load(path, name):
    lines = open(path).read().splitlines()
    out, on = [], False
    for l in lines:
        if l.endswith(f'<{name}>:'):
            on = True
            continue
        if on and not l.strip():
            break
        if on:
            m = LINE.match(l)
            if m:
                out.append((int(m[1], 16), m[2], m[3].split('@')[0].strip()))
    return out


def sio_base_regs(insns):
    # registers loaded with 0xd0000000 as "movs rX,#208; lsls rX,rX,#24"
    regs = set()
    for i, (a, op, args) in enumerate(insns):
        if op == 'movs' and args.endswith('#208') and i + 1 < len(insns):
            r = args.split(',')[0]
            n = insns[i + 1]
            if n[1] == 'lsls' and n[2].replace(' ', '') == f'{r},{r},#24':
                regs.add(r)
    return regs


def cost(op, args, sio):
    base = args.split('[')[1].split(',')[0].split(']')[0].strip() if '[' in args else None
    if op.startswith(('ldr', 'str')):
        return 1 if base in sio else 2
    return 1


def target(args):
    m = re.match(r'([0-9a-f]+)', args)
    return int(m[1], 16) if m else None


def analyse(insns):
    sio = sio_base_regs(insns)
    idx = {a: i for i, (a, _, _) in enumerate(insns)}
    polls = []
    for i in range(len(insns) - 2):
        a, op, args = insns[i]
        if op == 'ldr' and re.search(r'\[r\d+, #4\]', args) and insns[i + 1][1] == 'tst' \
                and insns[i + 2][1] in ('beq.n', 'beq') and target(insns[i + 2][2]) == a:
            polls.append(i + 3)          # first instruction after "PHI2 high" seen
        # 400/800 variants: SysTick delay loop "ldr rX,[rT,#8] ... bcc back";
        # the bus sample follows it
        if op in ('bcc.n', 'bcc') and target(args) in idx:
            j = idx[target(args)]
            if any(re.search(r'\[r\d+, #8\]', insns[k][2]) for k in range(j, i)):
                polls.append(i + 1)
    results = []
    for start in polls:
        worst = 0
        stack = [(start, 0, frozenset())]
        while stack:
            i, c, seen = stack.pop()
            if i >= len(insns) or i in seen or c > 200:
                continue
            a, op, args = insns[i]
            if op.startswith('str') and re.search(r'#28\]', args):
                worst = max(worst, c + cost(op, args, sio))
                continue
            seen = seen | {i}
            if op.startswith('b') and op not in ('bics', 'bl', 'blx', 'bx'):
                t = target(args)
                if t in idx:
                    stack.append((idx[t], c + 2, seen))
                if op not in ('b.n', 'b', 'b.w'):
                    stack.append((i + 1, c + 1, seen))
                continue
            if op.startswith('pop') or op in ('bx', 'bl', 'blx'):
                continue
            # a nested PHI2 wait loop ends this path (data already out or not a read)
            if op == 'ldr' and re.search(r'\[r\d+, #4\]', args) and i + 2 < len(insns) \
                    and insns[i + 1][1] == 'tst' and target(insns[i + 2][2]) == a:
                continue
            stack.append((i + 1, c + cost(op, args, sio), seen))
        results.append(worst)
    return results


def main():
    base, new = sys.argv[1], sys.argv[2]
    slower = False
    for spec in sys.argv[3:]:
        name, _, suffix = spec.partition(':')
        b = analyse(load(base, name))
        n = analyse(load(new, name + suffix))
        bw = max(b) if b else 0
        nw = max(n) if n else 0
        flag = 'OK  ' if nw <= bw else 'SLOW'
        if nw > bw:
            slower = True
        print(f'{flag} {name + suffix:32s} PHI2->data worst {bw:3d} -> {nw:3d} cycles   per poll {b} -> {n}')
    sys.exit(1 if slower else 0)


if __name__ == '__main__':
    main()
