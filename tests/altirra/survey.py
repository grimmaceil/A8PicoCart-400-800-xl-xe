#!/usr/bin/env python3
"""ATR survey: each disk through the cartridge's SIO trap (the Altirra model,
a8pc400.atdevice.in) and from a plain drive with no cartridge (Altirra's SIO
accelerated, so it loads about as fast as the trap), for the same time on an
emulated 800 (OS rev. B NTSC, 48K), with a screenshot of each.

Both runs have Altirra's debugger on, so a jam (KIL) or a BRK stops the CPU
and shows as "stopped". A disk that ends up somewhere else through the trap
than from the plain drive (stopped, stuck, or a different screen) is worth a
closer look: in Altirra it fails the same way every time. One that stops in
both is the image or the game. Columns: the trap run's end ("frames" = ran
to the end; "timeout" = the CPU stopped, or the frame interrupt was off for
good), the D1: commands the trap served, those that went past it to the real
SIO bus (the program replaced VIMIRQ, or has its own SIO code), where the
6502 was in the last frames, and the plain run's state.

  python tests/altirra/survey.py --atrs DIR [--rom build/rom/A8PicoCart.rom]
      [--osdir tests/altirra/roms] [--out DIR] [--secs 45] [--first N --last N]

Files are taken in name order; names starting with a number (01 ..., 02 ...)
can be picked with --first/--last. At the end shotsheet.ps1 puts each pair
of screenshots side by side, 8 disks per sheet. No interaction: games that
wait for START stay at their title, so later loads aren't reached. For a
disk that needs BASIC, Altirra switches the plain run to an XL with BASIC
(flagged below); on an 800 such a disk can't run with this cart anyway.
Environment: ALTIRRA.
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run_altirra
from run_all import find_os


def window_title(pid):
    r = subprocess.run(['powershell', '-NoProfile', '-Command', '(Get-Process -Id %d).MainWindowTitle' % pid],
                       capture_output=True, text=True)
    return r.stdout.strip()


def plain_run(atr, osrom, secs, shot):
    """Boot atr on an 800 with an ordinary drive (no cartridge) for secs
    seconds of wall clock, then screenshot it. Returns Altirra's title after
    the name: '[running]: 800 OS-B NTSC / 48K', or '[stopped]: ...'."""
    d = tempfile.mkdtemp(prefix='a8pc-plain-')
    try:
        oscopy, disk = os.path.join(d, 'os.rom'), os.path.join(d, 'disk.atr')
        shutil.copy(osrom, oscopy)
        shutil.copy(atr, disk)
        ini = os.path.join(d, 'Altirra.ini')
        esc = lambda p: p.replace('\\', '\\\\')
        with open(ini, 'w') as f:
            f.write('; Altirra settings file. EDIT AT YOUR OWN RISK.\n\n')
            f.write('[User\\Software\\virtualdub.org\\Altirra\\Firmware\\Available\\8000000000000A8D]\n')
            f.write('"Name" = "a8pcplainos"\n"Path" = "%s"\n"Type" = "kernel800_osb"\n"Flags" = 0\n\n' % esc(oscopy))
            f.write('[User\\Software\\virtualdub.org\\Altirra\\Profiles\\00000000]\n"Pause when inactive" = 0\n')
        q = lambda s: '"%s"' % s
        line = ' '.join([q(run_altirra.ALTIRRA), '/portablealt:' + q(ini), '/hardware:800',
                         '/kernelref:a8pcplainos', '/memsize:48K', '/nobasic', '/siopatch', '/ntsc',
                         '/debug', '/debugcmd:"g"', q(disk)])
        si = subprocess.STARTUPINFO()
        si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        si.wShowWindow = 7	# SW_SHOWMINNOACTIVE
        p = subprocess.Popen(line, startupinfo=si)
        time.sleep(secs)
        title = window_title(p.pid)
        run_altirra.powershell('altirra_shot.ps1', '-ProcessId', str(p.pid), '-Out', shot)
        p.kill()
        p.wait()
        return title.replace('Altirra/x64 4.40 ', '')
    finally:
        shutil.rmtree(d, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--atrs', required=True, help='folder of .atr files')
    ap.add_argument('--rom', default=os.path.join(HERE, '..', '..', 'build', 'rom', 'A8PicoCart.rom'))
    ap.add_argument('--osdir', default=os.path.join(HERE, 'roms'))
    ap.add_argument('--out', default=None)
    ap.add_argument('--secs', type=int, default=45)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--last', type=int, default=9999)
    a = ap.parse_args()
    oses = find_os(a.osdir)
    if 'OS-B NTSC' not in oses:
        sys.exit('needs the OS rev. B NTSC ROM in %s (see its README)' % a.osdir)
    osrom = oses['OS-B NTSC'][0]
    nmi = (lambda d: d[-6] | d[-5] << 8)(open(osrom, 'rb').read())
    out = a.out or tempfile.mkdtemp(prefix='a8pc-survey-')
    os.makedirs(out, exist_ok=True)
    atrs = {os.path.normcase(p): p for p in glob.glob(os.path.join(a.atrs, '*.atr')) + glob.glob(os.path.join(a.atrs, '*.ATR'))}
    for atr in sorted(atrs.values()):	# (Windows globs ignore case: one entry per file)
        name = os.path.basename(atr)[:-4]
        m = re.match(r'(\d+)', name)
        if m and not a.first <= int(m.group(1)) <= a.last:
            continue
        tag = re.sub(r'[^A-Za-z0-9]', '_', name)[:40]
        d = os.path.join(out, tag + '_trap')
        shutil.rmtree(d, ignore_errors=True)	# (a stale flag file there ends a run at once)
        frames = a.secs * 60
        extra = ['bx -n "pc=$%04X and @frame>=%d" "? dw(@s+$102)+$1000000"' % (nmi, frames - 30)]
        r = run_altirra.run(a.rom, osrom, 'osb', atr, frames=frames, timeout=a.secs * 4, keep=d,
                            shot=os.path.join(out, tag + '_trap.png'), extra_cmds=extra)
        pcs = re.findall(r'\(\$0100([0-9A-F]{4})\)', r['log'] or '')	# Altirra prints ($0100EAFB)
        plain = plain_run(atr, osrom, a.secs, os.path.join(out, tag + '_plain.png'))
        if '800 OS-B NTSC / 48K' not in plain:
            plain += '  (not an 800: Altirra switched it, the disk needs BASIC?)'
        print('%-28s trap: %-7s %4d D1: cmds, %2d past the trap, end PCs %-24s plain: %s' % (
            name[:28], r['state'].split(' ')[0], len(r['commands']), r['missed'],
            ' '.join(sorted(set(pcs[-8:]))) or '-', plain), flush=True)
    print(run_altirra.powershell('shotsheet.ps1', '-Dir', out).strip())
    print('runs and screenshots in ' + out)


if __name__ == '__main__':
    main()
