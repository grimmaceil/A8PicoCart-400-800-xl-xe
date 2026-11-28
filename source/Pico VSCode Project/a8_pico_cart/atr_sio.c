/**
 * Disk drive commands on an ATR image, for the 400/800 ATR mode (atr_sio.h).
 * Behaves like an 810/1050 (and a PERCOM-aware drive for MyDOS and others)
 * as far as the OS's SIO routine can tell; there's no sector timing and no
 * copy protection.
 */

#include <string.h>
#include "atr_sio.h"

uint32_t atr_num_sectors(uint16_t sector_size, uint32_t image_bytes)
{
	if (sector_size <= 128)
		return image_bytes / 128;
	// sectors 1-3 are 128 bytes
	if (image_bytes < 3 * 128)
		return image_bytes / 128;
	return 3 + (image_bytes - 3 * 128) / sector_size;
}

uint16_t atr_sector_bytes(const atr_disk_t *d, uint32_t sector)
{
	return sector <= 3 ? 128 : d->sector_size;
}

static void percom(const atr_disk_t *d, uint8_t *p)
{
	uint32_t n = d->num_sectors;
	bool mfm = d->sector_size != 128 || n == 1040;	// double or enhanced density
	memset(p, 0, 12);
	if (n == 720 || n == 1040) {	// 40 tracks, 18 (or 26) sectors a track, one side
		p[0] = 40;
		p[3] = n == 720 ? 18 : 26;
	} else {						// anything else: one track of every sector
		p[0] = 1;
		p[2] = n >> 8;
		p[3] = n;
	}
	p[1] = 1;					// step rate
	p[5] = mfm ? 4 : 0;
	p[6] = d->sector_size >> 8;
	p[7] = d->sector_size;
	p[8] = 0xFF;				// drive present
}

uint8_t atr_sio_command(const atr_disk_t *d, const uint8_t cfb[4], uint8_t *buf)
{
	uint8_t cmd = cfb[1];
	uint32_t sector = cfb[2] | (cfb[3] << 8);

	if (cfb[0] != SIO_DEVICE_D1)
		return SIO_TIMEOUT;

	switch (cmd) {
	case 0x52:	// 'R' read sector
		if (sector < 1 || sector > d->num_sectors)
			return SIO_NAK;
		for (uint8_t page = 0; page * 128 < atr_sector_bytes(d, sector); page++)
			if (d->read_page(d->ctx, sector, page, buf + page * 128))
				return SIO_DEVICE_ERROR;
		return SIO_OK;

	case 0x50:	// 'P' put sector
	case 0x57:	// 'W' write sector (with verify)
		if (sector < 1 || sector > d->num_sectors)
			return SIO_NAK;
		if (d->read_only)
			return SIO_DEVICE_ERROR;
		for (uint8_t page = 0; page * 128 < atr_sector_bytes(d, sector); page++)
			if (d->write_page(d->ctx, sector, page, buf + page * 128))
				return SIO_DEVICE_ERROR;
		return SIO_OK;

	case 0x53:	// 'S' status: drive, controller (inverted), format timeout, unused
		buf[0] = (d->read_only ? 0x08 : 0)
			| (d->sector_size == 256 ? 0x20 : 0)
			| (d->sector_size == 128 && d->num_sectors == 1040 ? 0x80 : 0);
		buf[1] = 0xFF;
		buf[2] = 0xE0;
		buf[3] = 0x00;
		return SIO_OK;

	case 0x4E:	// 'N' read PERCOM block
		percom(d, buf);
		return SIO_OK;

	case 0x4F:	// 'O' write PERCOM block: the image's geometry stays
		return SIO_OK;

	case 0x21:	// '!' format
	case 0x22:	// '"' format enhanced density
		if (d->read_only)
			return SIO_DEVICE_ERROR;
		if (d->format(d->ctx))
			return SIO_DEVICE_ERROR;
		memset(buf, 0xFF, 512);	// no bad sectors
		return SIO_OK;

	default:	// including '?' (high speed index): a standard drive
		return SIO_NAK;
	}
}
