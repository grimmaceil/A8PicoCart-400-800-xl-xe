#!/usr/bin/env python3
"""ATR survey: each disk through the cartridge's SIO trap (the Altirra model,
a8pc400.atdevice.in) and from a plain drive with no cartridge (Altirra's SIO
accelerated, so it loads about as fast as the trap), for the same
time on an emulated 800 (OS rev. B NTSC, 48K), with a screenshot of each.

A disk that ends up somewhere else through the trap than from the plain
drive (crashed, stuck, or a different screen) is worth a closer look: in
Altirra it fails the same way every time. "D1: cmds" counts the disk
commands the trap served; "past the trap" counts D1: commands that went to
the real SIO bus instead (the program replaced VIMIRQ, or uses its own SIO
code). "end PCs" are where the 6502 was in the last frames of the trap run.

  python tests/altirra/survey.py --atrs DIR [--rom build/rom/A8PicoCart.rom]
      [--osdir tests/altirra/roms] [--out DIR] [--secs 45] [--first N --last N]

Files are taken in name order; names starting with a number (01 ..., 02 ...)
can be picked with --first/--last. At the end shotdiff.ps1 scores how far
each trap screenshot is from the plain-drive one. No interaction: games that
wait for START stay at their title in both runs. Environment: ALTIRRA.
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
    seconds of wall clock, then screenshot it. Returns the machine Altirra
    really ran (its title bar): for disks that need BASIC (#02 Alice in
    Wonderland 1, #24 Air Raid 2000) Altirra overrides the command line and
    runs an XL with built-in BASIC (320K), so that control isn't an 800."""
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
                         '/kernelref:a8pcplainos', '/memsize:48K', '/nobasic', '/siopatch', '/ntsc', q(disk)])
        si = subprocess.STARTUPINFO()
        si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        si.wShowWindow = 7	# SW_SHOWMINNOACTIVE
        p = subprocess.Popen(line, startupinfo=si)
        time.sleep(secs)
        title = window_title(p.pid)
        run_altirra.powershell('altirra_shot.ps1', '-ProcessId', str(p.pid), '-Out', shot)
        p.kill()
        p.wait()
        return title.split(': ', 1)[-1]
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
    for atr in sorted(glob.glob(os.path.join(a.atrs, '*.atr')) + glob.glob(os.path.join(a.atrs, '*.ATR'))):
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
        machine = plain_run(atr, osrom, a.secs, os.path.join(out, tag + '_plain.png'))
        bad = '' if machine.startswith('800 OS-B NTSC / 48K') else '   CONTROL INVALID: plain run was ' + machine
        print('%-30s trap: %-6s %4d D1: cmds, %2d past the trap, end PCs %s%s' % (
            name[:30], r['state'], len(r['commands']), r['missed'], ' '.join(sorted(set(pcs[-8:]))), bad), flush=True)
    print(run_altirra.powershell('shotdiff.ps1', '-Dir', out).strip())
    print('runs and screenshots in ' + out)


if __name__ == '__main__':
    main()
