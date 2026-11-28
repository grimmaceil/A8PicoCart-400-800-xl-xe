/*
 * Host unit tests for atr_sio.c, the disk drive commands of the 400/800 ATR
 * mode, on an in-memory ATR image laid out as read_atr_sector() reads one.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "atr_sio.h"

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct {
	uint8_t *data;		// the image, without the 16-byte header
	uint32_t bytes;
	int fail_reads;		// read_page fails while set
	int formats;
} fake_t;

static uint32_t offset(const atr_disk_t *d, uint32_t sector, uint8_t page)
{
	return sector <= 3 ? (sector - 1) * 128 : 384 + (sector - 4) * d->sector_size + page * 128;
}

static atr_disk_t *cur;

static int fake_read(void *ctx, uint32_t sector, uint8_t page, uint8_t *buf)
{
	fake_t *f = ctx;
	if (f->fail_reads)
		return 2;
	memcpy(buf, f->data + offset(cur, sector, page), 128);
	return 0;
}

static int fake_write(void *ctx, uint32_t sector, uint8_t page, const uint8_t *buf)
{
	fake_t *f = ctx;
	memcpy(f->data + offset(cur, sector, page), buf, 128);
	return 0;
}

static int fake_format(void *ctx)
{
	fake_t *f = ctx;
	memset(f->data, 0, f->bytes);
	f->formats++;
	return 0;
}

static uint8_t pat(uint32_t sector, uint32_t i) { return (uint8_t)(sector * 7 + i * 13 + (sector >> 8)); }

// an image of n sectors of size bytes (1-3: 128), each filled with pat()
static atr_disk_t make(fake_t *f, uint16_t size, uint32_t n)
{
	atr_disk_t d = { size, 0, false, fake_read, fake_write, fake_format, f };
	f->bytes = n <= 3 ? n * 128 : 384 + (n - 3) * size;
	f->data = malloc(f->bytes);
	f->fail_reads = 0;
	f->formats = 0;
	d.num_sectors = atr_num_sectors(size, f->bytes);
	for (uint32_t s = 1; s <= n; s++)
		for (uint32_t i = 0; i < atr_sector_bytes(&d, s); i++)
			f->data[offset(&d, s, 0) + i] = pat(s, i);
	return d;
}

static uint8_t cmd(atr_disk_t *d, uint8_t dev, uint8_t c, uint32_t aux, uint8_t *buf)
{
	uint8_t cfb[4] = { dev, c, aux & 0xFF, aux >> 8 };
	cur = d;
	return atr_sio_command(d, cfb, buf);
}

static void test_sizes(void)
{
	CHECK(atr_num_sectors(128, 92160) == 720, "SD");
	CHECK(atr_num_sectors(128, 133120) == 1040, "ED");
	CHECK(atr_num_sectors(256, 183936) == 720, "DD");
	CHECK(atr_num_sectors(256, 384) == 3, "DD, 3 sectors");
	CHECK(atr_num_sectors(512, 384 + 512 * 10) == 13, "512-byte sectors");
}

static void test_read_write(uint16_t size, uint32_t n)
{
	fake_t f;
	atr_disk_t d = make(&f, size, n);
	uint8_t buf[1024];
	uint32_t secs[] = { 1, 3, 4, 100, n };
	for (unsigned k = 0; k < sizeof(secs) / sizeof(secs[0]); k++) {
		uint32_t s = secs[k];
		memset(buf, 0xEE, sizeof(buf));
		CHECK(cmd(&d, 0x31, 'R', s, buf) == SIO_OK, "read %u", s);
		uint16_t bytes = atr_sector_bytes(&d, s);
		CHECK(bytes == (s <= 3 ? 128 : size), "sector %u size %u", s, bytes);
		int bad = 0;
		for (uint32_t i = 0; i < bytes; i++)
			bad += buf[i] != pat(s, i);
		CHECK(!bad, "sector %u: %d wrong bytes (size %u)", s, bad, size);
		CHECK(buf[bytes] == 0xEE, "sector %u: read past its end", s);
	}
	CHECK(cmd(&d, 0x31, 'R', 0, buf) == SIO_NAK, "sector 0");
	CHECK(cmd(&d, 0x31, 'R', n + 1, buf) == SIO_NAK, "sector n+1");

	// write, read back, neighbours untouched
	for (uint32_t i = 0; i < 512; i++)
		buf[i] = (uint8_t)(i * 3 + 1);
	CHECK(cmd(&d, 0x31, 'W', n - 1, buf) == SIO_OK, "write");
	CHECK(cmd(&d, 0x31, 'P', 2, buf) == SIO_OK, "put sector 2");
	memset(buf, 0, sizeof(buf));
	CHECK(cmd(&d, 0x31, 'R', n - 1, buf) == SIO_OK, "read back");
	int bad = 0;
	for (uint32_t i = 0; i < size; i++)
		bad += buf[i] != (uint8_t)(i * 3 + 1);
	CHECK(!bad, "written sector: %d wrong bytes", bad);
	CHECK(cmd(&d, 0x31, 'R', n, buf) == SIO_OK && buf[0] == pat(n, 0) && buf[size - 1] == pat(n, size - 1),
	      "next sector changed");
	CHECK(cmd(&d, 0x31, 'R', 3, buf) == SIO_OK && buf[0] == pat(3, 0) && buf[127] == pat(3, 127),
	      "sector 3 changed by the sector 2 write");
	CHECK(cmd(&d, 0x31, 'W', n + 1, buf) == SIO_NAK, "write past the end");

	d.read_only = true;
	CHECK(cmd(&d, 0x31, 'W', 5, buf) == SIO_DEVICE_ERROR, "write protected");
	CHECK(cmd(&d, 0x31, 'S', 0, buf) == SIO_OK && (buf[0] & 0x08), "status: write protected bit");
	d.read_only = false;
	f.fail_reads = 1;
	CHECK(cmd(&d, 0x31, 'R', 5, buf) == SIO_DEVICE_ERROR, "failed read");
	f.fail_reads = 0;
	free(f.data);
}

static void test_status_percom(uint16_t size, uint32_t n, uint8_t stat0, const uint8_t want[8])
{
	fake_t f;
	atr_disk_t d = make(&f, size, n);
	uint8_t buf[1024];
	CHECK(cmd(&d, 0x31, 'S', 0, buf) == SIO_OK, "status");
	CHECK(buf[0] == stat0 && buf[1] == 0xFF && buf[2] == 0xE0 && buf[3] == 0,
	      "status %02x %02x %02x %02x for %u x %u", buf[0], buf[1], buf[2], buf[3], n, size);
	CHECK(cmd(&d, 0x31, 'N', 0, buf) == SIO_OK, "PERCOM");
	CHECK(memcmp(buf, want, 8) == 0 && buf[8] == 0xFF, "PERCOM for %u x %u: %02x %02x %02x %02x %02x %02x %02x %02x",
	      n, size, buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7]);
	CHECK(cmd(&d, 0x31, 'O', 0, buf) == SIO_OK, "write PERCOM");
	free(f.data);
}

static void test_other(void)
{
	fake_t f;
	atr_disk_t d = make(&f, 128, 720);
	uint8_t buf[1024];
	CHECK(cmd(&d, 0x32, 'R', 1, buf) == SIO_TIMEOUT, "D2:");
	CHECK(cmd(&d, 0x31, '?', 0, buf) == SIO_NAK, "high speed index");
	CHECK(cmd(&d, 0x31, 'X', 0, buf) == SIO_NAK, "unknown command");
	CHECK(cmd(&d, 0x31, '!', 0, buf) == SIO_OK && f.formats == 1, "format");
	CHECK(buf[0] == 0xFF && buf[1] == 0xFF && buf[127] == 0xFF, "format: no bad sectors");
	CHECK(cmd(&d, 0x31, 'R', 100, buf) == SIO_OK && buf[0] == 0 && buf[127] == 0, "formatted sector");
	CHECK(cmd(&d, 0x31, '"', 0, buf) == SIO_OK && f.formats == 2, "format enhanced");
	d.read_only = true;
	CHECK(cmd(&d, 0x31, '!', 0, buf) == SIO_DEVICE_ERROR && f.formats == 2, "format, write protected");
	free(f.data);
}

int main(void)
{
	static const uint8_t sd[8] = { 40, 1, 0, 18, 0, 0, 0, 128 };
	static const uint8_t ed[8] = { 40, 1, 0, 26, 0, 4, 0, 128 };
	static const uint8_t dd[8] = { 40, 1, 0, 18, 0, 4, 1, 0 };
	static const uint8_t hd[8] = { 1, 1, 0x0F, 0xA0, 0, 4, 1, 0 };	// 4000 x 256
	test_sizes();
	test_read_write(128, 720);
	test_read_write(128, 1040);
	test_read_write(256, 720);
	test_read_write(512, 100);
	test_status_percom(128, 720, 0x00, sd);
	test_status_percom(128, 1040, 0x80, ed);
	test_status_percom(256, 720, 0x20, dd);
	test_status_percom(256, 4000, 0x20, hd);
	test_other();
	printf("test_atr_sio: %s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
	return fails ? 1 : 0;
}
