/**
 * Picking and checking the 400/800's BASIC image (basic_rom.h).
 */

#include <ctype.h>
#include <string.h>
#include "basic_rom.h"

// name ends in ext (lower case), in any case, after at least one character
static bool ends_with(const char *name, const char *ext)
{
	size_t n = strlen(name), e = strlen(ext);
	if (n <= e)
		return false;
	for (size_t i = 0; i < e; i++)
		if (tolower((unsigned char)name[n - e + i]) != ext[i])
			return false;
	return true;
}

int basic_rom_rank(const char *name)
{
	if (ends_with(name, ".rom")) return 0;
	if (ends_with(name, ".bin")) return 1;
	if (ends_with(name, ".car")) return 2;
	return -1;
}

int basic_rom_offset(const char *name, uint32_t size, const uint8_t *head)
{
	int rank = basic_rom_rank(name);
	if (rank == 0 || rank == 1)
		return size == BASIC_ROM_SIZE ? 0 : -1;
	if (rank == 2)
		return size == CAR_HEADER_SIZE + BASIC_ROM_SIZE && memcmp(head, "CART", 4) == 0 ? CAR_HEADER_SIZE : -1;
	return -1;
}

bool basic_rom_image_ok(const uint8_t *image)
{
	return image[0x1FFC] == 0;
}

const char basic_rom_readme[] =
	"BASIC-ROM: BASIC for disk images on an Atari 400 or 800\r\n"
	"\r\n"
	"Put one 8K BASIC cartridge image in this folder: a .ROM or .BIN file\r\n"
	"(8192 bytes), or a .CAR file (the cart skips its 16-byte header). If\r\n"
	"there are several, the cart takes a .ROM first, then a .BIN, then a .CAR.\r\n"
	"The cart doesn't come with BASIC: use your own copy.\r\n"
	"\r\n"
	"On a 400 or 800, hold OPTION while you choose a disk image (.ATR) in the\r\n"
	"menu, until the screen changes: the cart is then the BASIC cartridge\r\n"
	"too, and disks that need BASIC boot into it. Without OPTION, BASIC stays\r\n"
	"out (games get the RAM).\r\n"
	"\r\n"
	"An XL or XE uses its own built-in BASIC instead (hold OPTION the same\r\n"
	"way). The cart makes this folder when it's plugged into USB, if it\r\n"
	"isn't there.\r\n";
