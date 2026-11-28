/*
 * Builds an A8PicoCart flash file system image on a PC, so the bus simulation
 * can run the menu's real commands (directory reads, opening files) against
 * the firmware's own FatFs and flash_fs code.
 *
 *   mkflashfs <out.img> <file>...
 *
 * The image is the cart's flash from HW_FLASH_STORAGE_BASE (1MB) on: flash
 * sectors 0-14 hold flash_fs's sector map ("RHE!FS30" header, then one entry
 * per 512-byte FAT sector: flash sector << 3 | 512-byte slot), data from
 * sector 15. The FAT volume is made by the repo's FatFs (fatfs/ff.c) with the
 * firmware's settings, as create_fatfs_disk() would.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "diskio.h"

#define NUM_FAT_SECTORS	30716
#define MAP_SECTORS		15
static uint8_t disk[NUM_FAT_SECTORS][512];

DSTATUS disk_initialize(BYTE pdrv) { (void)pdrv; return 0; }
DSTATUS disk_status(BYTE pdrv) { (void)pdrv; return 0; }
DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
	(void)pdrv;
	if (sector + count > NUM_FAT_SECTORS) return RES_PARERR;
	memcpy(buff, disk[sector], count * 512);
	return RES_OK;
}
DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
	(void)pdrv;
	if (sector + count > NUM_FAT_SECTORS) return RES_PARERR;
	memcpy(disk[sector], buff, count * 512);
	return RES_OK;
}
DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
	(void)pdrv;
	switch (cmd) {
	case CTRL_SYNC: return RES_OK;
	case GET_SECTOR_COUNT: *(LBA_t *)buff = NUM_FAT_SECTORS; return RES_OK;
	case GET_SECTOR_SIZE: *(WORD *)buff = 512; return RES_OK;
	case GET_BLOCK_SIZE: *(DWORD *)buff = 1; return RES_OK;
	}
	return RES_PARERR;
}

static int die(const char *what, int res) { fprintf(stderr, "mkflashfs: %s failed (%d)\n", what, res); exit(1); }

int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "usage: mkflashfs <out.img> <file>...\n"); return 2; }
	static BYTE work[FF_MAX_SS];
	FATFS fs;
	FRESULT r;
	if ((r = f_mkfs("", 0, work, sizeof work)) != FR_OK) die("f_mkfs", r);
	if ((r = f_mount(&fs, "", 1)) != FR_OK) die("f_mount", r);
	f_setlabel("A8-PICOCART");
	for (int i = 2; i < argc; i++) {
		FILE *in = fopen(argv[i], "rb");
		if (!in) { perror(argv[i]); return 1; }
		const char *name = strrchr(argv[i], '/');
		name = name ? name + 1 : argv[i];
		FIL f;
		if ((r = f_open(&f, name, FA_CREATE_ALWAYS | FA_WRITE)) != FR_OK) die(name, r);
		static uint8_t buf[65536];
		size_t n;
		while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
			UINT bw;
			if ((r = f_write(&f, buf, (UINT)n, &bw)) != FR_OK || bw != n) die("f_write", r);
		}
		f_close(&f);
		fclose(in);
	}
	f_mount(0, "", 0);

	// flash_fs layout: map, then each non-empty FAT sector in the next free slot
	static uint8_t img[(MAP_SECTORS + NUM_FAT_SECTORS / 8 + 1) * 4096];
	memset(img, 0xFF, sizeof img);
	uint8_t *map = img;
	memset(map, 0, MAP_SECTORS * 4096);
	memcpy(map, "RHE!FS30", 8);
	uint32_t slot = MAP_SECTORS * 8, last = 0;
	static const uint8_t zero[512];
	for (int s = 0; s < NUM_FAT_SECTORS; s++) {
		if (!memcmp(disk[s], zero, 512)) continue;	// unmapped reads as zeros
		uint16_t entry = (uint16_t)slot;	// (sector << 3) | offset
		map[8 + 2 * s] = entry & 0xFF;
		map[8 + 2 * s + 1] = entry >> 8;
		memcpy(img + slot * 512, disk[s], 512);
		last = ++slot;
	}
	size_t size = ((last * 512 + 4095) / 4096) * 4096;
	FILE *out = fopen(argv[1], "wb");
	if (!out || fwrite(img, 1, size, out) != size) { perror(argv[1]); return 1; }
	fclose(out);
	printf("%s: %zu bytes, %d file(s)\n", argv[1], size, argc - 2);
	return 0;
}
