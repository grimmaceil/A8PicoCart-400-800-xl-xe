#!/usr/bin/env python3
"""Builds the 400/800 ATR mode test disks around atrtest.asm.

  python mkatrtest.py <mads.exe> <outdir>

Writes atrtest-sd.atr (720 x 128), atrtest-ed.atr (1040 x 128) and
atrtest-dd.atr (720 x 256, sectors 1-3 of 128 bytes). Sectors after the boot
program hold a pattern atrtest.asm checks: byte i of sector s is
(s_lo + $55 * s_hi + 7i) & $FF.
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

FORMATS = {
    'sd': (720, 128),
    'ed': (1040, 128),
    'dd': (720, 256),
}


def pattern(sec, size):
    start = (sec + 0x55 * (sec >> 8)) & 0xFF
    return bytes((start + 7 * i) & 0xFF for i in range(size))


def sec_size(sec, size):
    return 128 if sec <= 3 else size


def assemble(mads, outdir):
    obj = os.path.join(outdir, 'atrtest.obj')
    lab = os.path.join(outdir, 'atrtest.lab')
    subprocess.run([mads, os.path.join(HERE, 'atrtest.asm'), '-o:' + obj, '-t:' + lab],
                   check=True, stdout=subprocess.DEVNULL)
    labels = {}
    for line in open(lab):
        parts = line.split()
        if len(parts) == 3 and parts[0] == '00':
            labels[parts[2]] = int(parts[1], 16)
    return bytearray(open(obj, 'rb').read()), labels


def build(mads, outdir):
    os.makedirs(outdir, exist_ok=True)
    prog, labels = assemble(mads, outdir)
    base = 0x0700
    nboot = prog[1]
    assert nboot * 128 >= len(prog), (nboot, len(prog))
    out = {}
    for name, (count, size) in FORMATS.items():
        p = bytearray(prog)

        def poke(label, value):
            off = labels[label] - base
            p[off] = value & 0xFF
            p[off + 1] = value >> 8

        poke('MAX_SECTOR', count)
        poke('WRITE_SECTOR', count - 20)
        poke('SECTOR_SIZE', size)
        p += bytes(nboot * 128 - len(p))
        data = bytearray()
        for sec in range(1, count + 1):
            n = sec_size(sec, size)
            if sec <= nboot:
                chunk = p[(sec - 1) * 128:sec * 128]
                data += chunk + bytes(n - 128)	# the OS boot reads 128 bytes of each
            else:
                data += pattern(sec, n)
        paras = len(data) // 16
        header = bytes([0x96, 0x02, paras & 0xFF, (paras >> 8) & 0xFF, size & 0xFF, size >> 8,
                        (paras >> 16) & 0xFF]) + bytes(9)
        path = os.path.join(outdir, 'atrtest-%s.atr' % name)
        open(path, 'wb').write(header + data)
        out[name] = path
    return out, labels


if __name__ == '__main__':
    paths, labels = build(sys.argv[1], sys.argv[2])
    for k, v in paths.items():
        print(k, v)
    print('FINISHED = $%04X' % labels['FINISHED'])
