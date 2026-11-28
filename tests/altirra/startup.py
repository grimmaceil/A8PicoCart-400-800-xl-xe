#!/usr/bin/env python3
"""Power-on and RESET experiments for the A8PicoCart menu on an 800 (Altirra,
a8pc_startup.atdevice.in): what the OS does, and when, if the cartridge comes
up late, or asserts RD5 before it serves data.

  python startup.py --rom MENU.rom --os OS.rom --ostype osa|osb --out DIR
      [--delays 0,0.5,2,10,50,150,300] [--early 0|1] [--float 0x00]
      [--resets N] [--cold-frames 150] [--warm-frames 150] [--times]

One Altirra session per delay (started minimised): power-on with the cart
that late, then N RESETs (System Reset, a warm start on the 400/800). The
debugger logs CPU clock cycles at the OS's power-up landmarks and the state
at the end of each phase. The report says, per phase, whether the menu ran
(its main loop), Memo Pad came up, or neither, with RAMTOP and the top
screen line; --times adds when each landmark came, in ms from power-on (or
from the warm start).
MENU.lab (MADS labels) must sit next to MENU.rom.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run_altirra  # noqa: E402

CLK = 1789773.0		# NTSC machine cycles a second

EVENTS = {
    1001: 'cold start $F125',
    1002: 'warm start $F11B',
    1003: 'read $BFFC',
    1004: 'RAM test reads $A000',
    1005: 'cart check $F1B3',
    1006: 'JSR (CARTAD)',
    1012: 'init runs',
    1007: 'diag cart JMP ($BFFE)',
    1008: 'JMP (CARTCS)',
    1013: 'menu start',
    1010: 'menu main loop',
    1009: 'JMP (DOSVEC)',
    1011: 'Memo Pad',
    1014: 'stopped at $0000',
}


def internal_to_text(bs):
    out = ''
    for b in bs:
        c = b & 0x7F
        a = c + 0x20 if c < 0x40 else (c - 0x40 if c < 0x60 else c)
        out += chr(a) if 32 <= a < 127 else '.'
    return out


def build_cmds(f, lab, ostype, resets, cold, warm, flag):
    diag = 0xF253 if ostype == 'osa' else 0xF251
    w = lambda s: f.write(s + '\n')
    ev = lambda n, extra='': '"? %d; ? @clk%s"' % (n, extra)
    w('lfe CUSTOMDEV')
    w('bp -n $F125 ' + ev(1001))
    w('bp -n $F11B ' + ev(1002))
    w('bx -n "read=$BFFC" ' + ev(1003, '; ? pc; ? db($bffc)'))
    w('bx -n "read=$A000 and pc>=$F23F and pc<$F28A" ' + ev(1004))
    w('bp -n $F1B3 ' + ev(1005, '; ? db($2e4)'))
    w('bp -n $F239 ' + ev(1006))
    w('bp -n $%04X ' % diag + ev(1007))
    w('bp -n $F20F ' + ev(1008))
    w('bp -n $F220 ' + ev(1009))
    w('bp -n $F223 ' + ev(1011))
    w('bp -n $%04X ' % lab['START.MAIN_LOOP'] + ev(1010))
    w('bp -n $%04X ' % lab['INIT'] + ev(1012))
    w('bp -n $%04X ' % lab['START'] + ev(1013))
    state = '? @clk; ? db($6a); ? pc; db dw($58) L$78'
    # @t0 = phases done, @t1 = frame the phase began
    w('bx "@frame>=@t1+%d and @t0=0" "? 1020; %s; r @t0 1; r @t1 @frame; .warmreset; g"' % (cold, state))
    if resets > 1:
        w('bx "@frame>=@t1+%d and @t0>=1 and @t0<%d" "? 1021; %s; r @t0 @t0+1; r @t1 @frame; .warmreset; g"'
          % (warm, resets, state))
    w('bx "@frame>=@t1+%d and @t0=%d" "? 1021; %s; .logclose; .writemem %s 0 L1"' % (warm, resets, state, flag))
    # a JSR (CARTAD) or JMP through $BFFE/$BFFA reading $00s lands at $0000:
    # stop there (the CPU would soon jam, and the frame count never come)
    w('bp $0000 "? 1014; %s; .logclose; .writemem %s 0 L1"' % (state, flag))
    w('g')


def parse(log):
    """Phases of the session: [{'kind', 'events', 'end'}]."""
    lines = [l.strip() for l in log.splitlines()]
    phases = [{'kind': 'cold', 'events': [], 'serving': None}]

    def val(line):
        return int(line.rsplit('($', 1)[1][:-1], 16)

    i = 0
    while i < len(lines):
        l = lines[i]
        if 'a8pc serving after cycles:' in l:
            phases[-1]['serving'] = int(l.rsplit(':', 1)[1])
        if not (l.endswith(')') and ' = ' in l and '($' in l and l.split(' = ')[0].isdigit()):
            i += 1
            continue
        n = int(l.split(' = ')[0])
        if n in (1014, 1020, 1021):	# the end of a phase (1014: stopped at $0000)
            if n == 1014:
                phases[-1]['crash0000'] = True
            clk, ramtop, pc = val(lines[i + 1]), val(lines[i + 2]), val(lines[i + 3])
            dump = []
            j = i + 4
            while j < len(lines) and len(lines[j]) > 6 and lines[j][4] == ':':
                dump += [int(x, 16) for x in lines[j][5:].replace('-', ' ').split()[:16] if len(x) == 2]
                j += 1
            phases[-1]['end'] = {'clk': clk, 'ramtop': ramtop, 'pc': pc, 'screen': internal_to_text(dump[:40])}
            phases.append({'kind': 'reset', 'events': [], 'serving': None})
            i = j
            continue
        if n in EVENTS and i + 1 < len(lines) and '($' in lines[i + 1]:
            e = {'n': n, 'clk': val(lines[i + 1])}
            if n == 1003:
                e['pc'], e['val'] = val(lines[i + 2]), val(lines[i + 3])
            if n == 1005:
                e['ramsiz'] = val(lines[i + 2])
            phases[-1]['events'].append(e)
        i += 1
    return [p for p in phases if 'end' in p]


def summarise(phase, t0):
    # (events just before the phase's own start, e.g. the menu loop between
    # the RESET command and the NMI, belong to the phase before)
    ev = [e for e in phase['events'] if ((e['clk'] - t0) & 0xFFFFFFFF) < 0x80000000]
    has = lambda n: any(e['n'] == n for e in ev)
    end = phase['end']
    if phase.get('crash0000'):
        what = 'JMP/JSR to $0000'
    elif has(1010):
        what = 'menu'
    elif has(1007):
        what = 'diag cart jump'
    elif has(1011):
        what = 'Memo Pad'
    else:
        what = 'neither (PC $%04X)' % end['pc']
    first = lambda n: next((e for e in ev if e['n'] == n), None)
    ms = lambda c: '%.2f' % (((c - t0) & 0xFFFFFFFF) / CLK * 1000)
    times = {}
    for n in EVENTS:
        e = first(n)
        if e:
            times[EVENTS[n]] = ms(e['clk'])
    cc = first(1005)
    return {'what': what, 'ramtop': end['ramtop'], 'screen': end['screen'].strip(), 'times': times,
            'cart_check': ('RAMSIZ $%02X' % cc['ramsiz']) if cc else 'skipped',
            'bffc': [(e['pc'], e['val']) for e in ev if e['n'] == 1003][:6]}


def session(a, d, delay_ms, lab):
    os.makedirs(d, exist_ok=True)
    shutil.copy(a.rom, os.path.join(d, 'a8pc.rom'))
    cycles = int(round(delay_ms * CLK / 1000))
    text = open(os.path.join(HERE, 'a8pc_startup.atdevice.in')).read()
    text = text.replace('@LATE@', str(cycles)).replace('@EARLY@', str(a.early)).replace('@FLOAT@', str(int(a.float, 0)))
    open(os.path.join(d, 'a8pc.atdevice'), 'w').write(text)
    oscopy = os.path.join(d, 'os.rom')
    shutil.copy(a.os, oscopy)
    ini = os.path.join(d, 'Altirra.ini')
    with open(ini, 'w') as f:
        f.write('[User\\Software\\virtualdub.org\\Altirra\\Firmware\\Available\\8000000000000A8C]\n')
        f.write('"Name" = "a8pctestos"\n"Path" = "%s"\n"Type" = "kernel800_%s"\n"Flags" = 0\n\n'
                % (oscopy.replace('\\', '\\\\'), a.ostype))
        f.write('[User\\Software\\virtualdub.org\\Altirra\\Profiles\\00000000]\n"Pause when inactive" = 0\n')
    log = os.path.join(d, 'log.txt')
    flag = os.path.join(d, 'done.flag')
    for p in (log, flag):
        if os.path.exists(p):
            os.remove(p)
    cmds = os.path.join(d, 'cmds.txt')
    with open(cmds, 'w') as f:
        f.write('.logopen %s\n' % log)
        build_cmds(f, lab, a.ostype, a.resets, a.cold_frames, a.warm_frames, flag)
    q = lambda s: '"%s"' % s
    line = ' '.join([q(run_altirra.ALTIRRA), '/portablealt:' + q(ini), '/hardware:800', '/kernelref:a8pctestos',
                     '/memsize:48K', '/nobasic', '/nosiopatch', '/noburstio', '/nofastboot', '/ntsc',
                     '/cleardevices', '/adddevice:' + q('custom,path=' + os.path.join(d, 'a8pc.atdevice')),
                     '/debug', '/debugcmd:' + q('.batch ' + cmds)])
    frames = a.cold_frames + a.resets * a.warm_frames
    timeout = int(frames / 60 * 4 + 40)
    run_altirra.kill_ours()
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 7	# SW_SHOWMINNOACTIVE
    p = subprocess.Popen(line, startupinfo=si)
    t0 = time.time()
    state = 'timeout'
    try:
        while time.time() - t0 < timeout:
            time.sleep(2)
            if p.poll() is not None:
                state = 'exited'
                break
            if os.path.exists(flag):
                state = 'done'
                break
            w = run_altirra.powershell('altirra_windows.ps1', '-ProcessId', str(p.pid))
            if '[#32770]' in w:
                state = 'dialog: ' + ' | '.join(x.strip() for x in w.splitlines() if 'TEXT' in x)
                break
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
    txt = open(log, errors='replace').read() if os.path.exists(log) else ''
    return state, parse(txt)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rom', required=True)
    ap.add_argument('--os', required=True)
    ap.add_argument('--ostype', choices=['osa', 'osb'], required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--delays', default='0,0.5,2,10,50,150,300')
    ap.add_argument('--early', type=int, default=0)
    ap.add_argument('--float', default='0x00')
    ap.add_argument('--resets', type=int, default=1)
    ap.add_argument('--cold-frames', type=int, default=150)
    ap.add_argument('--warm-frames', type=int, default=150)
    ap.add_argument('--times', action='store_true')
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    assert ' ' not in out
    lab = {}
    for line in open(os.path.splitext(a.rom)[0] + '.lab'):
        p = line.split()
        if len(p) == 3 and p[0] == '00':
            lab[p[2]] = int(p[1], 16)
    for dms in [float(x) for x in a.delays.split(',')]:
        d = os.path.join(out, 'T%s' % ('%g' % dms).replace('.', '_'))
        state, phases = session(a, d, dms, lab)
        if state != 'done' or not phases:
            print('T %-6s %s' % ('%gms' % dms, state))
        for i, ph in enumerate(phases):
            key = 1001 if i == 0 else 1002
            t0 = next((e['clk'] for e in ph['events'] if e['n'] == key), 0)
            s = summarise(ph, t0)
            print('T %-6s %-6s -> %-18s RAMTOP $%02X  cart check: %-12s screen: %s' % (
                '%gms' % dms, ph['kind'] if i < 2 else 'reset%d' % i, s['what'], s['ramtop'],
                s['cart_check'], s['screen'][:38]))
            if a.times:
                print('        ' + '; '.join('%s %s' % kv for kv in s['times'].items()))
                print('        $BFFC reads (PC: value): ' + ' '.join('$%04X:$%02X' % x for x in s['bffc']))
        sys.stdout.flush()
    return 0


if __name__ == '__main__':
    sys.exit(main())
