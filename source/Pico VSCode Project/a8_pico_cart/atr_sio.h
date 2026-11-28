/**
 * Disk drive commands on an ATR image, for the 400/800 ATR mode.
 *
 * In that mode the boot ROM's SIO trap (A8PicoCart.asm, "400/800 ATR MODE")
 * hands each D1: command frame the OS's SIO routine was about to send over
 * to the cartridge, which answers it here the way a drive would, and the
 * trap returns from SIO with the status. Kept free of Pico SDK and FatFs
 * headers so it can be unit tested on a PC (tests/test_atr_sio.c).
 */

#ifndef __ATR_SIO_H__
#define __ATR_SIO_H__

#include <stdbool.h>
#include <stdint.h>

// SIO status, as SIOV returns it in Y and STATUS
#define SIO_OK			0x01
#define SIO_TIMEOUT		0x8A	// no such device
#define SIO_NAK			0x8B	// command refused
#define SIO_DEVICE_ERROR	0x90	// the drive said "error" (e.g. write protected, read failed)

#define SIO_DEVICE_D1	0x31

typedef struct {
	uint16_t sector_size;	// 128, 256 or 512; sectors 1-3 are 128 bytes in any case
	uint32_t num_sectors;
	bool read_only;
	// one 128-byte page of a sector (page 0 = its first 128 bytes); 0 = OK
	int (*read_page)(void *ctx, uint32_t sector, uint8_t page, uint8_t *buf);
	int (*write_page)(void *ctx, uint32_t sector, uint8_t page, const uint8_t *buf);
	int (*format)(void *ctx);	// every sector to zero; 0 = OK
	void *ctx;
} atr_disk_t;

// Sector count of an ATR, from its header's sector size and its image size
// (the file size less the 16-byte header).
uint32_t atr_num_sectors(uint16_t sector_size, uint32_t image_bytes);

// Bytes in one sector: 128 for sectors 1-3, else the image's sector size.
uint16_t atr_sector_bytes(const atr_disk_t *d, uint32_t sector);

// One SIO command for the disk. cfb is the command frame as the OS built it
// (CDEVIC..CAUX2: device, command, aux1, aux2). buf holds the data frame of a
// command that sends one (put/write sector), and receives the data frame of
// one that returns one (read sector, status, PERCOM, format); it must hold
// at least 512 bytes. Returns the SIO status.
uint8_t atr_sio_command(const atr_disk_t *d, const uint8_t cfb[4], uint8_t *buf);

#endif
