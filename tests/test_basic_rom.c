// Host test for basic_rom.c: which file in /BASIC-ROM is used, and where its
// 8K image starts (a .CAR's 16-byte header is skipped).
#include <stdio.h>
#include <string.h>
#include "basic_rom.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL line %d: %s\n", __LINE__, #cond); fails++; } } while (0)

int main(void)
{
	static const uint8_t car[16] = { 'C', 'A', 'R', 'T', 0, 0, 0, 1 };
	static const uint8_t notcar[16] = { 'X', 'A', 'R', 'T' };
	static uint8_t image[8192];

	// .rom before .bin before .car, any case; nothing else
	CHECK(basic_rom_rank("ATARIBAS.ROM") == 0);
	CHECK(basic_rom_rank("basic revc.rom") == 0);
	CHECK(basic_rom_rank("BASIC.BIN") == 1);
	CHECK(basic_rom_rank("Atari BASIC (rev C).car") == 2);
	CHECK(basic_rom_rank("README.TXT") == -1);
	CHECK(basic_rom_rank(".rom") == -1);
	CHECK(basic_rom_rank("ROM") == -1);
	CHECK(basic_rom_rank("GAME.ATR") == -1);

	// raw images: exactly 8K, from the start
	CHECK(basic_rom_offset("B.ROM", 8192, car) == 0);
	CHECK(basic_rom_offset("B.BIN", 8192, notcar) == 0);
	CHECK(basic_rom_offset("B.ROM", 16384, car) == -1);
	CHECK(basic_rom_offset("B.BIN", 8208, car) == -1);
	// CAR: 16-byte header + 8K, the header starting "CART"
	CHECK(basic_rom_offset("B.CAR", 8208, car) == 16);
	CHECK(basic_rom_offset("B.CAR", 8208, notcar) == -1);
	CHECK(basic_rom_offset("B.CAR", 8192, car) == -1);
	CHECK(basic_rom_offset("B.CAR", 16400, car) == -1);
	CHECK(basic_rom_offset("B.TXT", 8192, car) == -1);

	// a cartridge to the OS: $BFFC = 0
	memset(image, 0xFF, sizeof(image));
	CHECK(!basic_rom_image_ok(image));
	image[0x1FFC] = 0;
	CHECK(basic_rom_image_ok(image));

	// the README: plain ASCII, DOS line ends
	CHECK(strstr(basic_rom_readme, "OPTION") != NULL);
	for (const char *p = basic_rom_readme; *p; p++)
		CHECK((*p >= 32 && *p < 127) || (*p == '\r' && p[1] == '\n') || (*p == '\n' && p[-1] == '\r'));

	printf("test_basic_rom: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
	return fails != 0;
}
