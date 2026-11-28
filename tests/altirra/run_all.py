#!/usr/bin/env python3
"""400/800 ATR mode in Altirra: the boot ROM's 6502 code (init, the SIO trap,
the RESET hook) against the real 400/800 OS ROMs, with the cartridge modelled
(a8pc400.atdevice.in). Not in the repository: the OS ROMs and Altirra.

  python run_all.py --rom build/A8PicoCart.rom --osdir DIR [--only NAME] [--games DIR]

--osdir holds the four 400/800 OS ROMs, found by CRC32 (any file names).
Altirra comes from $ALTIRRA (default: see run_altirra.py), MADS from $MADS.

The test disk (atrtest.asm) runs its checks twice, the second time after a
warm start (RESET), and reports through page 6; see atrtest.asm. The "menu"
runs start from the menu instead (the model answers its commands with a
directory of one ATR) and press RETURN: on an 800 the menu must take the
400/800 path and boot the test disk; so must an 800XL (if --osdir also holds
the XL OS rev. 2 or 3), which also runs the test disks with the XL OS: every
machine uses the SIO trap. --games
adds boot disks of your own (*.atr in DIR): each runs for 25 seconds and
passes if every D1: command the trap handled succeeded (a few programs read
missing sectors on purpose) and leaves a picture of the screen in the run's
directory.
"""
import argparse
import glob
import os
import re
import shutil
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mkatrtest  # noqa: E402
import run_altirra  # noqa: E402

MADS = os.environ.get('MADS', 'mads')	# MADS 2.1.9: on PATH, or set MADS

OS_CRC = {
    0xC1B3BB02: ('osa', 'OS-A NTSC'),
    0x72B3FED4: ('osa', 'OS-A PAL'),
    0x0E86D61D: ('osb', 'OS-B NTSC'),
    0x0C913DFC: ('osb', 'OS-B PAL'),
}
XL_OS_CRC = (0x1F9CD270, 0x29F133F7)	# XL/XE OS rev. 2, rev. 3


def find_os(osdir):
    found = {}
    for path in glob.glob(os.path.join(osdir, '*')):
        if os.path.isfile(path) and os.path.getsize(path) in (10240, 16384):
            crc = zlib.crc32(open(path, 'rb').read())
            if crc in OS_CRC:
                found[OS_CRC[crc][1]] = (path, OS_CRC[crc][0])
            if crc in XL_OS_CRC:
                found['XL OS'] = (path, 'xl')
    return found


def rom_labels(rom):
    labels = {}
    lab = os.path.splitext(rom)[0] + '.lab'
    for line in open(lab):
        parts = line.split()
        if len(parts) == 3 and parts[0] == '00':
            labels[parts[2]] = int(parts[1], 16)
    return labels


def option_held_rom(rom, d):
    """A copy of the ROM whose start-up stub reads 0 for CONSOL (OPTION held;
    a debugger breakpoint there runs its commands too late), with its labels."""
    os.makedirs(d, exist_ok=True)
    lab = rom_labels(rom)
    data = bytearray(open(rom, 'rb').read())
    at = lab['ATRSTUBSTART'] - 0xA000 + lab['ATRRAMSTUB.OPTKEY'] - 3 - lab['ATRRAMSTUB']
    assert data[at:at + 3] == b'\xAD\x1F\xD0', 'lda CONSOL not before ATRRAMSTUB.OPTKEY'
    data[at:at + 3] = b'\xA9\x00\xEA'	# lda #0, nop
    out = os.path.join(d, 'option-held.rom')
    open(out, 'wb').write(data)
    shutil.copy(os.path.splitext(rom)[0] + '.lab', os.path.splitext(out)[0] + '.lab')
    return out


def fake_basic(path):
    """An 8K cartridge standing in for BASIC (none is distributed with the
    tests): its start, $A000, is a JMP to itself; init an RTS at $BFF0; flags
    $05 (boot the disk, then start the cartridge), as Atari BASIC's."""
    data = bytearray(b'\xFF' * 8192)
    data[0:3] = b'\x4C\x00\xA0'
    data[0x1FF0] = 0x60
    data[0x1FFA:0x2000] = bytes([0x00, 0xA0, 0x00, 0x05, 0xF0, 0xBF])
    open(path, 'wb').write(data)
    return path


def check_basic_started(r):
    """A run that should end in BASIC after the boot (done_cond BASIC_STARTED)."""
    p = [] if r['state'] == 'done' else ['BASIC never started (%s)' % r['state']]
    m, res = r['mem'], r['res']
    if m is not None and res is not None:
        for what, got, exp in (('TRAMSZ', m[0x06], 1), ('RAMTOP', m[0x6A], 0xA0),
                               ('DOSINI calls', res[24], 1), ('test disk passes', res[3], 0)):
            if got != exp:
                p.append('%s: $%02X, want $%02X' % (what, got, exp))
    if not r['commands'] or r['missed']:
        p.append('%d D1: commands through the trap, %d past it' % (len(r['commands']), r['missed']))
    return p


# in a cartridge's ROM once the boot's DOSINI has run (the boot clears page 6,
# which held the start-up stub)
BASIC_STARTED = 'pc>=$A000 and pc<$C000 and db($0600)=0 and db($0618)!=0'


def menu_commands(log):
    """Commands the menu sent through wait_for_cart (the trace's "? @a+$C0000")."""
    out = []
    for line in log.splitlines():
        if line.startswith('@a+$C0000 = ') and '($' in line:
            out.append(int(line.rsplit('($', 1)[1][:-1], 16) & 0xFF)
    return out


def menu_cmds(rom):
    lab = rom_labels(rom)
    return ['bp -n $%04X "f 2fc L1 0c"' % lab['START.MAIN_LOOP'],	# RETURN on the first item
            # every command, where wait_for_cart and wait_for_cart_p meet (A = command)
            'bp -n $%04X "? @a+$C0000"' % lab.get('WFC_GO', lab['WAIT_FOR_CART'])]


def check_testdisk(r, fmt, mem):
    """Problems with a test disk run, [] if none."""
    res = r['res']
    if r['state'] != 'done' or res is None:
        return ['did not finish (%s)' % r['state']]
    p = []
    if r['missed']:
        p.append('%d D1: commands went to the real SIO bus, past the trap' % r['missed'])
    want = lambda what, got, exp: p.append('%s: $%02X, want $%02X' % (what, got, exp)) if got != exp else None
    if bytes(res[0:3]) != b'ATR':
        p.append('pass 1 did not finish')
    want('passes', res[3], 2)
    want('pass 1 failures', res[4], 0)
    want('pass 2 failures', res[5], 0)
    if res[4] or res[5]:
        p.append('failure codes %s / %s' % (res[32:32 + res[4]].hex(' '), res[64:64 + res[5]].hex(' ')))
    ramtop = {'16K': 0x40, '32K': 0x80, '40K': 0xA0, '48K': 0xC0}[mem]
    want('RAMTOP', res[6], ramtop)
    want('RAMSIZ', res[7], ramtop)
    want('$A000 is RAM', res[28], 1 if mem == '48K' else 0)
    stat0 = {'sd': 0, 'ed': 0x80, 'dd': 0x20}[fmt]
    want('status byte 0', res[8], stat0)
    count, size = mkatrtest.FORMATS[fmt]
    percom = run_altirra.percom(count, size)
    if list(res[12:20]) != percom:
        p.append('PERCOM %s, want %s' % (res[12:20].hex(' '), bytes(percom).hex(' ')))
    want('DOSINI calls', res[24], 2)
    want('D2: status', res[25], 0x8A)
    want('sector 0', res[26], 0x8B)
    want('sector max+1', res[27], 0x8B)
    return p


def check_game(r):
    if r['state'] not in ('done', 'frames', 'timeout (wall clock)'):
        return ['did not run to the end (%s) %s' % (r['state'], r.get('dialogs', ''))]
    # (a program that turns the VBI off never reaches the frame count: the
    # wall clock stops it, and the screenshot shows what it was doing)
    if not r['commands']:
        return ['no D1: commands reached the cartridge']
    if r['missed']:
        return ['%d D1: commands went to the real SIO bus, past the trap' % r['missed']]
    bad = [c for c in r['commands'] if c[2] != 1]
    if bad:
        return ['%d of %d D1: commands failed, first: cmd $%02X sector %d -> $%02X'
                % (len(bad), len(r['commands']), *bad[0])]
    return []


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rom', required=True)
    ap.add_argument('--osdir', default=os.path.join(HERE, 'roms'),
                    help='folder with your own OS ROMs, found by CRC (default: tests/altirra/roms, see its README)')
    ap.add_argument('--games')
    ap.add_argument('--only')
    ap.add_argument('--out', default=None)
    a = ap.parse_args()
    out = a.out or tempfile.mkdtemp(prefix='a8pc400-runs-')
    oses = find_os(a.osdir)
    missing = [n for _, n in OS_CRC.values() if n not in oses]
    if missing:
        print('missing OS ROMs (skipped):', ', '.join(missing))
    disks, labels = mkatrtest.build(MADS, out)
    done = labels['FINISHED']

    cases = []
    for osname in sorted(n for n in oses if n != 'XL OS'):
        pal = 'PAL' in osname
        for fmt in ('sd', 'ed', 'dd'):
            cases.append(('%s %s 48K' % (osname, fmt), osname, fmt, '48K', pal))
        if osname == 'OS-B NTSC' or osname == 'OS-A NTSC':
            for mem in ('16K', '32K', '40K'):
                cases.append(('%s sd %s' % (osname, mem), osname, 'sd', mem, pal))
    if 'XL OS' in oses:	# an 800XL, 64K, OPTION not held: the cart turns BASIC off, RAM at $A000
        for fmt in ('sd', 'ed', 'dd'):
            cases.append(('800XL XL OS %s' % fmt, 'XL OS', fmt, '48K', False))
    games = sorted(glob.glob(os.path.join(a.games, '*.atr'))) if a.games else []

    fails = 0
    # the menu: an 800 boots the test disk through the 400/800 path
    for osname in ('OS-B NTSC', 'OS-A NTSC'):
        name = 'menu %s sd 48K' % osname
        if osname not in oses or (a.only and a.only not in name):
            continue
        path, ostype = oses[osname]
        d = os.path.join(out, name.replace(' ', '_'))
        r = run_altirra.run(a.rom, path, ostype, disks['sd'], done=done, frames=4000, timeout=200, keep=d,
                            menu=True, extra_cmds=menu_cmds(a.rom))
        p = check_testdisk(r, 'sd', '48K')
        cmds = menu_commands(r['log'])
        if 0x00 not in cmds or 0x24 not in cmds[cmds.index(0x00):] or 0x10 in cmds:
            p.append('menu commands %s: want open ($00), then mount 400/800 ($24), no $10'
                     % ' '.join('$%02X' % c for c in cmds))
        print('%-28s %s  (menu commands %s; %d D1: commands)' % (name, 'PASS' if not p else 'FAIL',
              ' '.join('$%02X' % c for c in cmds), len(r['commands'])))
        for x in p:
            print('    ' + x)
        fails += bool(p)
    # the menu on an XL/XE: the XL/XE path, unchanged
    name = 'menu 800XL XL OS'
    if 'XL OS' in oses and not (a.only and a.only not in name):
        path, ostype = oses['XL OS']
        d = os.path.join(out, name.replace(' ', '_'))
        # BASIC on at power-on (OPTION not held): the ATR start-up stub must
        # turn it off (PORTB bit 1, BASICF), or the test disk finds no RAM at
        # $A000 and its RESET pass ends in BASIC
        r = run_altirra.run(a.rom, path, 'xl', disks['sd'], mem='64K', done=done, frames=6000, timeout=300,
                            keep=d, menu=True, hardware='800xl', basic=True, extra_cmds=menu_cmds(a.rom))
        p = check_testdisk(r, 'sd', '48K')
        cmds = menu_commands(r['log'])
        if 0x00 not in cmds or 0x24 not in cmds[cmds.index(0x00):] or 0x10 in cmds:
            p.append('menu commands %s: want open ($00), then mount ($24), no $10 (the old XL/XE path)'
                     % ' '.join('$%02X' % c for c in cmds))
        print('%-28s %s  (menu commands %s; %d D1: commands)' % (name, 'PASS' if not p else 'FAIL',
              ' '.join('$%02X' % c for c in cmds), len(r['commands'])))
        for x in p:
            print('    ' + x)
        fails += bool(p)

    # an XL/XE with OPTION held as the ATR starts: BASIC stays on, and the OS
    # starts it after the boot (the test disk's DOSVEC never runs)
    name = '800XL XL OS OPTION held'
    if 'XL OS' in oses and not (a.only and a.only not in name):
        path, ostype = oses['XL OS']
        d = os.path.join(out, name.replace(' ', '_'))
        r = run_altirra.run(option_held_rom(a.rom, d), path, 'xl', disks['sd'], mem='64K', frames=3000,
                            timeout=200, keep=d, hardware='800xl', basic=True, done_cond=BASIC_STARTED)
        p = check_basic_started(r)
        if r['mem'] is not None and r['mem'][0x3F8] != 0:
            p.append('BASICF: $%02X, want $00' % r['mem'][0x3F8])
        print('%-28s %s  (%d D1: commands)' % (name, 'PASS' if not p else 'FAIL', len(r['commands'])))
        for x in p:
            print('    ' + x)
        fails += bool(p)

    # a 400/800 with a BASIC image in the cart's /BASIC-ROM: with OPTION held
    # the cart shows it at $A000, and the OS starts it after the boot; with
    # OPTION up, or OPTION held and no image, the disk boots as before
    for name, held, basic_img in (('800 OS-B BASIC-ROM OPTION held', True, True),
                                  ('800 OS-B BASIC-ROM OPTION up', False, True),
                                  ('800 OS-B no BASIC-ROM OPTION held', True, False)):
        if 'OS-B NTSC' not in oses or (a.only and a.only not in name):
            continue
        path, ostype = oses['OS-B NTSC']
        d = os.path.join(out, name.replace(' ', '_'))
        os.makedirs(d, exist_ok=True)
        rom = option_held_rom(a.rom, d) if held else a.rom
        img = fake_basic(os.path.join(d, 'fake-basic.rom')) if basic_img else None
        if held and basic_img:
            r = run_altirra.run(rom, path, ostype, disks['sd'], frames=3000, timeout=150, keep=d,
                                basic_rom=img, done_cond=BASIC_STARTED)
            p = check_basic_started(r)
        else:
            r = run_altirra.run(rom, path, ostype, disks['sd'], done=done, frames=3000, timeout=150, keep=d,
                                basic_rom=img)
            p = check_testdisk(r, 'sd', '48K')
        print('%-28s %s  (%d D1: commands)' % (name, 'PASS' if not p else 'FAIL', len(r['commands'])))
        for x in p:
            print('    ' + x)
        fails += bool(p)

    for name, osname, fmt, mem, pal in cases:
        if a.only and a.only not in name:
            continue
        path, ostype = oses[osname]
        d = os.path.join(out, re.sub(r'[^A-Za-z0-9._()-]', '_', name))
        xl = ostype == 'xl'	# (the XL OS's D2: timeout on the real SIO bus takes longer)
        r = run_altirra.run(a.rom, path, ostype, disks[fmt], mem='64K' if xl else mem, pal=pal, done=done,
                            frames=6000 if xl else 3000, timeout=300 if xl else 150, keep=d,
                            hardware='800xl' if xl else '800', basic=xl)
        p = check_testdisk(r, fmt, mem)
        n = len(r['commands'])
        print('%-28s %s  (%d D1: commands)' % (name, 'PASS' if not p else 'FAIL', n))
        for x in p:
            print('    ' + x)
        if r.get('dialogs'):
            print('    Altirra windows: ' + r['dialogs'].strip().replace('\n', ' | '))
        fails += bool(p)

    for g in games:
        for osname in ('OS-B NTSC',):
            if osname not in oses:
                continue
            name = '%s %s' % (osname, os.path.basename(g))
            if a.only and a.only not in name:
                continue
            path, ostype = oses[osname]
            d = os.path.join(out, re.sub(r'[^A-Za-z0-9._()-]', '_', name)[:60])
            r = run_altirra.run(a.rom, path, ostype, g, mem='48K', done=None, frames=1500,
                                timeout=120, keep=d, shot=os.path.join(d, 'screen.png'))
            p = check_game(r)
            print('%-48s %s  (%d D1: commands)' % (name[:48], 'PASS' if not p else 'FAIL', len(r['commands'])))
            for x in p:
                print('    ' + x)
            fails += bool(p)
    print('runs in', out)
    print('%d failure(s)' % fails)
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
