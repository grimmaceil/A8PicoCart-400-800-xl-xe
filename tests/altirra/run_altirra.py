#!/usr/bin/env python3
"""Runs a disk image on an emulated 400/800 (Altirra) with a model of the
A8PicoCart in 400/800 ATR mode (a8pc400.atdevice.in): the real boot ROM's
6502 code against the real Atari OS ROMs, the cartridge side modelled.

Altirra runs in portable mode with a settings file of its own in a temporary
directory, so the user's settings aren't touched. The run stops at a PC
(--done) or after --frames frames; the log has one line pair per D1: command
the trap handled.

  python run_altirra.py --rom A8PicoCart.rom --os ATARIOSB.ROM --ostype osb \
      --atr disk.atr [--mem 48K] [--pal] [--done 0x08FF] [--frames 1500]

Environment: ALTIRRA = path to Altirra64.exe.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ALTIRRA = os.environ.get('ALTIRRA', 'Altirra64.exe')	# on PATH, or set ALTIRRA

# window code addresses the trace breakpoints use (A8PicoCart.asm AtrIrq)
TRAP_HOOKED = 0xD537	# AtrIrq.hooked: a D1: command, before it goes to the cartridge
TRAP_DONE = 0xD563	# AtrIrq.done: STATUS set


def geometry(atr):
    hdr = open(atr, 'rb').read(16)
    assert hdr[0] == 0x96 and hdr[1] == 0x02, 'not an ATR'
    size = (hdr[2] | hdr[3] << 8 | hdr[6] << 16) * 16
    # some ATRs' headers claim more than the file holds (twice as much: an
    # old tool's bug); the firmware sizes the disk from the file, so do that
    size = min(size, os.path.getsize(atr) - 16)
    secsize = hdr[4] | hdr[5] << 8
    nsec = size // 128 if secsize == 128 else 3 + (size - 384) // secsize
    return size, secsize, nsec


def percom(nsec, secsize):
    dens = 4 if secsize != 128 or nsec == 1040 else 0
    if nsec in (720, 1040):
        spt = 18 if nsec == 720 else 26
        return [40, 1, 0, spt, 0, dens, secsize >> 8, secsize & 0xFF]
    return [1, 1, nsec >> 8, nsec & 0xFF, 0, dens, secsize >> 8, secsize & 0xFF]


def make_device(path, disksize, secsize, nsec, busy, wbusy, menu=False, basic=False):
    stat0 = 0x20 if secsize == 256 else (0x80 if nsec == 1040 else 0)
    text = open(os.path.join(HERE, 'a8pc400.atdevice.in')).read()
    subs = {'DISKSIZE': disksize, 'SECSIZE': secsize, 'NSEC': nsec, 'BUSY': busy, 'WBUSY': wbusy,
            'STAT0': stat0, 'MENU': int(menu), 'BASIC': int(basic)}
    for i, v in enumerate(percom(nsec, secsize)):
        subs['PC%d' % i] = v
    for k, v in subs.items():
        text = text.replace('@%s@' % k, str(v))
    assert '@' not in text.split('option')[1], 'unfilled template value'
    open(path, 'w').write(text)


def powershell(script, *args):
    r = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                        os.path.join(HERE, script)] + list(args), capture_output=True, text=True)
    return r.stdout + r.stderr


def kill_ours():
    """Ends Altirra processes this harness started (they all have
    /kernelref:a8pctestos on their command line); leaves any others alone."""
    subprocess.run(['powershell', '-NoProfile', '-Command',
                    "Get-CimInstance Win32_Process -Filter \"Name like 'Altirra%'\" | "
                    "Where-Object { $_.CommandLine -like '*kernelref:a8pctestos*' } | "
                    "ForEach-Object { Stop-Process -Id $_.ProcessId -Force }"], capture_output=True)


def run(rom, osrom, ostype, atr, mem='48K', pal=False, done=None, frames=3000, timeout=240,
        busy=2000, wbusy=20000, keep=None, trace=True, extra_cmds=(), shot=None, menu=False,
        hardware='800', basic=False, done_cond=None, basic_rom=None):
    d = keep or tempfile.mkdtemp(prefix='a8pc400-')
    os.makedirs(d, exist_ok=True)
    hooked, trapdone = TRAP_HOOKED, TRAP_DONE
    lab = os.path.splitext(rom)[0] + '.lab'	# MADS labels next to the ROM, if there
    if os.path.exists(lab):
        for line in open(lab):
            parts = line.split()
            if len(parts) == 3 and parts[2] in ('ATRIRQ.HOOKED', 'ATRTRAP.HOOKED'):
                hooked = int(parts[1], 16)
            if len(parts) == 3 and parts[2] in ('ATRIRQ.DONE', 'ATRTRAP.DONE'):
                trapdone = int(parts[1], 16)
    shutil.copy(rom, os.path.join(d, 'a8pc.rom'))
    shutil.copy(atr, os.path.join(d, 'disk.atr'))
    # the 400/800's BASIC image from /BASIC-ROM, if the cart has one
    if basic_rom:
        shutil.copy(basic_rom, os.path.join(d, 'basic.rom'))
    else:
        open(os.path.join(d, 'basic.rom'), 'wb').write(bytes(8192))
    disksize, secsize, nsec = geometry(atr)
    make_device(os.path.join(d, 'a8pc.atdevice'), disksize, secsize, nsec, busy, wbusy, menu,
                basic_rom is not None)
    osdata = open(osrom, 'rb').read()
    assert len(osdata) == (16384 if ostype == 'xl' else 10240), 'OS ROM size'
    nmi = osdata[-6] | osdata[-5] << 8	# $FFFA
    oscopy = os.path.join(d, 'os.rom')
    shutil.copy(osrom, oscopy)
    ini = os.path.join(d, 'Altirra.ini')
    with open(ini, 'w') as f:
        f.write('; Altirra settings file. EDIT AT YOUR OWN RISK.\n\n')
        f.write('[User\\Software\\virtualdub.org\\Altirra\\Firmware\\Available\\8000000000000A8C]\n')
        f.write('"Name" = "a8pctestos"\n')
        f.write('"Path" = "%s"\n' % oscopy.replace('\\', '\\\\'))
        f.write('"Type" = "%s"\n' % ('kernelxl' if ostype == 'xl' else 'kernel800_' + ostype))
        f.write('"Flags" = 0\n\n')
        f.write('[User\\Software\\virtualdub.org\\Altirra\\Profiles\\00000000]\n')
        f.write('"Pause when inactive" = 0\n')
    log = os.path.join(d, 'log.txt')
    res = os.path.join(d, 'res.bin')
    mem_dump = os.path.join(d, 'mem.bin')
    cmds = os.path.join(d, 'cmds.txt')
    flag_done = os.path.join(d, 'done.flag')
    flag_frames = os.path.join(d, 'frames.flag')
    # (the log stays locked while open, so a flag file says the run is over)
    # (paths unquoted inside the breakpoint commands' quotes: no spaces allowed)
    for path in (d,):
        assert ' ' not in path, 'run directory must not contain spaces: ' + path
    finish = ('.writemem %s 0600 L100; .writemem %s 0 LC000; .logclose; .writemem %%s 0 L1'
              % (res, mem_dump))
    with open(cmds, 'w') as f:
        f.write('.logopen "%s"\n' % log)
        if trace:
            # one pair per D1: command: "cmd aux" when it reaches the cartridge, then the status
            f.write('bp -n $%04X "? db($23b)*65536+dw($23c)"\n' % hooked)
            f.write('bp -n $%04X "? db($30)+$A8000"\n' % trapdone)
        # SIO's own exit ($EA0D in OS rev. A and B; the trap leaves another
        # way) after a D1: command frame: the trap missed it
        f.write('bx -n "pc=$EA0D and db($23A)=$31" ".echo A8PC_REAL_SIO_D1"\n')
        if done is not None:
            f.write('bp $%04X "%s"\n' % (done, finish % flag_done))
        if done_cond is not None:	# a debugger condition instead of a PC
            f.write('bx "%s" "%s"\n' % (done_cond, finish % flag_done))
        f.write('bx "pc=$%04X and @frame>=%d" "%s"\n' % (nmi, frames, finish % flag_frames))
        for c in extra_cmds:
            f.write(c + '\n')
        f.write('g\n')
    # Altirra's own command-line syntax: /switch:"value with spaces" (a token
    # that starts with a quote is a file to open), so the line is built here
    q = lambda s: '"%s"' % s
    line = ' '.join([q(ALTIRRA), '/portablealt:' + q(ini), '/hardware:' + hardware, '/kernelref:a8pctestos',
                     # (XL/XE: /nobasic holds OPTION at power-on; /basic doesn't)
                     '/memsize:' + mem, '/basic' if basic else '/nobasic', '/nosiopatch', '/noburstio', '/nofastboot',
                     '/pal' if pal else '/ntsc', '/cleardevices',
                     '/adddevice:' + q('custom,path=' + os.path.join(d, 'a8pc.atdevice')),
                     '/debug', '/debugcmd:' + q('.batch ' + cmds)])
    kill_ours()	# a run of ours left over from an interrupted session
    # minimised and not activated: runs shouldn't take over the desktop
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 7	# SW_SHOWMINNOACTIVE
    p = subprocess.Popen(line, startupinfo=si)
    t0 = time.time()
    state = 'timeout (wall clock)'
    dialogs = ''
    try:
        while time.time() - t0 < timeout:
            time.sleep(1)
            if p.poll() is not None:
                state = 'altirra exited'
                break
            if os.path.exists(flag_done):
                state = 'done'
                break
            if os.path.exists(flag_frames):
                state = 'frames'
                break
            if int(time.time() - t0) % 3 == 0:	# an error box would wait for a click: stop
                w = powershell('altirra_windows.ps1', '-ProcessId', str(p.pid))
                if '[#32770]' in w:
                    state, dialogs = 'error dialog', w
                    break
    finally:
        time.sleep(0.5)
        if p.poll() is None:
            if shot and state in ('done', 'frames', 'timeout (wall clock)'):
                powershell('altirra_shot.ps1', '-ProcessId', str(p.pid), '-Out', shot)
            p.kill()
            p.wait()
    txt = open(log, errors='replace').read() if os.path.exists(log) else ''
    out = {
        'dir': d, 'state': state, 'log': txt, 'dialogs': dialogs,
        'res': open(res, 'rb').read() if os.path.exists(res) else None,
        'mem': open(mem_dump, 'rb').read() if os.path.exists(mem_dump) else None,
        'commands': parse_trace(txt),
        'missed': sum(line.strip() == 'A8PC_REAL_SIO_D1' for line in txt.splitlines()),	# D1: commands that went to the real SIO bus
    }
    return out


def parse_trace(txt):
    """[(command, aux, status)] from the trace breakpoints' lines."""
    cmds = []
    cur = None
    for line in txt.splitlines():
        # "? expr" prints e.g. "db($23b)*65536+dw($23c) = 5373953 ($00520001)"
        if not line.endswith(')') or ' = ' not in line or '($' not in line:
            continue
        v = int(line.rsplit('($', 1)[1][:-1], 16)
        if line.startswith('db($30)'):
            if cur is not None:
                cmds.append((cur[0], cur[1], v & 0xFF))
            cur = None
        elif line.startswith('db($23b)'):
            cur = ((v >> 16) & 0xFF, v & 0xFFFF)
    return cmds


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--rom', required=True)
    ap.add_argument('--os', required=True)
    ap.add_argument('--ostype', choices=['osa', 'osb'], required=True)
    ap.add_argument('--atr', required=True)
    ap.add_argument('--mem', default='48K')
    ap.add_argument('--pal', action='store_true')
    ap.add_argument('--done', type=lambda s: int(s, 0))
    ap.add_argument('--frames', type=int, default=3000)
    ap.add_argument('--keep')
    ap.add_argument('--timeout', type=int, default=240, help='wall clock seconds')
    a = ap.parse_args()
    r = run(a.rom, a.os, a.ostype, a.atr, a.mem, a.pal, a.done, a.frames, timeout=a.timeout, keep=a.keep)
    print('state:', r['state'], ' dir:', r['dir'])
    print('D1: commands:', len(r['commands']))
    for c in r['commands'][:40]:
        print('  cmd $%02X aux %d -> $%02X' % c)
    if r['res']:
        print('res:', r['res'][:64].hex(' '))
    sys.exit(0 if r['state'] in ('done', 'frames') else 1)
