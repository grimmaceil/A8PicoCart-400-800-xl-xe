# A8PicoCart (UnoCart on a Raspberry Pi Pico clone)

> **This fork (A8PicoCart-400-800-xl-xe) is adding support for the Atari 400 and
> 800. Work in progress:** on a real 800 the menu and 8K carts start every
> time, and 19 of the 29 ATR disks tested play, multi-part loads included;
> the 800XL needs work on ATRs. Status, hardware findings, test log, next
> steps and credits:
> **[docs/400-800-PORT.md](docs/400-800-PORT.md)**.
>
> Same PCB and Pico clone as the original; only the firmware changes.
> **To flash:** cart out of the Atari, hold the Pico's BOOTSEL button while
> plugging it into a PC by USB, and copy
> [`firmware/a8_pico_cart.uf2`](firmware/a8_pico_cart.uf2) to the
> `RPI-RP2` drive that appears. It comes back as `A8-PICOCART`: copy your
> `.CAR`/`.ROM`/`.XEX`/`.ATR` files there and eject it before unplugging.
> Full steps, the build's md5 and usage notes (OPTION on an XL/XE, getting
> back to the menu): [firmware/README.md](firmware/README.md).
>
> On an XL/XE the bus
> timing is the original's: the XL/XE emulation loops compile to the same
> instructions as upstream's, except Microcalc, which no longer calls a
> divide routine in flash in the middle of a bus cycle.
>
> **Why the original fails on a 400/800.** On the XL/XE, cartridge pin S is
> PHI2, the clock the cart times every bus cycle from. On a stock 400 or 800,
> pin S carries **RASTIME** instead (400: Z104C on the motherboard; 800: the
> personality board): NAND(PHI1, PHI2 delayed ~100ns by an LC delay line).
> It falls when PHI2 falls, is low for only ~100ns, and is high for the rest
> of the cycle. The firmware took its rise for "PHI2 high", ~100ns into PHI1,
> and read the address bus and S4/S5/CCTL before they had settled. The result
> was wrong bytes, missed menu commands, and the cart driving the data bus
> during CPU writes to RAM: the garbled menu, freezes and crashes reported on
> 400/800s.
>
> **What the firmware does now**
> - At start-up it measures pin S. PHI2 is low half the cycle; RASTIME is
>   low for under a third. On a 400/800 it times each bus cycle from the pin S
>   fall (= PHI2 falling) and reads the bus ~200ns later, when the address is
>   valid, putting data on the bus as early as the XL/XE code does
>   (`bus_timing.h`, `cart_engines.h`).
> - It serves the menu sooner after power-on. A 400/800 releases reset ~30-40ms
>   after power-on and looks for a cartridge at once, while the Pico spent tens
>   of ms copying and clearing RAM before `main()` at its slow boot clock.
>   That work is now done after the clock is raised (`memmap_custom.ld`).
> - It drives RD4/RD5 at 12mA. The 800 pulls them down with 680 ohms
>   (R108/R109), more than the Pico's default 4mA can hold high comfortably.
> - At menu start, on a 400/800, it **scans its bus sample point** with the
>   menu's help (the menu echoes test reads back) and uses the middle of the
>   window that works on that machine; the map shows on the menu's row 22.
>   The menu re-sends any command the cart missed.
> - **ATR files on every machine, through the OS's own SIO routine.**
>   Upstream's XL/XE ATR mode loaded a patched OS into the RAM under the OS
>   ROM, which a 400/800 doesn't have and which XL/XE programs may want. Now
>   the cart traps the ROM OS's own SIO routine for D1: (through VIMIRQ) on
>   all machines, with the trap's code in the cart's $D5xx window: no Atari
>   RAM used, no OS ROM needed in the firmware. The Pico's second core serves
>   the bus while the first reads and writes the ATR. Meant for software that
>   uses the OS's SIO routine (the OS boot, most boot disks, DOS 2.x and
>   MyDOS); custom SIO loaders, fast loaders and copy protection can't be
>   reached from the cartridge port on any Atari (use an SIO device for
>   those). On an XL/XE hold OPTION for games that need BASIC off. See
>   [docs/atr-400-800.md](docs/atr-400-800.md).
>
> **Limits.** ATR only through the OS's SIO (above). A 400 or 800 with the
> "PHI2 on pin S" modification (or an Incognito/RAMROM board that provides
> PHI2) is detected as an XL and works as before. Carts over 128K are
> unsupported, as upstream.
>
> **Testing.** By building; by comparing the XL/XE code instruction by
> instruction with the original; by running the firmware in an RP2040
> emulator against simulated XL/XE and 400/800 buses
> ([tests/README.md](tests/README.md)); the ATR mode also in Altirra with the
> real 400/800 OS ROMs; and on a real 800 and 800XL (test log in
> [docs/400-800-PORT.md](docs/400-800-PORT.md)).
>
> **Credits.** A8PicoCart by Robin Edwards (electrotrains); XEX loader and
> OS modifications by Jonathan Halliday; Altirra LLE OS by Avery Lee, used
> by upstream's XL/XE ATR mode (no longer in this fork; see Credits below). 400/800 work in this fork by grimmaceil, developed with
> Claude (Anthropic). Upstream has no licence file. Citation:
> [CITATION.cff](CITATION.cff); sources:
> [docs/400-800-PORT.md#references](docs/400-800-PORT.md#references).
>
> **Building.** `./build.sh` (Linux/WSL) with Pico SDK 1.5.1, CMake and the
> Arm GNU toolchain; tests: `tests/run_tests.sh` and `tests/sim/run_all.sh`
> (and, with Altirra and the 400/800 OS ROMs, `tests/altirra/run_all.py`).

The A8PicoCart is a multi-cart for the Atari 8-bit (XL/XE) which you can make at home with only basic soldering skills.
It is based on my earlier UnoCart design but uses a very inexpensive Raspberry Pi Pico clone (£2-3) for an easy build.

When plugged into a PC by USB it becomes a Mass Storage device allowing ROM/CAR/XEX & ATR files to be copied to the cartridge.
When plugged into an Atari these files are shown on the menu and the device will either emulate the selected cartridge type or
act as a XEX file launcher. It also has (very) limited support for ATR files allowing you to do some programming and save your
work to an ATR file.

This page contains everything you need to build the project - firmware to flash to your purple Pico clone, Kicad PCB design files to make a PCB and 3d print files for a nice case. The source code for everything is also here. There is also a manual detailing the full capabilities of the cartridge.

If you build an A8PicoCart consider donating to help fund this and my future projects:

<a href="https://www.paypal.com/donate/?hosted_button_id=L92YLK2PJH4Z2" target="_blank"><img src="./images/githubbutton_pp.svg" height="30px"/></a>

<img src="./images/800xl.jpg" alt="Cased A8PicoCart in a 800xl" width="600">
<img src="./images/menu.jpg" alt="A8PicoCart Menu" width="600">

## Quick Start

Get yourself a purple Raspberry Pi Pico clone (see [this thread](https://forums.raspberrypi.com/viewtopic.php?t=337976) for details) and order a PCB using the KiCad board files provided. You have a choice of two PCB designs - the XE design is for use uncased, with the Pico on the top surface. The XL/XE version is desgined to be mounted in a case (though can be used uncased too) with the Pico on the bottom/back surface. Once you have the Pico clone and PCB, solder the pico as pictured below, depending on your PCB version. Program the firmware onto the device by pressing BOOTSEL on the board and connecting to USB on a PC and drag the firmware (UF2 file) onto the device. It should then remount as A8-PICOCART so you can copy Atari CAR & XEX files to it. Unmount, then plug into your Atari and play! Optionally solder a reset button to reset back to the menu.

**Note**: this project does not work with the official green RPi Pico board. Although the official board has the same
number of physical pins (and will therefore fit in the PCB) - the actual pin functions are different and attempting to use
it may damage the Pico and/or your Atari. The purple clones are cheaper and have a greater number of usuable GPIO pins - 
this is required for the cartridge port emulation to work.

**Warning**: always disconnect from PC/USB before plugging into your Atari or you will damage your Atari and/or PC. This warning mainly
applies to the XE/uncased version of the PCB. The newest version of the XL/XE board makes it physically impossible to connect USB when the
cartridge is inserted in an Atari.

<img src="./images/pcbs2.jpg" alt="Purple Pico mounted on the PCBs" width="600">
<img src="./images/USB_mode.png" alt="USB Mass Storage mode" width="600">

## Inserting the cartridge

Depending on which PCB you choose the Pico clone may be mounted on the front or back of the PCB. When you insert
the cartridge in the Atari make sure the "S..A" side of the cartridge edge (NOT the "1..15" side) is facing upwards (XE) or towards you (XL).

## Purple Pico clones

The firmware is designed for the Purple Pico clones with USB C connector and 16Megs of flash and a single button (BOOTSEL).
I've received these devices with two different types of SPI flash chips - Winbond and (slower) Z-bit. The firmware has been tested with both types.

The project defines a custom board with a higher value for PICO_FLASH_SPI_CLKDIV so it supports the slower Z-bit flash.

Be aware that it's possible you might get one with another type of flash memory chip that has not been tested.

## Reset button

You can solder a push button to the cartridge to get back to the menu and avoid wear on your Atari power switch.
When you reset the cartridge the Atari will crash - just push reset on the Atari itself to get back to the menu.

The button used is a 6x6mm thru-hole tactile momentary switch. If you are going to print a case, then 9mm+ height is suitable.
When you solder the button to the PCB - make sure the lower two holes in the PCB are bridged only when the button is pressed.

It works simply by pulling the RUN pin on the pico clone to ground to reset.

## 3D print files

The STL files can be used to print a 3 part (front, back and logo) cartridge shell. The 2-tone logo is achieved by
changing the filament at the correct z-position when printing a8pico_logo.stl. You'll also need two M3 15mm screws.

<img src="./images/3d_print_case_v2.jpg" alt="Cased A8PicoCart" width="480">
<img src="./images/3d_print_case_v2_end.jpg" alt="Cased A8PicoCart" width="480">

## Changelog

* 7 Oct 2023 - Add new PCB & case design files to make it impossible to insert USB when plugged into Atari. Add support for Microcart (CAR type 52) cartridges. Updated manual.
* 29 Oct 2023 - Adds 3 new cartridge types (thanks to ascrnet)
* 27 Nov 2026 - (A8PicoCart-400-800 fork) Atari 400/800 work in progress: RASTIME bus timing, faster power-on, stronger RD4/RD5, late-CCTL sampling, ATR prototype for the 400/800, on-screen and USB diagnostics, emulator-based tests. See docs/400-800-PORT.md.

## Credits

* Design, hardware and firmware by Robin Edwards (electrotrains at atariage)
* XEX loader and OS modifications by Jonathan Halliday (flashjazzcat at atariage)
* Altirra LLE OS used with permision from Avery Lee (phaeron at atariage)

