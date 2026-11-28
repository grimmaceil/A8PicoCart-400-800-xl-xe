/*
 * Atari cartridge bus simulation for the A8PicoCart firmware.
 *
 * Runs a real firmware UF2 in rp2040js (Wokwi's RP2040 emulator) and drives
 * the cartridge port pins the way an Atari does, in nanoseconds:
 *
 *   - XL/XE: pin S is PHI2 (high for the second half of each bus cycle).
 *   - 400/800: pin S is RASTIME = NAND(PHI1, PHI2 delayed ~100ns): low for
 *     ~100ns starting just after PHI2 falls, high the rest of the cycle.
 *
 * Address, S4/S5, CCTL and R/W hold for 20ns after PHI2 falls, then are
 * GARBAGE (pseudo-random) until the address settles 140ns into PHI1 (6502A
 * worst case), so firmware that samples the bus too early fails loudly.
 * Write data is valid from PHI2 + 100ns until 20ns after PHI2 falls.
 *
 * It checks that the cart drives the right byte on cartridge ($A000) and
 * CCTL ($D5xx) reads from 70ns before PHI2 falls (6502 setup + the 800's
 * 74LS243 buffer) until 5ns after, that it never drives the bus during
 * other cycles, that CCTL writes are captured, and that the menu's command
 * handshake ($D5DF write, then polling $D500 for $11) works.
 *
 * The bus script starts once the cart serves the menu: with a map file, when
 * the menu loop has started (cart_d5xx[0] = $11); without one (upstream),
 * when RD5 goes high. RD5 must then have stayed high since it first rose:
 * the firmware raises it first thing in main(), long before the menu, and a
 * drop in between would make an 800 skip the cartridge. readyby=ms fails a
 * menu served later than that, rd5by=ms an RD5 raised later than that, and
 * readyonly stops once the menu is served (for runs with no Atari clock).
 *
 * Usage: node bus_sim.mjs <firmware.uf2> <xl|ras> [expect-pass|expect-fail] [map file]
 * The bootrom comes from rp2040js's demo/bootrom.ts (see README.md).
 */
import { readFileSync } from 'fs';
import { Simulator, ConsoleLogger, LogLevel } from 'rp2040js';

const [, , uf2Path, mode = 'ras', expectation = 'expect-pass', mapPath, ...opts] = process.argv;
const optNum = (name, def) => {
	const o = opts.find((x) => x.startsWith(name + '='));
	return o ? Number(o.split('=')[1]) : def;
};

// ---- timing (ns) ----
const T = optNum('period', 1e9 / 1789773);	// NTSC bus cycle, 558.7ns (PAL 564)
const HALF = T / 2;
const T_AH = 20;		// address hold after PHI2 falls
const T_ADS = optNum('tads', 140);
const CCTL_LATE = optNum('cctl', 0);	// extra ns before CCTL is valid	// address (and decoded S4/S5/CCTL) valid after PHI2 falls
const T_MDS = 100;		// CPU write data valid after PHI2 rises
const T_HW = 20;		// CPU write data hold after PHI2 falls
const RAS_GATE = 10;	// RASTIME falls this long after PHI2 falls
const RAS_LOW = optNum('td', 100);	// LC delay line: RASTIME low time
const CHECK_EARLY = optNum('setup', 70);	// data must be on the bus this long before PHI2 falls
const CHECK_LATE = 5;	// ... and still there this long after

// ---- pins (A8PicoCart PCB) ----
const ADDR_MASK = 0x1fff, DATA_SHIFT = 13, CCTL = 21, PIN_S = 22, RW = 23, S4 = 24, S5 = 25, RD4 = 26, RD5 = 27;

// ---- load firmware ----
const sim = new Simulator();
const mcu = sim.rp2040;
mcu.logger = new ConsoleLogger(LogLevel.Error);
const bootromSrc = readFileSync(new URL('./bootrom.ts', import.meta.url), 'utf8');
mcu.loadBootrom(new Uint32Array([...bootromSrc.matchAll(/0x[0-9a-f]{8}/g)].map((m) => Number(m[0]))));
const uf2 = readFileSync(uf2Path);
for (let off = 0; off + 512 <= uf2.length; off += 512) {
	const target = uf2.readUInt32LE(off + 12), size = uf2.readUInt32LE(off + 16);
	mcu.flash.set(uf2.subarray(off + 32, off + 32 + size), target - 0x10000000);
}
mcu.core.PC = 0x10000000;
// reset=por|run: what CHIP_RESET says about the last reset (the firmware waits
// for the Atari to settle only after a power-on). rp2040js doesn't model the
// register: it reads as all ones, i.e. HAD_RUN, unless set here.
const resetOpt = (opts.find((x) => x.startsWith('reset=')) || 'reset=run').slice(6);
mcu.peripherals[0x40064].readUint32 = (offset) => (offset === 8 ? (resetOpt === 'por' ? 0x100 : 0x10000) : 0);
// fs=<image>: a flash file system (tests/mkflashfs.c) at HW_FLASH_STORAGE_BASE
const fsOpt = opts.find((x) => x.startsWith('fs='));
if (fsOpt) mcu.flash.set(readFileSync(fsOpt.slice(3)), 1024 * 1024);

// optional: firmware globals from the map file, for the report
const symbols = {};
if (mapPath) {
	const map = readFileSync(mapPath, 'utf8');
	for (const name of ['ras_mode', 'ras_sample_delay', 'measured_s_low', 'measured_s_period', 'cart_ram', 'boot_rom']) {
		const m = map.match(new RegExp(`^\\s+0x([0-9a-f]+)\\s+${name}\\s*$`, 'm'));
		if (m) symbols[name] = parseInt(m[1], 16);
	}
}
const readRam32 = (addr) => mcu.sramView.getUint32(addr - 0x20000000, true);
const symbolAt = (name) => {
	const m = readFileSync(mapPath, 'utf8').match(new RegExp(`^\\s+0x([0-9a-f]+)\\s+${name}(\\s*=.*)?\\s*$`, 'm'));
	if (!m) throw new Error(`symbol ${name} not in ${mapPath}`);
	return parseInt(m[1], 16);
};

// ---- the menu ROM, for expected cartridge read data ----
// rom=<rom.h>: the firmware's own menu ROM, when it isn't this tree's (upstream)
const romOpt = opts.find((x) => x.startsWith('rom='));
const romH = readFileSync(romOpt ? romOpt.slice(4) : new URL('../../source/Pico VSCode Project/a8_pico_cart/rom.h', import.meta.url), 'utf8');
const rom = [...romH.split('{')[1].split('}')[0].matchAll(/0x([0-9a-f]{2})/g)].map((m) => parseInt(m[1], 16));

// ---- bus script ----
let seed = 12345;
const rnd = () => ((seed = (seed * 1103515245 + 12345) >>> 0) >>> 8) & 0xffff;
const idle = (i) => ({ addr: 0x0600 + (i & 0xff), region: 'ram', rw: 1 });
const script = [];
const add = (c) => script.push(c);
// the firmware writes its bus measurement into the menu's blank credits space
// ($A802-$A817, before "Electrotrains 2023"), so those bytes differ from rom.h
const BANNER_GAP = (() => {
	const credit = [...'Electrotrains 2023'].map((c) => { const a = c.charCodeAt(0); return a >= 0x20 && a < 0x60 ? a - 0x20 : a; });
	for (let i = 22; i + credit.length <= rom.length; i++)
		if (credit.every((b, j) => rom[i + j] === b)) return [i - 22, i];
	return [0x2000, 0x2000];
})();
const cartRead = (off) => {
	if (off >= BANNER_GAP[0] && off < BANNER_GAP[1]) off = BANNER_GAP[1];
	add({ addr: 0xa000 | off, region: 's5', rw: 1, expect: rom[off], what: `read $${(0xa000 | off).toString(16)}` });
};

/*
 * engine=NAME[:arg] — white-box test of one cartridge emulation loop: once the
 * menu is up, fill cart_ram with PAT(i), jump the CPU into NAME (the *_ras
 * variant on a 400/800 bus) and check its reads against a model of the cart.
 */
const engineOpt = opts.find((x) => x.startsWith('engine='));
const PAT = (i) => (i * 37 + (i >> 8) * 11 + 5) & 0xff;
const WIN = (a) => (a * 13 + 0x5a) & 0xff;	// emulate_atr400: atr_win
const BUF = (i) => (i * 29 + 0x33) & 0xff;	// emulate_atr400: atr_buf
let engine = null;
if (engineOpt) {
	const [name, arg] = engineOpt.split('=')[1].split(':');
	engine = { name, arg: Number(arg || 0) };
	const ram = (what, addr) => add({ addr, region: 'ram', rw: what === 'w' ? 0 : 1, data: rnd() & 0xff });
	const s4 = (off, expect) => add(expect === null ? { addr: 0x8000 | off, region: 's4', rw: 1 } : { addr: 0x8000 | off, region: 's4', rw: 1, expect, what: `S4 read $${(0x8000 | off).toString(16)}` });
	const s5 = (off, expect) => add(expect === null ? { addr: 0xa000 | off, region: 's5', rw: 1 } : { addr: 0xa000 | off, region: 's5', rw: 1, expect, what: `S5 read $${(0xa000 | off).toString(16)}` });
	const cctlW = (a, data) => add({ addr: 0xd500 | a, region: 'cctl', rw: 0, data });
	const cctlR = (a, expect) => add(expect === undefined ? { addr: 0xd500 | a, region: 'cctl', rw: 1 } : { addr: 0xd500 | a, region: 'cctl', rw: 1, expect, what: `CCTL read $d5${a.toString(16).padStart(2, '0')}` });
	for (let i = 0; i < 8; i++) ram('r', 0x0600 + i);	// let the loop start
	if (name === 'emulate_standard_8k') {
		for (let i = 0; i < 200; i++) { const o = rnd() & 0x1fff; s5(o, PAT(o)); if (i % 3 === 0) ram('w', 0x0700 + i); }
	} else if (name === 'emulate_XEGS_32k') {
		let bank = 0;
		for (let i = 0; i < 300; i++) {
			const r = rnd() % 10, o = rnd() & 0x1fff;
			if (r < 4) s4(o, PAT(bank * 8192 + o));
			else if (r < 7) s5(o, PAT(0x6000 + o));
			else if (r < 8) { const d = rnd() & 0x7f; cctlW(rnd() & 0xff, d); bank = d & 3; }
			else ram(r === 8 ? 'w' : 'r', 0x0600 + (o & 0xff));
		}
	} else if (name === 'emulate_atarimax_128k') {
		let bank = 0, on = true;
		for (let i = 0; i < 300; i++) {
			const r = rnd() % 10, o = rnd() & 0x1fff;
			if (r < 6) s5(o, on ? PAT(bank * 8192 + o) : null);
			else if (r < 8) {
				const a = rnd() & (r === 6 ? 0x1f : 0xff);	// mostly bank registers
				if (rnd() & 1) cctlW(a, rnd() & 0xff); else cctlR(a);
				if ((a & 0xe0) === 0) { bank = a & 0xf; on = !(a & 0x10); }
			} else ram(r === 8 ? 'w' : 'r', 0x0600 + (o & 0xff));
		}
	} else if (name === 'emulate_megacart') {
		const mask = { 16: 0, 32: 1, 64: 3, 128: 7 }[engine.arg];
		let bank = 0, on = true;
		for (let i = 0; i < 300; i++) {
			const r = rnd() % 10, o = rnd() & 0x1fff;
			if (r < 4) s4(o, on ? PAT(16384 * bank + o) : null);
			else if (r < 7) s5(o, on ? PAT(16384 * bank + 0x2000 + o) : null);
			else if (r < 8) { const d = (rnd() & 0x07) | (rnd() % 6 === 0 ? 0x80 : 0); cctlW(rnd() & 0xff, d); bank = d & mask; on = !(d & 0x80); }
			else ram(r === 8 ? 'w' : 'r', 0x0600 + (o & 0xff));
		}
	} else if (name === 'feed_XEX_loader') {
		let bank = 0;
		for (let i = 0; i < 300; i++) {
			const r = rnd() % 10, a = rnd() & 0xff;
			if (r < 5) cctlR(a, PAT(256 * (bank & 0x1ff) + a));
			else if (r < 6) { const d = rnd() & 0xff; cctlW(0, d); bank = (bank & 0xff00) | d; }
			else if (r < 7) { const d = rnd() & 0x01; cctlW(1, d); bank = (bank & 0x00ff) | (d << 8); }
			else ram(r === 7 ? 'w' : 'r', 0x0600 + a);
		}
	} else if (name === 'emulate_atr400') {
		// 400/800 ATR mode, core 1's loop (atari_cart.c, "400/800 ATR mode").
		// atr_win and atr_buf start as WIN() and BUF() (set when the loop
		// starts); this script plays core 0 too, through 'action' cycles that
		// poke the firmware's RAM, as core 0 would after an AW_GO.
		const AW_DATA = 0xf8, AW_GO = 0xf9, AW_SHOW = 0xfa, AW_REWIND = 0xfb;
		const win = Array.from({ length: 256 }, (_, a) => WIN(a));
		win[AW_GO] = 0;
		const buf = Array.from({ length: 1024 }, (_, i) => BUF(i));
		let show = true, idx = 0, seq = 0;
		const act = (fn) => add({ addr: 0x0600, region: 'ram', rw: 1, action: fn });
		const sym = (n) => symbolAt(n) - 0x20000000;
		const rd5 = () => act(((want) => () => (mcu.gpio[RD5].outputValue === want ? null : `RD5 ${mcu.gpio[RD5].outputValue ? 'high' : 'low'}, want ${want ? 'high' : 'low'}`))(show));
		for (let i = 0; i < 600; i++) {
			const r = rnd() % 24, o = rnd() & 0x1fff;
			if (r < 5) s5(o, show ? rom[o] : null);	// hidden: RAM's, the cart must keep off
			else if (r < 8) { const a = rnd() % 0xf0; cctlR(a, win[a]); }	// the trap's code
			else if (r < 9) { const a = 0xf0 + (rnd() & 7), d = rnd() & 0xff; cctlW(a, d); win[a] = d; }
			else if (r < 10) { const a = [0xf0 + (rnd() & 7), AW_SHOW, AW_REWIND, 0xfc + (rnd() & 3)][rnd() & 3]; cctlR(a, win[a]); }
			else if (r < 11) cctlW(rnd() % 0xf0, rnd() & 0xff);	// code: not writable
			else if (r < 12) cctlW(0xfc + (rnd() & 3), rnd() & 0xff);	// signature: not writable
			// AW_SHOW: 1 the boot ROM, 2 the 400/800's BASIC (none loaded here: the
			// boot ROM again), 0 neither
			else if (r < 13) { const d = rnd() & 0xff; cctlW(AW_SHOW, d); show = (d & 3) !== 0; ram('r', 0x0601); rd5(); }
			else if (r < 14) { cctlW(AW_REWIND, rnd() & 0xff); idx = 0; }
			else if (r < 17) { cctlR(AW_DATA, buf[idx & 1023]); idx++; }
			else if (r < 19) { const d = rnd() & 0xff; cctlW(AW_DATA, d); buf[idx & 1023] = d; idx++; }
			else if (r < 20) {
				// a command: busy until "core 0" answers, then the status and its buffer
				cctlW(AW_GO, rnd() & 0xff);
				idx = 0; seq++; win[AW_GO] = 0;
				for (let j = 0; j < 4; j++) cctlR(AW_GO, 0);
				const status = [0x01, 0x8b, 0x90][rnd() % 3], fill = rnd() & 0xff;
				act(((s, f, n) => () => {
					const got = mcu.sramView.getUint32(sym('atr_go_seq'), true);
					if (got !== n) return `atr_go_seq ${got}, want ${n}`;
					for (let k = 0; k < 1024; k++) mcu.sram[sym('atr_buf') + k] = (f + 3 * k) & 0xff;
					mcu.sram[sym('atr_win') + AW_GO] = s;
					return null;
				})(status, fill, seq));
				for (let k = 0; k < 1024; k++) buf[k] = (fill + 3 * k) & 0xff;
				win[AW_GO] = status;
				cctlR(AW_GO, status);
				for (let j = 0; j < 6; j++) { cctlR(AW_DATA, buf[idx & 1023]); idx++; }
			}
			else ram(r < 22 ? 'r' : 'w', 0x0600 + (o & 0xff));
		}
		act(() => {	// the data port's writes reached atr_buf
			for (let k = 0; k < 1024; k++) {
				const v = mcu.sram[sym('atr_buf') + k];
				if (v !== buf[k]) return `atr_buf[${k}] $${v.toString(16)}, want $${buf[k].toString(16)}`;
			}
			return null;
		});
	} else throw new Error(`no model for ${name}`);
}

/*
 dirtest=N:NAME — with fs=, do what the menu does first: READ_CUR_DIR ($01),
 poll $D500 for $11, check status 0 and N entries, then GET_DIR_ENTRY 0 ($02)
 and check the first (sorted) name. Each command's polls are a separate group.
*/
const dirOpt = opts.find((x) => x.startsWith('dirtest='));
let pollGroup = 0;
const command = (cmd, polls = 40000) => {
	add({ addr: 0xd5df, region: 'cctl', rw: 0, data: cmd });
	pollGroup++;
	for (let i = 0; i < polls; i++) add({ addr: 0xd500, region: 'cctl', rw: 1, poll: 0x11, group: pollGroup });
};
if (dirOpt && !engine) {
	const [count, first] = dirOpt.slice(8).split(':');
	for (let i = 0; i < 16; i++) cartRead(rnd() & 0x1fff);
	command(0x01);	// CART_CMD_READ_CUR_DIR
	add({ addr: 0xd501, region: 'cctl', rw: 1, expect: 0, what: 'READ_CUR_DIR status' });
	add({ addr: 0xd502, region: 'cctl', rw: 1, expect: Number(count), what: 'READ_CUR_DIR entries' });
	add({ addr: 0xd500, region: 'cctl', rw: 0, data: 0 });
	command(0x02, 4000);	// CART_CMD_GET_DIR_ENTRY 0
	add({ addr: 0xd501, region: 'cctl', rw: 1, expect: 0, what: 'entry 0 is a file' });
	[...first].forEach((ch, i) => add({ addr: 0xd502 + i, region: 'cctl', rw: 1, expect: ch.charCodeAt(0), what: `entry 0 name[${i}]` }));
	for (let i = 0; i < 16; i++) cartRead(rnd() & 0x1fff);
}

// 1. menu ROM reads in a 6502-like stream, with RAM reads and writes between
if (!engine && !dirOpt) {
for (let i = 0; i < 64; i++) {
	cartRead(rnd() & 0x1fff);
	if (i % 3 === 0) add({ addr: 0x0600 + i, region: 'ram', rw: 0, data: rnd() & 0xff });	// CPU write to RAM
	if (i % 4 === 0) add(idle(i));
}
// sequential code fetch from the cart, back to back
for (let off = 0x0000; off < 0x0040; off++) cartRead(off);
// 2. CCTL: $D500 reads $11 (cart ready)
add({ addr: 0xd500, region: 'cctl', rw: 1, expect: 0x11, what: 'read $d500' });
// 3. CCTL writes captured and read back
const written = [];
for (let a = 0x01; a <= 0x20; a++) {
	const v = rnd() & 0xff;
	written.push([a, v]);
	add({ addr: 0xd500 | a, region: 'cctl', rw: 0, data: v });
	if (a % 5 === 0) add(idle(a));
}
for (const [a, v] of written) add({ addr: 0xd500 | a, region: 'cctl', rw: 1, expect: v, what: `read back $d5${a.toString(16).padStart(2, '0')}` });
// 4. command handshake: write $D5DF (CART_CMD_ROOT_DIR), poll $D500 until $11
add({ addr: 0xd5df, region: 'cctl', rw: 0, data: 0x04 });
for (let i = 0; i < 4000; i++) add({ addr: 0xd500, region: 'cctl', rw: 1, poll: 0x11 });
// 5. and the menu ROM still reads correctly afterwards
for (let i = 0; i < 32; i++) cartRead(rnd() & 0x1fff);
// scan: the menu's bus timing scan (CART_CMD_BUS_SCAN, then ScanLoop in RAM):
// each echo write carries what the cart drove in the read before it, so a
// bad sample point shows as a bad echo, as on the real machine
if (opts.includes('scan')) {
	command(0x30, 400);
	const ramr = (n) => { for (let j = 0; j < n; j++) add({ addr: 0x0600 + (j & 0x1f), region: 'ram', rw: 1 }); };
	const echo = (readAddr, region, writeAddr) => {
		const w = { addr: writeAddr, region: 'cctl', rw: 0, data: 0 };
		add({ addr: readAddr, region, rw: 1, cartread: true, capture: w });
		ramr(3);
		add({ addr: writeAddr, region: 'cctl', rw: 1, cartread: true });	// STA abs,X's dummy read
		add(w);
	};
	for (let loop = 0; loop < 1460; loop++) {	// > (16384 + 32 * 16384) bus cycles
		for (let i = 15; i >= 0; i--) {
			ramr(3); echo(0xd5a0 + i, 'cctl', 0xd5b0 + i);
			ramr(3); echo(0xbf00 + i, 's5', 0xd5c0 + i);
			ramr(5);
		}
		ramr(3); add({ addr: 0xd5d0, region: 'cctl', rw: 1, cartread: true }); ramr(5);
	}
	add({ addr: 0xd5d0, region: 'cctl', rw: 1, expect: 0xa5, what: 'scan done ($D5D0 = $A5)' });
	for (let i = 0; i < 32; i++) cartRead(rnd() & 0x1fff);
}
// badcmd: ACTIVATE_CART ($FF) with no cart chosen and no NO_CART before it,
// as a misread command byte would be: the cart must stay and say so
if (opts.includes('badcmd')) {
	command(0xff, 4000);
	add({ addr: 0xd501, region: 'cctl', rw: 1, expect: 1, what: 'bad command: error flag' });
	[...'Ignored cmd FF'].forEach((ch, i) => add({ addr: 0xd502 + i, region: 'cctl', rw: 1, expect: ch.charCodeAt(0), what: `bad command: message[${i}]` }));
	for (let i = 0; i < 16; i++) cartRead(rnd() & 0x1fff);
}
}

// ---- bus state as a function of time ----
let kStart = Infinity;		// script starts when the cart serves the menu (see the top)
const cycleAt = (k) => (k >= kStart && k - kStart < script.length ? script[k - kStart] : idle(k));
const garbage = (k, t) => {
	let x = (Math.imul(k, 2654435761) ^ Math.imul(Math.floor(t / 10), 40503)) >>> 0;
	x ^= x >>> 13; x = Math.imul(x, 0x5bd1e995) >>> 0; x ^= x >>> 15;
	return x;
};
const selects = (c) => ((c.region === 'cctl' ? 0 : 1) << CCTL) | ((c.region === 's4' ? 0 : 1) << S4) | ((c.region === 's5' ? 0 : 1) << S5) | (c.rw << RW);
const SELECT_MASK = (1 << CCTL) | (1 << S4) | (1 << S5) | (1 << RW);

// clockstart=ms: pin S held high (Atari clock not running yet) until then;
// wobble=ms: then that long at 1.6x the bus period (oscillator settling)
const CLOCK_START = optNum('clockstart', 0) * 1e6, WOBBLE = optNum('wobble', 0) * 1e6;
function busInputs(t) {
	if (t < CLOCK_START) return ((0x0600 & ADDR_MASK) | selects(idle(0)) | (1 << PIN_S)) >>> 0;
	if (t < CLOCK_START + WOBBLE) {
		const ph = (t - CLOCK_START) % (T * 1.6);
		return ((0x0600 & ADDR_MASK) | selects(idle(0)) | ((mode === 'xl' ? ph >= T * 0.8 : !(ph >= RAS_GATE && ph < RAS_GATE + RAS_LOW)) ? 1 << PIN_S : 0)) >>> 0;
	}
	const k = Math.floor(t / T), ph = t - k * T;
	const cur = cycleAt(k), prev = cycleAt(k - 1);
	let v;
	if (ph < T_AH) v = (prev.addr & ADDR_MASK) | selects(prev);
	else if (ph < T_ADS) v = garbage(k, ph) & (ADDR_MASK | SELECT_MASK);
	else v = (cur.addr & ADDR_MASK) | selects(cur);
	// cctl=ns: CCTL settles this much later than the address (on the 800 it
	// comes through the personality board's 74LS138 after the 74LS42's S6);
	// until then it reads inactive (high)
	if (ph >= T_ADS && ph < T_ADS + CCTL_LATE) v |= 1 << CCTL;
	let data;
	if (prev.rw === 0 && ph < T_HW) data = prev.data;
	else if (cur.rw === 0 && ph >= HALF + T_MDS) data = cur.data;
	else data = garbage(k + 7, ph) & 0xff;
	v |= data << DATA_SHIFT;
	const pinS = mode === 'xl' ? ph >= HALF : !(ph >= RAS_GATE && ph < RAS_GATE + RAS_LOW);
	if (pinS) v |= 1 << PIN_S;
	return v >>> 0;
}

// ---- run ----
let applied = null;	// nothing applied yet: the first call sets every pin
function applyInputs(v) {
	const diff = applied === null ? 0x3ffffff : (applied ^ v) >>> 0;
	if (!diff) return;
	for (let p = 0; p < 26; p++) if (diff & (1 << p)) mcu.gpio[p].setInputValue(!!(v & (1 << p)));
	applied = v;
}
const driven = () => {
	let oe = 0, val = 0;
	for (let b = 0; b < 8; b++) {
		const g = mcu.gpio[DATA_SHIFT + b];
		if (g.outputEnable) oe |= 1 << b;
		if (g.outputValue) val |= 1 << b;
	}
	return { oe, val };
};

const results = { readsOk: 0, readsBad: 0, contention: 0, pollAnswered: false, pollBad: 0, pollCycles: 0, actionsBad: 0 };
const failures = [];
const fail = (msg) => { if (failures.length < 12) failures.push(msg); };
const pollDone = new Set();	// poll groups answered with $11

const END_SLACK = 50;
let nextCheck = { k: 0, stage: 0 };
const checkTimes = (k) => [k * T + HALF + 40, k * T + T - CHECK_EARLY, k * T + T + CHECK_LATE];
let readyAt = null, rd5At = null, rd5Up = false, rd5Drops = 0;
const READY_BY = optNum('readyby', Infinity) * 1e6, RD5_BY = optNum('rd5by', Infinity) * 1e6;
const readyOnly = opts.includes('readyonly');
// the menu loop sets cart_d5xx[0] = $11 as it starts (emulate_boot_rom)
let menuFlag = null;
if (mapPath) { try { menuFlag = symbolAt('cart_d5xx') - 0x20000000; } catch { menuFlag = null; } }
const maxNanos = optNum('maxms', 400) * 1e6;	// 400ms of simulated time is plenty

while (sim.clock.nanos < maxNanos) {
	const t = sim.clock.nanos;
	applyInputs(busInputs(t));
	const rd5High = mcu.gpio[RD5].outputEnable && mcu.gpio[RD5].outputValue;
	if (rd5At === null && rd5High) rd5At = t;
	if (rd5Up && !rd5High && readyAt === null) {
		rd5Drops++;
		fail(`RD5 ${mcu.gpio[RD5].outputEnable ? 'driven low' : 'not driven'} at ${(t / 1e6).toFixed(3)}ms, after rising at ${(rd5At / 1e6).toFixed(3)}ms and before the menu was served`);
	}
	rd5Up = rd5High;
	if (kStart === Infinity && rd5High && (menuFlag === null || mcu.sram[menuFlag] === 0x11)) {
		readyAt = t;
		if (readyOnly) break;
		kStart = Math.floor(t / T) + 20;
		nextCheck = { k: kStart, stage: 0 };
		if (engine) {
			// the firmware copies .ram_deferred at the menu's first command, which
			// this test skips: do that copy here
			const dStart = symbolAt('__ram_deferred_start__'), dEnd = symbolAt('__ram_deferred_end__'), dSrc = symbolAt('__ram_deferred_source__');
			mcu.sram.set(mcu.flash.subarray(dSrc - 0x10000000, dSrc - 0x10000000 + (dEnd - dStart)), dStart - 0x20000000);
			const base = symbolAt('cart_ram') - 0x20000000;
			for (let i = 0; i < 131072; i++) mcu.sram[base + i] = PAT(i);
			if (engine.name === 'emulate_atr400') {
				const win = symbolAt('atr_win') - 0x20000000, buf = symbolAt('atr_buf') - 0x20000000;
				for (let a = 0; a < 256; a++) mcu.sram[win + a] = a === 0xf9 ? 0 : WIN(a);
				for (let i = 0; i < 1024; i++) mcu.sram[buf + i] = BUF(i);
				mcu.sramView.setUint32(symbolAt('atr_go_seq') - 0x20000000, 0, true);
			}
			const ras = readRam32(symbolAt('ras_mode')) & 0xff;
			const forced = opts.find((x) => x.startsWith('fn='));	// control runs: force a variant
			const fn = forced ? forced.split('=')[1] : engine.name === 'emulate_standard_8k' || !ras ? engine.name : engine.name + '_ras';
			engine.fn = fn;
			mcu.core.registers[0] = engine.arg;
			mcu.core.PC = symbolAt(fn);
		}
	}
	// script actions (engine models): run as their cycle starts
	if (kStart !== Infinity) {
		const c = script[Math.floor(t / T) - kStart];
		if (c && c.action && !c.done) {
			c.done = true;
			const msg = c.action();
			if (msg) { results.actionsBad++; fail(`cycle ${Math.floor(t / T) - kStart}: ${msg}`); }
		}
	}
	// checks, in time order
	while (kStart !== Infinity && t >= checkTimes(nextCheck.k)[nextCheck.stage]) {
		const k = nextCheck.k, c = cycleAt(k), stage = nextCheck.stage, d = driven();
		if (k - kStart >= script.length) break;
		// scan: what the 6502 got in this read is what it writes back
		if (c.capture && stage === 1) c.capture.data = d.oe === 0xff ? d.val : garbage(k, 3) & 0xff;
		if (c.expect !== undefined && stage > 0) {
			if (d.oe === 0xff && d.val === c.expect) results.readsOk++;
			else { results.readsBad++; fail(`cycle ${k - kStart} ${c.what}: ${stage === 1 ? 'before' : 'after'} PHI2 fall data ${d.oe === 0xff ? '$' + d.val.toString(16) : 'not driven (oe ' + d.oe.toString(2) + ')'}, want $${c.expect.toString(16)}`); }
		} else if (c.poll !== undefined && stage === 1) {
			// while the cart is busy the 6502 reads an undriven bus and polls
			// again; any value but $11 is fine then (re-entering the menu loop
			// mid-cycle can leave the previous byte on the pins briefly)
			const g = c.group ?? 0;
			if (!pollDone.has(g)) {
				results.pollCycles++;
				if (d.oe === 0xff && d.val === c.poll) { pollDone.add(g); results.pollAnswered = true; }
			} else if (!(d.oe === 0xff && d.val === c.poll)) { results.pollBad++; fail(`cycle ${k - kStart} poll $d500 after ready: oe ${d.oe.toString(2)} val $${d.val.toString(16)}`); }
		} else if (c.expect === undefined && c.poll === undefined && !c.cartread && stage === 0 && d.oe !== 0) {
			results.contention++;
			fail(`cycle ${k - kStart} ${c.rw ? 'read' : 'write'} $${c.addr.toString(16)} (${c.region}): cart drives the bus (oe ${d.oe.toString(2)})`);
		}
		nextCheck = stage < 2 ? { k, stage: stage + 1 } : { k: k + 1, stage: 0 };
	}
	if (kStart !== Infinity && Math.floor(t / T) > kStart + script.length + END_SLACK) break;
	if (mcu.core.waiting) sim.clock.tick(Math.max(1, Math.min(sim.clock.nanosToNextAlarm, 10)));
	else sim.clock.tick(mcu.core.executeInstruction() * 1e9 / mcu.clkSys);
}

const reads = script.filter((c) => c.expect !== undefined).length;
const groups = new Set(script.filter((c) => c.poll !== undefined).map((c) => c.group ?? 0));
if ([...groups].some((g) => !pollDone.has(g))) results.pollAnswered = false;
const actions = script.filter((c) => c.action).length, actionsRun = script.filter((c) => c.done).length;
const timingOk = readyAt !== null && readyAt <= READY_BY && rd5At !== null && rd5At <= RD5_BY && rd5Drops === 0;
if (readyAt !== null && readyAt > READY_BY) fail(`menu served at ${(readyAt / 1e6).toFixed(2)}ms, want by ${READY_BY / 1e6}ms`);
if (rd5At !== null && rd5At > RD5_BY) fail(`RD5 high at ${(rd5At / 1e6).toFixed(2)}ms, want by ${RD5_BY / 1e6}ms`);
const ok = timingOk && (readyOnly || (results.readsBad === 0 && results.contention === 0 && results.actionsBad === 0 && actionsRun === actions && (engine || results.pollAnswered) && results.pollBad === 0 && results.readsOk === 2 * reads));
const g = (n) => (symbols[n] !== undefined ? readRam32(symbols[n]) : '?');
const ms = (t) => (t === null ? 'never' : (t / 1e6).toFixed(2) + 'ms');
console.log(`${uf2Path.split(/[\\/]/).pop()}${engine ? `  ${engine.fn}(${engine.arg})` : ''}  pin S = ${mode === 'xl' ? 'PHI2 (XL/XE)' : `RASTIME (400/800, low ${RAS_LOW}ns)`}  period ${T.toFixed(1)}ns  tADS ${T_ADS}ns${CLOCK_START ? `  clock from ${CLOCK_START / 1e6}ms` : ''}  ${resetOpt === 'por' ? 'power-on' : 'RUN pin'} reset`);
console.log(`  RD5 high at ${ms(rd5At)}${rd5Drops ? `, dropped ${rd5Drops}x` : ''}; menu served at ${ms(readyAt)} simulated;  firmware: ras_mode=${g('ras_mode') === '?' ? '?' : g('ras_mode') & 0xff} measured low/period=${g('measured_s_low')}/${g('measured_s_period')} cycles, sample delay ${g('ras_sample_delay')}`);
if (!readyOnly) {
console.log(`  cart/CCTL reads correct: ${results.readsOk / 2}/${reads}  (wrong ${results.readsBad})`);
console.log(`  bus driven during other cycles: ${results.contention}`);
if (actions) console.log(`  firmware state checks: ${actionsRun - results.actionsBad}/${actions} passed`);
if (!engine) console.log(`  $D5DF command -> $D500 = $11 handshake: ${results.pollAnswered ? `answered after ${results.pollCycles} polls` : 'NO ANSWER'}${results.pollBad ? `, ${results.pollBad} bad polls` : ''}`);
}
if (symbols.boot_rom !== undefined && !engine) {
	const b = symbols.boot_rom - 0x20000000, toAscii = (c) => String.fromCharCode(c < 0x40 ? c + 0x20 : c < 0x60 ? c - 0x40 : c);
	console.log(`  menu credits line: "${[...mcu.sram.subarray(b + BANNER_GAP[0], b + BANNER_GAP[1] + 18)].map(toAscii).join('')}"`);
}
if (opts.includes('scan') && mapPath) {
	const d5 = symbolAt('cart_d5xx') - 0x20000000, ok = symbolAt('scan_ok') - 0x20000000;
	console.log(`  scan map: "${String.fromCharCode(...mcu.sram.subarray(d5 + 0x60, d5 + 0x60 + 40))}"`);
	console.log(`  good echoes per delay: ${Array.from({ length: 32 }, (_, i) => mcu.sramView.getUint32(ok + 4 * i, true)).join(' ')}`);
}
for (const f of failures) console.log('    ' + f);
console.log(`  => ${ok ? 'PASS' : 'FAIL'}`);
const wantPass = expectation !== 'expect-fail';
process.exit(ok === wantPass ? 0 : 1);
