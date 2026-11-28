# Firmware

`a8_pico_cart.uf2`: the A8PicoCart firmware with Atari 400/800 support, for
the same purple Pico clone and PCB as the original A8PicoCart.

| | |
|---|---|
| Built from | commit `f81d94d` (2026-11-28) |
| md5 | `7f8e6d733be4fccf6eee696b20799549` |
| Tested on | an Atari 800 (OS rev. B NTSC, 48K) and an 800XL; results in [../docs/400-800-PORT.md](../docs/400-800-PORT.md) and [../docs/atr-survey.md](../docs/atr-survey.md) |
| Previous | `ef40fd3`, md5 `19d321493de886a8da2a4c7f488dfcdd` (in git history: `git show aed0d15:firmware/a8_pico_cart.uf2`) |

## Flashing

1. **Take the cartridge out of the Atari.** Never connect USB while the cart
   is in a powered Atari.
2. **Hold the Pico's BOOTSEL button and plug it into the PC by USB**, then
   let go. A drive called `RPI-RP2` appears.
   - Already running this firmware? Instead of BOOTSEL you can eject the
     `A8-PICOCART` drive, open the cart's USB serial port (e.g. `COM4` on
     Windows, any speed) and send `B`: it restarts into `RPI-RP2`.
3. **Copy `a8_pico_cart.uf2` to `RPI-RP2`.** The Pico restarts by itself and
   comes back as a drive called `A8-PICOCART`. Files already on the cart
   stay there: flashing doesn't touch them.
4. **Copy your files to `A8-PICOCART`**: `.CAR`, `.ROM`, `.XEX` and `.ATR`,
   in folders if you like.
5. **Eject the drive before unplugging** (in Windows: right-click, Eject).
   The cart writes its file table a moment after the last copy; pulling it
   out too soon can lose files.
6. **With the Atari switched off, insert the cart, then switch on.** The menu
   comes up.

To check the download: `certutil -hashfile a8_pico_cart.uf2 MD5` (Windows)
or `md5sum a8_pico_cart.uf2` (Linux/macOS) should print the md5 above.

## Using it

- **Disk images (`.ATR`)** boot through the computer's own disk routine, on
  every machine. Most single- and multi-part games load; programs with their
  own fast loaders or copy protection can't work from a cartridge (use an
  SIO device for those). Details: [../docs/atr-survey.md](../docs/atr-survey.md).
- **On an XL/XE, hold OPTION** while the menu restarts the computer into a
  disk image, to switch BASIC off, as with a real drive. Don't hold it for
  disks that need BASIC.
- **On a 400/800**, BASIC is a cartridge, so disks that need BASIC can't
  run with this cart in the slot.
- **Back to the menu:** press the cart's reset button (if fitted), then the
  Atari's RESET. This works almost every time on the 800XL and about 1 in 3
  times on the 800; otherwise switch the Atari off and on.
- **Carts over 128K** (e.g. 1MB MaxFlash) aren't supported.
- The line before "Electrotrains 2023" on the menu's title is a diagnostic
  (bus timing, or the command log after RESET); on a 400/800 the menu's row
  22 shows the bus timing scan. How to read them:
  [../docs/400-800-PORT.md](../docs/400-800-PORT.md#reading-the-diagnostics).
