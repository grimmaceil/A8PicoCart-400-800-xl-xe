/**
 * The BASIC cartridge for disk images on a 400/800 (atari_cart.c,
 * load_basic_rom; docs/atr-400-800.md).
 *
 * A 400/800 has no built-in BASIC: it's a cartridge, and this cart takes the
 * slot. So the user puts an 8K BASIC image in /BASIC-ROM on the cart, and
 * when an ATR is started with OPTION held, the cart shows that image at
 * $A000 in place of its own ROM. Picking and checking the file is here,
 * free of Pico SDK and FatFs headers, so it can be unit tested on a PC
 * (tests/test_basic_rom.c).
 */

#ifndef __BASIC_ROM_H__
#define __BASIC_ROM_H__

#include <stdbool.h>
#include <stdint.h>

#define BASIC_ROM_DIR		"/BASIC-ROM"
#define BASIC_ROM_SIZE		8192
#define CAR_HEADER_SIZE		16

// Which file in BASIC_ROM_DIR to use: the lowest rank wins (*.rom 0, then
// *.bin 1, then *.car 2); -1 for any other name.
int basic_rom_rank(const char *name);

// Where the 8K image starts in the file: 0 (.rom, .bin: 8192 bytes), 16
// (.car: 8208 bytes, its header starting "CART", skipped), or -1 if the file
// can't be an 8K image. head is the file's first 16 bytes (or fewer, if
// size is smaller).
int basic_rom_offset(const char *name, uint32_t size, const uint8_t *head);

// The image is one the OS takes for a cartridge: $BFFC (offset $1FFC) = 0.
bool basic_rom_image_ok(const uint8_t *image);

// /BASIC-ROM/README.TXT, made with the folder (basic_rom_folder_init)
extern const char basic_rom_readme[];

#endif
