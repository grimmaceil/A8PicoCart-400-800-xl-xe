/**
 * Flash read test (USB serial 'F'), for the 400/800 hangs.
 *
 * On the Atari the cart runs clk_sys at 250MHz, and the flash clock is
 * clk_sys/4 = 62.5MHz: the clock the SDK runs at 125MHz with
 * PICO_FLASH_SPI_CLKDIV 2, which is when its boot2 says the 1-cycle RX sample
 * delay matters. Before 2026-11-28 this fork's boot2 left that delay out.
 * The menu's first command (FatFs from flash) and ATR sector reads both read
 * flash at that clock, so a marginal sample point there would explain hangs
 * and corrupted loads.
 *
 * The test reads FT_SIZE bytes of the flash file system area through the
 * uncached XIP alias, so every 32-bit read is its own flash transaction, and
 * hashes each 4KB block:
 *   - twice at the USB-mode 125MHz (flash 31.25MHz) with boot2's delay: the
 *     reference, which must agree with itself;
 *   - FT_PASSES times at 250MHz for each RX sample delay 0-3.
 * It reports the blocks that differ from the reference. The test code runs
 * from RAM with interrupts off while it reads, so a bad sample point can't
 * corrupt instruction fetches; between chunks it restores the delay and lets
 * USB run.
 */

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/structs/ssi.h"
#include "hardware/regs/addressmap.h"
#include "tusb.h"
#include "flash_test.h"

#define FT_BASE			(1024 * 1024)		// HW_FLASH_STORAGE_BASE (flash_fs.c)
#define FT_SIZE			(4 * 1024 * 1024)
#define FT_BLOCK		4096
#define FT_BLOCKS		(FT_SIZE / FT_BLOCK)
#define FT_CHUNK		64					// blocks per stretch with interrupts off (~25ms)
#define FT_PASSES		3
#define FT_MAX_DLY		3

static uint32_t ref[FT_BLOCKS];

uint32_t flash_rx_sample_dly(void)
{
	return ssi_hw->rx_sample_dly;
}

uint32_t flash_jedec_id(void)
{
	uint8_t tx[4] = { 0x9f, 0, 0, 0 }, rx[4] = { 0 };
	uint32_t irq = save_and_disable_interrupts();	// no flash access meanwhile
	flash_do_cmd(tx, rx, sizeof tx);
	restore_interrupts(irq);
	return (uint32_t)rx[1] << 16 | (uint32_t)rx[2] << 8 | rx[3];
}

// The SSI must be disabled to change the delay; nothing may read flash then.
// __no_inline: __not_in_flash_func alone let the compiler inline these into
// one_pass(), in flash, which then hung fetching code with the SSI off.
static void __no_inline_not_in_flash_func(set_rx_dly)(uint32_t dly)
{
	ssi_hw->ssienr = 0;
	ssi_hw->rx_sample_dly = dly;
	ssi_hw->ssienr = 1;
}

// FNV-1a over the 32-bit words of n blocks from block first, read uncached
// with RX sample delay dly; then the delay goes back to restore
static void __no_inline_not_in_flash_func(hash_blocks)(uint32_t first, uint32_t n, uint32_t dly, uint32_t restore, uint32_t *out)
{
	const volatile uint32_t *p = (const volatile uint32_t *)(XIP_NOCACHE_NOALLOC_BASE + FT_BASE + first * FT_BLOCK);
	uint32_t irq = save_and_disable_interrupts();
	set_rx_dly(dly);
	for (uint32_t b = 0; b < n; b++) {
		uint32_t h = 2166136261u;
		for (uint32_t i = 0; i < FT_BLOCK / 4; i++)
			h = (h ^ *p++) * 16777619u;
		out[b] = h;
	}
	set_rx_dly(restore);
	restore_interrupts(irq);
}

// One pass over the area; returns the blocks that differ from ref (or, with
// fill, stores the hashes in ref and returns how many changed)
static uint32_t one_pass(uint32_t dly, uint32_t restore, bool fill, int32_t *first_bad)
{
	uint32_t bad = 0, h[FT_CHUNK];
	for (uint32_t b = 0; b < FT_BLOCKS; b += FT_CHUNK) {
		hash_blocks(b, FT_CHUNK, dly, restore, h);
		for (uint32_t k = 0; k < FT_CHUNK; k++) {
			if (h[k] != ref[b + k]) {
				if (!bad && first_bad) *first_bad = b + k;
				bad++;
			}
			if (fill) ref[b + k] = h[k];
		}
		tud_task();
	}
	return bad;
}

void flash_read_test(void (*print)(const char *line))
{
	char line[160];
	uint32_t khz = clock_get_hz(clk_sys) / 1000, dly0 = flash_rx_sample_dly();
	snprintf(line, sizeof line, "flash read test: %uMB of the file system area (from %uMB), %uKB blocks, uncached;"
		" flash JEDEC id %06lx, SSI clock divider %lu, RX sample delay %lu\r\n",
		FT_SIZE >> 20, FT_BASE >> 20, FT_BLOCK >> 10, (unsigned long)flash_jedec_id(),
		(unsigned long)ssi_hw->baudr, (unsigned long)dly0);
	print(line);

	// reference: the USB-mode clock and boot2's delay, twice
	one_pass(dly0, dly0, true, NULL);
	uint32_t diff = one_pass(dly0, dly0, true, NULL);
	snprintf(line, sizeof line, "reference at %lu MHz (flash %lu.%02lu MHz), delay %lu: second pass differs in %lu of %u blocks%s\r\n",
		(unsigned long)(khz / 1000), (unsigned long)(khz / ssi_hw->baudr / 1000), (unsigned long)(khz / ssi_hw->baudr % 1000 / 10),
		(unsigned long)dly0, (unsigned long)diff, FT_BLOCKS, diff ? " (UNRELIABLE REFERENCE)" : "");
	print(line);

	set_sys_clock_khz(250000, true);
	uint32_t fast = clock_get_hz(clk_sys) / 1000;
	for (uint32_t dly = 0; dly <= FT_MAX_DLY; dly++) {
		uint32_t total = 0, worst = 0;
		int32_t first = -1;
		for (int pass = 0; pass < FT_PASSES; pass++) {
			int32_t f = -1;
			uint32_t bad = one_pass(dly, dly0, false, &f);
			total += bad;
			if (bad > worst) worst = bad;
			if (first < 0) first = f;
		}
		if (first >= 0)
			snprintf(line, sizeof line, "%lu MHz (flash %lu.%02lu MHz), delay %lu: %lu bad blocks in %d passes (worst pass %lu of %u), first at flash +0x%lx\r\n",
				(unsigned long)(fast / 1000), (unsigned long)(fast / ssi_hw->baudr / 1000), (unsigned long)(fast / ssi_hw->baudr % 1000 / 10),
				(unsigned long)dly, (unsigned long)total, FT_PASSES, (unsigned long)worst, FT_BLOCKS,
				(unsigned long)(FT_BASE + first * FT_BLOCK));
		else
			snprintf(line, sizeof line, "%lu MHz (flash %lu.%02lu MHz), delay %lu: no bad blocks in %d passes\r\n",
				(unsigned long)(fast / 1000), (unsigned long)(fast / ssi_hw->baudr / 1000), (unsigned long)(fast / ssi_hw->baudr % 1000 / 10),
				(unsigned long)dly, FT_PASSES);
		print(line);
	}
	set_sys_clock_khz(khz, true);
	print("flash read test done\r\n");
}
