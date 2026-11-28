# Tests

None of these need an Atari. They check the firmware's bus timing, which is
what differs between the XL/XE and the 400/800 (see
`source/Pico VSCode Project/a8_pico_cart/bus_timing.h`).

Build first: `./build.sh` (Linux/WSL, Pico SDK 1.5.1) puts
`build/a8_pico_cart.uf2` and its `.elf.map` in `build/`.

## Unit tests: `run_tests.sh`

Host `gcc` tests of `bus_timing_classify()`, the rule that tells PHI2 (XL/XE)
from RASTIME (400/800) on cartridge pin S and picks the bus sample point, and
of `atr_sio.c`, the drive behind the 400/800 ATR mode
([docs/atr-400-800.md](../docs/atr-400-800.md)): every disk command on
in-memory SD, ED, DD and 512-byte-sector images. And of `basic_rom.c`: which
file in `/BASIC-ROM` is the 400/800's BASIC (`*.rom`, then `*.bin`, then
`*.car` without its header), and the README the firmware writes there.

## Bus simulation: `sim/run_all.sh`

Runs the real UF2 in [rp2040js](https://github.com/wokwi/rp2040js) (Wokwi's
RP2040 emulator, MIT) and drives the cartridge port like an Atari, in
nanoseconds: PHI2 or RASTIME on pin S; address, S4/S5, CCTL and R/W
deliberately garbage until 140ns into PHI1; CPU write data from PHI2+100ns.
Each run checks that the cart drives the right byte from 70ns before PHI2
falls until 5ns after, never drives the bus on other cycles, captures CCTL
writes, and answers the menu's `$D5DF` command handshake.

- the menu loop on a 400/800 bus (RASTIME low 70/100/130ns, NTSC and PAL,
  slow address) and on an XL/XE bus
- the cartridge loops (standard 8K, XEGS, Atarimax, MegaCart, XEX loader),
  white box: `cart_ram` is filled with a pattern and the CPU is pointed at
  the loop
- the 400/800 ATR mode's bus loop (`emulate_atr400`, core 1's), white box,
  also at the timing margins: the boot ROM while visible and nothing while
  hidden (RD5 low), the $D5xx window and its registers, the data port,
  and `AW_GO`, with the script playing core 0 through the firmware's RAM
- controls that must fail: upstream firmware, and the XL/XE loops, on a
  400/800 bus

- the menu's real first commands (READ_CUR_DIR, GET_DIR_ENTRY) against a
  real flash file system (`fs=sim/flashfs.img dirtest=N:NAME`; the image is
  built by `run_tests.sh` with `mkflashfs.c`, from the repo's own FatFs)
- the 800's slower CCTL decode (`cctl=ns`) and an Atari clock that starts
  late or settles (`clockstart=ms`, `wobble=ms`), or never starts
- power-up: RD5 rises first thing in `main()` (`rd5by=ms`) and stays high
  until the menu is served (`readyby=ms`), even with no Atari clock
  (`readyonly`: stop there). `reset=por` makes it a power-on (the firmware
  then measures the bus until 200ms after boot); the default, `reset=run`,
  looks like the RUN pin (rp2040js doesn't model CHIP_RESET)
- `badcmd`: ACTIVATE_CART ($FF) with nothing chosen, as a misread command
  byte would be, must be refused with a message, not switch the cart off

Each run's script starts once the menu loop has started (`cart_d5xx[0]` =
$11, found through the map file); without a map file (the upstream
control), once RD5 goes high.

Needs Node 18+. The first run installs rp2040js and downloads the RP2040 B1
bootrom data from the rp2040js repository (`sim/bootrom.ts`, not committed).
Put an upstream build at `build/baseline/a8_pico_cart.uf2` to include the
upstream control (checked against upstream's own `rom.h`, from git).
`node sim/bus_sim.mjs <uf2> <xl|ras> <expect-pass|expect-fail> <map>` also
takes `tads=` (address settle, ns), `td=` (RASTIME low, ns), `period=`,
`setup=` (when data must be on the bus), `cctl=`, `clockstart=`, `wobble=`,
`readyby=`, `rd5by=`, `readyonly`, `reset=`, `badcmd`, `maxms=` (simulated time limit), `rom=`
(another `rom.h`), `fs=`, `dirtest=`, `engine=NAME[:arg]` and `fn=` to probe
margins and reproduce problems.

What the simulation can't do: rp2040js isn't cycle-exact and models no
analogue effects or flash timing; it can't emulate flash writes (so no
USB-mode tests); and it only knows the bus timing you give it. A bus where
CCTL settled with the address passed here while a real 800 hung, until
`cctl=` existed.

## Flash file system images: `mkflashfs.c`

`mkflashfs out.img file...` builds the cart's flash file system (flash_fs's
sector map at 1MB plus a FAT volume made by the repo's FatFs) on a PC, for
`bus_sim.mjs fs=`. `run_tests.sh` builds it and makes `sim/flashfs.img`.

The emulator is instruction-accurate, not cycle-exact, and doesn't model the
analogue side (bus capacitance, buffer delays beyond the fixed setup
allowance), so a pass here is evidence, not proof: the real test is an
Atari 400 or 800.

## XL/XE unchanged: `xl_identity.sh`

WSL/Linux, after `./build.sh`. Builds upstream (`fb0b361`) once into
`~/a8pc-upstream-build` and compares every bus loop upstream has
(`emulate_*`, `feed_XEX_loader`) with this build, instruction by instruction,
with addresses normalised. `emulate_microcalc` is the one expected
difference (no `% 5`, see docs/400-800-PORT.md).

## Static timing: `critical_path.py`

Reads `arm-none-eabi-objdump -d` output and reports, for each emulation loop,
the worst-case cycles from seeing PHI2 (or, for the 400/800 loops, sampling
the bus) to driving the data bus.

## The ATR mode in Altirra: `altirra/run_all.py`

Windows, with [Altirra](https://www.virtualdub.org/altirra.html) (4.40) and
your own OS ROMs in `altirra/roms` (see its README; nothing is committed),
found by CRC: the 400/800 OS rev. A and B, NTSC and PAL, and the XL/XE OS
rev. 2 or 3. Missing ones are skipped.

    python tests/altirra/run_all.py --rom build/rom/A8PicoCart.rom [--osdir DIR] [--games DIR] [--only TEXT]

Runs the boot ROM's real 6502 code against the real OS ROMs, with an Altirra
custom device (`altirra/a8pc400.atdevice.in`) modelling the cartridge. The
test disk (`altirra/atrtest.asm`, built by `altirra/mkatrtest.py` as SD, ED
and DD images) boots through the SIO trap and checks SIO through it, then
again after a warm start:
- on an 800 at 16K to 48K, with each 400/800 OS;
- on an 800XL with the XL OS (64K, BASIC on at power-on, as when a user
  switches on): every machine uses the trap, and the cart's start-up stub
  must turn BASIC off, also through the RESET pass;
- from the menu, on an 800 and an 800XL (the menu must open the ATR and
  mount it for the trap, and the disk must then boot);
- on an 800XL with OPTION held as the ATR starts (a copy of the ROM whose
  stub reads 0 for CONSOL: a debugger breakpoint runs its commands too
  late): BASIC must stay on, and the OS must start it after the boot;
- on an 800 with a BASIC image in the cart's `/BASIC-ROM` (a stand-in
  cartridge, `fake_basic`: no BASIC is distributed with the tests): with
  OPTION held the cart must show it at $A000 and the OS start it after the
  boot; with OPTION up, or OPTION held and no image, the test disk must run
  as before.

`--games` adds your own boot disks (25 seconds each, a screenshot each).
That only shows whether each disk command succeeded; games that crash later
pass. For a real comparison use the survey:

    python tests/altirra/survey.py --atrs DIR [--secs 45] [--first N --last N] [--out DIR]

It boots each disk through the trap and from a plain drive (no cartridge),
on an 800 with OS rev. B, for the same time, screenshots both, and lists
the disk commands served, those that went past the trap, where the 6502
was at the end, and whether either run's CPU stopped (a jam opcode; both
runs have the debugger on). `altirra/shotsheet.ps1` then puts each pair of
screenshots side by side, 8 disks per sheet. A disk that stops from the
plain drive too is the image or the game. Results:
[../docs/atr-survey.md](../docs/atr-survey.md).

Altirra runs minimised, in portable mode with its own settings file, and is
stopped if an error box appears. `build/rom/A8PicoCart.rom` and `.lab` come
from MADS (`mads A8PicoCart.asm -o:... -t:...`); `$ALTIRRA` and `$MADS`
locate the tools. Altirra checks the 6502 and OS side only: it knows nothing
of the cartridge's real bus timing.
