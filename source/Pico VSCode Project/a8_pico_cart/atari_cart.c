/**
 *    _   ___ ___ _       ___          _   
 *   /_\ ( _ ) _ (_)__ _ / __|__ _ _ _| |_ 
 *  / _ \/ _ \  _/ / _/_\ (__/ _` | '_|  _|
 * /_/ \_\___/_| |_\__\_/\___\__,_|_|  \__|
 *                                         
 * 
 * Atari 8-bit cartridge for Raspberry Pi Pico
 *
 * Robin Edwards 2023
 *
 * Needs to be a release NOT debug build for the cartridge emulation to work
 * 
 * Changes from UnoCart:
 * - Attempts to get S4/S5, RD4/RD5 MMU behaviour correct on 400/800
 *   https://forums.atariage.com/topic/241888-ultimate-cart-sd-multicart-technical-thread/page/10/#comment-4266797
 * - Adds 4k carts (CAR type 58)
 * - Adds Turbsoft carts (CAR types 50,51)
 * - Adds ATRAX 128k carts (CAR type 17)
 * - Adds Microcalc/Utracart (CAR type 52)
 * - Adds Standard 2k cars (CAR type 57)
 * - Adds Phoenix 8k cars (CAR type 39)
 * - Adds Blizzard 4k cars (CAR type 46)
 *
 * A8PicoCart-400-800 fork:
 * - Works with the stock Atari 400/800, whose cartridge pin S is RASTIME rather
 *   than PHI2: measures pin S at start-up and, on a 400/800, times each bus
 *   cycle from PHI2's falling edge instead (bus_timing.h, cart_engines.h).
 *   XL/XE timing and code are unchanged.
 * - Boots ATR files on a 400/800 ("400/800 ATR mode" below, atr_sio.c,
 *   docs/atr-400-800.md): the boot ROM traps the ROM OS's SIO routine for
 *   D1:, core 1 serves the bus and core 0 the ATR file.
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/sync.h"
#include "hardware/structs/systick.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/vreg_and_chip_reset.h"

#include "ff.h"
#include "fatfs_disk.h"
#include "bus_timing.h"
#include "atr_sio.h"
#include "basic_rom.h"

#define ALL_GPIO_MASK   	0x3FFFFFFF
#define ADDR_GPIO_MASK  	0x00001FFF
#define DATA_GPIO_MASK  	0x001FE000
#define CCTL_GPIO_MASK  	0x00200000  // gpio 21
#define PHI2_GPIO_MASK  	0x00400000  // gpio 22
#define RW_GPIO_MASK    	0x00800000  // gpio 23
#define S4_GPIO_MASK    	0x01000000  // gpio 24
#define S5_GPIO_MASK    	0x02000000  // gpio 25

#define S4_S5_GPIO_MASK 	0x03000000
#define CCTL_RW_GPIO_MASK 	0x00A00000

#define RD4_PIN         26
#define RD5_PIN         27

#define RD4_LOW             gpio_put(RD4_PIN, 0)
#define RD4_HIGH            gpio_put(RD4_PIN, 1)
#define RD5_LOW             gpio_put(RD5_PIN, 0)
#define RD5_HIGH            gpio_put(RD5_PIN, 1)
#define SET_DATA_MODE_OUT   gpio_set_dir_out_masked(DATA_GPIO_MASK)
#define SET_DATA_MODE_IN    gpio_set_dir_in_masked(DATA_GPIO_MASK)

#define RD_GPIO_MASK		((1u << RD4_PIN) | (1u << RD5_PIN))

/*
 Power-on, RD5 first. An 800's OS reads $A000 in its RAM test ~0.25ms after
 the 6502 starts (~35-40ms after power-on). If RD5 is still low then, the RAM
 there answers, the OS sizes RAM to 48K and never looks for a cartridge. With
 RD5 high the OS instead waits until its cartridge check, ~329ms after a cold
 start, before it needs the menu ROM; the bus floats until the cart serves it,
 which the OS tolerates (Altirra with the real OS ROMs: docs/atr-400-800.md,
 "The OS's deadlines for a cartridge"). So main() raises RD5 before anything else, and
 atari_cart_main() leaves RD4/RD5 alone. On an XL/XE it only makes TRIG3 agree
 a few ms sooner with what the cart will be.

 The 800 pulls RD4/RD5 down with 680 ohms (R108/R109, into the 74LS32 RAM
 disable gates): 4.9mA at 3.3V, more than the default 4mA pad drive.
*/
void atari_cart_power_on(void)
{
	gpio_init_mask(RD_GPIO_MASK);	// SIO, input, output latch 0
	gpio_set_drive_strength(RD4_PIN, GPIO_DRIVE_STRENGTH_12MA);
	gpio_set_drive_strength(RD5_PIN, GPIO_DRIVE_STRENGTH_12MA);
	gpio_put(RD5_PIN, 1);			// RD4 low, RD5 high (the menu is an 8K cart)
	gpio_set_dir_out_masked(RD_GPIO_MASK);
}

// main() found no Atari clock: we're on USB, so stop driving RD4/RD5
void atari_cart_usb_mode(void)
{
	gpio_set_dir_in_masked(RD_GPIO_MASK);
	gpio_put(RD5_PIN, 0);
}

/*
 * Bus cycle framing for XL/XE (pin S = PHI2) and stock 400/800 (pin S = RASTIME).
 * See bus_timing.h for the hardware background.
 *
 * The PHI2-driven emulation loops live in cart_engines.h and frame each bus
 * cycle with
 *   WAIT_PHI2_HIGH(pins)       start of a bus cycle: returns the sampled bus in pins
 *   WAIT_PHI2_LOW()            end of a bus cycle (PHI2 falling)
 *   CAPTURE_WRITE(pins, last)  end of a write cycle: last = bus while data was valid
 * The file is compiled twice (see the two passes below): once with these as the
 * original XL/XE loops, so that machine code is unchanged, and once as NAME_ras
 * for the 400/800, where a cycle starts at the pin S fall (= PHI2 falling) and
 * the bus is sampled ras_sample_delay core cycles later, just before PHI2 rises.
 * CALL_ENGINE() picks the version for the machine measure_bus_timing() found.
 */
#define SYSTICK_MASK	0x00FFFFFFu

bool ras_mode = false;				// set once by measure_bus_timing()
uint32_t ras_sample_delay = 0;		// core cycles from a pin S fall to the bus sample
uint32_t ras_late_delay = 0;		// ... the latest a late select is still looked for (set_ras_delay)
uint32_t measured_s_low = 0, measured_s_period = 0;	// raw measurement, for debugging

#define CALL_ENGINE(name, ...)	(ras_mode ? name##_ras(__VA_ARGS__) : name(__VA_ARGS__))

/*
 * Power-on: a 400/800 holds the 6502 in reset for only ~30-40ms (RC into a
 * CD4050) and then the OS looks for a cartridge at once. Before main() the
 * Pico runs at its ~6.5MHz ring oscillator while crt0 copies .data from
 * flash and zeroes .bss, so keep both small:
 * - the menu ROM stays in flash (rom.h, const) and is copied to RAM (boot_rom)
 *   after the clock is raised
 * - cart_ram is uninitialised and cleared after the clock is raised
 * - emulation loops not needed for the menu go in .ram_deferred (see
 *   memmap_custom.ld), copied by atari_cart_main() after the clock is raised
 */
#define __ram_deferred_func(name)	__attribute__((section(".ram_deferred." __STRING(name)))) name
extern uint8_t __ram_deferred_start__[], __ram_deferred_end__[], __ram_deferred_source__[];

#include "rom.h"

unsigned char __uninitialized_ram(boot_rom)[8192];	// RAM copy of A8PicoCart_rom
unsigned char __uninitialized_ram(cart_ram)[128*1024];
unsigned char cart_d5xx[256] = {0};
char errorBuf[40];

#define CART_CMD_OPEN_ITEM			0x00
#define CART_CMD_READ_CUR_DIR		0x01
#define CART_CMD_GET_DIR_ENTRY		0x02
#define CART_CMD_UP_DIR				0x03
#define CART_CMD_ROOT_DIR			0x04
#define CART_CMD_SEARCH				0x05
// $10, $11, $21-$23: upstream's XL/XE ATR path (a patched OS in the RAM under
// the OS ROM), removed: every machine uses the SIO trap ("400/800 ATR mode")

// emulate_boot_rom's atrMode (RD5 low while serving): only upstream's XL/XE ATR
// path set it, so it's always 0 now. A global, not a constant, so the compiler
// keeps emulate_boot_rom the upstream function rather than a specialised copy
// (tests/xl_identity.sh)
int boot_rom_atr_mode;
#define CART_CMD_MOUNT_ATR_400		0x24	// 400/800: mount the selected ATR for the SIO trap
#define CART_CMD_BUS_SCAN			0x30	// 400/800: find the bus sample point with the menu's help (bus_scan)
#define CART_CMD_RESET_FLASH		0xF0
#define CART_CMD_NO_CART			0xFE
#define CART_CMD_ACTIVATE_CART  	0xFF

#define CART_TYPE_NONE				0
#define CART_TYPE_8K				1	// 8k
#define CART_TYPE_16K				2	// 16k
#define CART_TYPE_XEGS_32K			3	// 32k
#define CART_TYPE_XEGS_64K			4	// 64k
#define CART_TYPE_XEGS_128K			5	// 128k
#define CART_TYPE_SW_XEGS_32K		6	// 32k
#define CART_TYPE_SW_XEGS_64K		7	// 64k
#define CART_TYPE_SW_XEGS_128K		8	// 128k
#define CART_TYPE_MEGACART_16K		9	// 16k
#define CART_TYPE_MEGACART_32K		10	// 32k
#define CART_TYPE_MEGACART_64K		11	// 64k
#define CART_TYPE_MEGACART_128K		12	// 128k
#define CART_TYPE_BOUNTY_BOB		13	// 40k
#define CART_TYPE_ATARIMAX_1MBIT	14	// 128k
#define CART_TYPE_WILLIAMS_64K		15	// 32k/64k
#define CART_TYPE_OSS_16K_TYPE_B	16	// 16k
#define CART_TYPE_OSS_8K			17	// 8k
#define CART_TYPE_OSS_16K_034M		18	// 16k
#define CART_TYPE_OSS_16K_043M		19	// 16k
#define CART_TYPE_SIC_128K			20	// 128k
#define CART_TYPE_SDX_64K			21	// 64k
#define CART_TYPE_SDX_128K			22	// 128k
#define CART_TYPE_DIAMOND_64K		23	// 64k
#define CART_TYPE_EXPRESS_64K		24	// 64k
#define CART_TYPE_BLIZZARD_16K		25	// 16k
#define CART_TYPE_4K				26	// 4k
#define CART_TYPE_TURBOSOFT_64K		27	// 64k
#define CART_TYPE_TURBOSOFT_128K	28	// 128k
#define CART_TYPE_ATRAX_128K		29	// 128k
#define CART_TYPE_MICROCALC			30	// 32k
#define CART_TYPE_2K				31  // 2k
#define CART_TYPE_PHOENIX_8K		32	// 8k
#define CART_TYPE_BLIZZARD_4K		33	// 4k
#define CART_TYPE_ATR_400			253	// ATR mounted for the 400/800 ATR mode
#define CART_TYPE_ATR				254
#define CART_TYPE_XEX				255

typedef struct {
	char isDir;
	char filename[13];
	char long_filename[32];
	char full_path[210];
} DIR_ENTRY;	// 256 bytes = 256 entries in 64k

int num_dir_entries = 0; // how many entries in the current directory

int entry_compare(const void* p1, const void* p2)
{
	DIR_ENTRY* e1 = (DIR_ENTRY*)p1;
	DIR_ENTRY* e2 = (DIR_ENTRY*)p2;
	if (e1->isDir && !e2->isDir) return -1;
	else if (!e1->isDir && e2->isDir) return 1;
	else return strcasecmp(e1->long_filename, e2->long_filename);
}

char *get_filename_ext(char *filename) {
    char *dot = strrchr(filename, '.');
    if(!dot || dot == filename) return "";
    return dot + 1;
}

int is_valid_file(char *filename) {
	char *ext = get_filename_ext(filename);
	if (strcasecmp(ext, "CAR") == 0 || strcasecmp(ext, "ROM") == 0
			|| strcasecmp(ext, "XEX") == 0 || strcasecmp(ext, "ATR") == 0)
		return 1;
	return 0;
}

FILINFO fno;
char search_fname[FF_LFN_BUF + 1];

// polyfill :-)
char *stristr(const char *str, const char *strSearch) {
    char *sors, *subs, *res = NULL;
    if ((sors = strdup (str)) != NULL) {
        if ((subs = strdup (strSearch)) != NULL) {
            res = strstr (strlwr (sors), strlwr (subs));
            if (res != NULL)
                res = (char*)str + (res - sors);
            free (subs);
        }
        free (sors);
    }
    return res;
}

int scan_files(char *path, char *search)
{
    FRESULT res;
    DIR dir;
    UINT i;

	res = f_opendir(&dir, path);
	if (res == FR_OK) {
		for (;;) {
			if (num_dir_entries == 255) break;
			res = f_readdir(&dir, &fno);
			if (res != FR_OK || fno.fname[0] == 0) break;
			if (fno.fattrib & (AM_HID | AM_SYS)) continue;
			if (fno.fattrib & AM_DIR) {
				i = strlen(path);
				strcat(path, "/");
				if (fno.altname[0])	// no altname when lfn is 8.3
					strcat(path, fno.altname);
				else
					strcat(path, fno.fname);
				if (strlen(path) >= 210) continue;	// no more room for path in DIR_ENTRY
				res = scan_files(path, search);
				if (res != FR_OK) break;
				path[i] = 0;
			}
			else if (is_valid_file(fno.fname))
			{
				char *match = stristr(fno.fname, search);
				if (match) {
					DIR_ENTRY *dst = (DIR_ENTRY *)&cart_ram[0];
					dst += num_dir_entries;
					// fill out a record
					dst->isDir = (match == fno.fname) ? 1 : 0;	// use this for a "score"
					strncpy(dst->long_filename, fno.fname, 31);
					dst->long_filename[31] = 0;
					// 8.3 name
					if (fno.altname[0])
						strcpy(dst->filename, fno.altname);
					else {	// no altname when lfn is 8.3
						strncpy(dst->filename, fno.fname, 12);
						dst->filename[12] = 0;
					}
					// full path for search results
					strcpy(dst->full_path, path);

					num_dir_entries++;
				}
			}
		}
		f_closedir(&dir);
	}
	return res;
}

int search_directory(char *path, char *search) {
	char pathBuf[256];
	strcpy(pathBuf, path);
	num_dir_entries = 0;
	int i;
	FATFS FatFs;
	if (f_mount(&FatFs, "", 1) == FR_OK) {
		if (scan_files(pathBuf, search) == FR_OK) {
			// sort by score, name
			qsort((DIR_ENTRY *)&cart_ram[0], num_dir_entries, sizeof(DIR_ENTRY), entry_compare);
			DIR_ENTRY *dst = (DIR_ENTRY *)&cart_ram[0];
			// reset the "scores" back to 0
			for (i=0; i<num_dir_entries; i++)
				dst[i].isDir = 0;
			return 1;

		}
	}
	strcpy(errorBuf, "Problem searching flash");
	return 0;
}

int read_directory(char *path) {
	int ret = 0;
	num_dir_entries = 0;
	DIR_ENTRY *dst = (DIR_ENTRY *)&cart_ram[0];

    if (!fatfs_is_mounted())
       mount_fatfs_disk();

	FATFS FatFs;
	if (f_mount(&FatFs, "", 1) == FR_OK) {
		DIR dir;
		if (f_opendir(&dir, path) == FR_OK) {
			while (num_dir_entries < 255) {
				if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == 0)
					break;
				if (fno.fattrib & (AM_HID | AM_SYS))
					continue;
				dst->isDir = fno.fattrib & AM_DIR ? 1 : 0;
				if (!dst->isDir)
					if (!is_valid_file(fno.fname)) continue;
				// copy file record to first ram block
				// long file name
				strncpy(dst->long_filename, fno.fname, 31);
				dst->long_filename[31] = 0;
				// 8.3 name
				if (fno.altname[0])
		            strcpy(dst->filename, fno.altname);
				else {	// no altname when lfn is 8.3
					strncpy(dst->filename, fno.fname, 12);
					dst->filename[12] = 0;
				}
				dst->full_path[0] = 0; // path only for search results
	            dst++;
				num_dir_entries++;
			}
			f_closedir(&dir);
		}
		else
			strcpy(errorBuf, "Can't read directory");
		f_mount(0, "", 1);
		qsort((DIR_ENTRY *)&cart_ram[0], num_dir_entries, sizeof(DIR_ENTRY), entry_compare);
		ret = 1;
	}
	else
		strcpy(errorBuf, "Can't read flash memory");
	return ret;
}

/* ATR Handling */

// ATR format
#define ATR_HEADER_SIZE 16
#define ATR_SIGNATURE 0x0296
typedef struct {
  uint16_t signature;
  uint16_t pars;
  uint16_t secSize;
  uint16_t parsHigh;
  uint8_t flags;
  uint16_t protInfo;
  uint8_t unused[5];
} ATRHeader;

typedef struct {
	char path[256];
	ATRHeader atrHeader;
	int	filesize;
	FIL fil;
} MountedATR;

MountedATR mountedATRs[1] = {0};

FATFS FatFs;
int doneFatFsInit = 0;

int mount_atr(char *filename) {
	// returns 0 for success or error code
	// 1 = no media, 2 = no file, 3 = bad atr
	if (!doneFatFsInit) {
		if (f_mount(&FatFs, "", 1) != FR_OK)
			return 1;
		doneFatFsInit = 1;
	}
	MountedATR *mountedATR = &mountedATRs[0];
	if (f_open(&mountedATR->fil, filename, FA_READ|FA_WRITE) != FR_OK)
		return 2;
	UINT br;
	if (f_read(&mountedATR->fil, &mountedATR->atrHeader, ATR_HEADER_SIZE, &br) != FR_OK || br != ATR_HEADER_SIZE ||
			mountedATR->atrHeader.signature != ATR_SIGNATURE) {
		f_close(&mountedATR->fil);
		return 3;
	}
	// success
	strcpy(mountedATR->path, filename);
	mountedATR->filesize = f_size(&mountedATR->fil);
	return 0;
}

/*
 BASIC for ATRs on a 400/800 (basic_rom.h): its BASIC is a cartridge, and
 this cart has the slot, so the user puts an 8K image in /BASIC-ROM. Loaded
 when an ATR is mounted (the file system is mounted then) into the end of
 cart_ram, which ATR mode doesn't use; emulate_atr400 serves it at $A000
 when the start-up stub writes AW_SHOW = 2 (OPTION held, and a 400/800 OS).
 NULL if there's none, or it isn't an 8K cartridge image.
*/
static const uint8_t *load_basic_rom(void)
{
	static char best[sizeof(BASIC_ROM_DIR) + 1 + FF_MAX_LFN + 1];
	uint8_t *image = &cart_ram[sizeof(cart_ram) - BASIC_ROM_SIZE];
	int best_rank = 3;
	DIR dir;
	FILINFO fno;
	if (f_opendir(&dir, BASIC_ROM_DIR) != FR_OK)
		return NULL;
	while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
		int rank = basic_rom_rank(fno.fname);
		if (!(fno.fattrib & (AM_DIR | AM_HID | AM_SYS)) && rank >= 0 && rank < best_rank) {
			best_rank = rank;
			snprintf(best, sizeof(best), "%s/%s", BASIC_ROM_DIR, fno.fname);
		}
	}
	f_closedir(&dir);
	if (best_rank > 2)
		return NULL;
	FIL fil;
	uint8_t head[CAR_HEADER_SIZE] = {0};
	UINT br;
	if (f_open(&fil, best, FA_READ) != FR_OK)
		return NULL;
	bool ok = f_read(&fil, head, sizeof(head), &br) == FR_OK;
	int offset = ok ? basic_rom_offset(best, f_size(&fil), head) : -1;
	ok = offset >= 0 && f_lseek(&fil, offset) == FR_OK &&
		f_read(&fil, image, BASIC_ROM_SIZE, &br) == FR_OK && br == BASIC_ROM_SIZE;
	f_close(&fil);
	return ok && basic_rom_image_ok(image) ? image : NULL;
}

// On USB: /BASIC-ROM and its README, whichever isn't there, so the user
// knows where the 400/800's BASIC goes
void basic_rom_folder_init(void)
{
	FILINFO fno;
	if (f_mount(&FatFs, "", 1) != FR_OK)
		return;
	FRESULT r = f_stat(BASIC_ROM_DIR, &fno);
	if (r == FR_NO_FILE)
		r = f_mkdir(BASIC_ROM_DIR);
	if (r == FR_OK && f_stat(BASIC_ROM_DIR "/README.TXT", &fno) == FR_NO_FILE) {
		FIL fil;
		UINT bw;
		if (f_open(&fil, BASIC_ROM_DIR "/README.TXT", FA_WRITE | FA_CREATE_NEW) == FR_OK) {
			// from RAM: FatFs writes whole sectors straight from the caller's
			// buffer, and flash can't be read while it's being programmed (a
			// const in flash hung the Pico here). cart_ram is free on USB.
			size_t n = strlen(basic_rom_readme);
			memcpy(cart_ram, basic_rom_readme, n);
			f_write(&fil, cart_ram, n, &bw);
			f_close(&fil);
		}
	}
	f_mount(0, "", 1);
}

int read_atr_sector(uint16_t sector, uint8_t page, uint8_t *buf) {
	// returns 0 for success or error code
	// 1 = no ATR mounted, 2 = invalid sector
	MountedATR *mountedATR = &mountedATRs[0];
	if (!mountedATR->path[0]) return 1;
	if (sector == 0) return 2;

	int offset = ATR_HEADER_SIZE;
	// first 3 sectors are always 128 bytes
	if (sector <=3)
		offset += (sector - 1) * 128;
	else
		offset += (3 * 128) + ((sector - 4) * mountedATR->atrHeader.secSize) + (page * 128);
	// check we're not reading beyond the end of the file..
	if (offset > (mountedATR->filesize - 128)) {
		memset(buf, 0 , 128);	// return blank sector?
		return 0;
	}
	UINT br;
	if (f_lseek(&mountedATR->fil, offset) != FR_OK || f_read(&mountedATR->fil, buf, 128, &br) != FR_OK || br != 128)
		return 2;
	return 0;
}

int write_atr_sector(uint16_t sector, uint8_t page, uint8_t *buf) {
	// returns 0 for success or error code
	// 1 = no ATR mounted, 2 = write error
	MountedATR *mountedATR = &mountedATRs[0];
	if (!mountedATR->path[0]) return 1;
	if (sector == 0) return 2;

	int offset = ATR_HEADER_SIZE;
	// first 3 sectors are always 128 bytes
	if (sector <=3)
		offset += (sector - 1) * 128;
	else
		offset += (3 * 128) + ((sector - 4) * mountedATR->atrHeader.secSize) + (page * 128);
	// check we're not writing beyond the end of the file..
	if (offset > (mountedATR->filesize - 128))
		return 2;
	UINT bw;
	if (f_lseek(&mountedATR->fil, offset) != FR_OK || f_write(&mountedATR->fil, buf, 128, &bw) != FR_OK || f_sync(&mountedATR->fil) != FR_OK  || bw != 128)
		return 2;
	return 0;
}

/* CARTRIDGE/XEX HANDLING */

int load_file(char *filename) {
	FATFS FatFs;
	int cart_type = CART_TYPE_NONE;
	int car_file = 0, xex_file = 0, expectedSize = 0;
	unsigned char carFileHeader[16];
	UINT br, size = 0;

	if (strncasecmp(filename+strlen(filename)-4, ".CAR", 4) == 0)
		car_file = 1;
	if (strncasecmp(filename+strlen(filename)-4, ".XEX", 4) == 0)
		xex_file = 1;

	if (f_mount(&FatFs, "", 1) != FR_OK) {
		strcpy(errorBuf, "Can't read flash memory");
		return 0;
	}
	FIL fil;
	if (f_open(&fil, filename, FA_READ) != FR_OK) {
		strcpy(errorBuf, "Can't open file");
		goto cleanup;
	}

	// read the .CAR file header?
	if (car_file) {
		if (f_read(&fil, carFileHeader, 16, &br) != FR_OK || br != 16) {
			strcpy(errorBuf, "Bad CAR file");
			goto closefile;
		}
		int car_type = carFileHeader[7];
		if (car_type == 1)			{ cart_type = CART_TYPE_8K; expectedSize = 8192; }
		else if (car_type == 2)		{ cart_type = CART_TYPE_16K; expectedSize = 16384; }
		else if (car_type == 3) 	{ cart_type = CART_TYPE_OSS_16K_034M; expectedSize = 16384; }
		else if (car_type == 8)		{ cart_type = CART_TYPE_WILLIAMS_64K; expectedSize = 65536; }
		else if (car_type == 9)		{ cart_type = CART_TYPE_EXPRESS_64K; expectedSize = 65536; }
		else if (car_type == 10)	{ cart_type = CART_TYPE_DIAMOND_64K; expectedSize = 65536; }
		else if (car_type == 11)	{ cart_type = CART_TYPE_SDX_64K; expectedSize = 65536; }
		else if (car_type == 12) 	{ cart_type = CART_TYPE_XEGS_32K; expectedSize = 32768; }
		else if (car_type == 13) 	{ cart_type = CART_TYPE_XEGS_64K; expectedSize = 65536; }
		else if (car_type == 14) 	{ cart_type = CART_TYPE_XEGS_128K; expectedSize = 131072; }
		else if (car_type == 15) 	{ cart_type = CART_TYPE_OSS_16K_TYPE_B; expectedSize = 16384; }
		else if (car_type == 17) 	{ cart_type = CART_TYPE_ATRAX_128K; expectedSize = 131072; }
		else if (car_type == 18) 	{ cart_type = CART_TYPE_BOUNTY_BOB; expectedSize = 40960; }
		else if (car_type == 22)	{ cart_type = CART_TYPE_WILLIAMS_64K; expectedSize = 32768; }
		else if (car_type == 26)	{ cart_type = CART_TYPE_MEGACART_16K; expectedSize = 16384; }
		else if (car_type == 27)	{ cart_type = CART_TYPE_MEGACART_32K; expectedSize = 32768; }
		else if (car_type == 28)	{ cart_type = CART_TYPE_MEGACART_64K; expectedSize = 65536; }
		else if (car_type == 29)	{ cart_type = CART_TYPE_MEGACART_128K; expectedSize = 131072; }
		else if (car_type == 33)	{ cart_type = CART_TYPE_SW_XEGS_32K; expectedSize = 32768; }
		else if (car_type == 34)	{ cart_type = CART_TYPE_SW_XEGS_64K; expectedSize = 65536; }
		else if (car_type == 35)	{ cart_type = CART_TYPE_SW_XEGS_128K; expectedSize = 131072; }
		else if (car_type == 39)	{ cart_type = CART_TYPE_PHOENIX_8K;  expectedSize = 8192; }
		else if (car_type == 40)	{ cart_type = CART_TYPE_BLIZZARD_16K; expectedSize = 16384; }
		else if (car_type == 41)	{ cart_type = CART_TYPE_ATARIMAX_1MBIT; expectedSize = 131072; }
		else if (car_type == 43)	{ cart_type = CART_TYPE_SDX_128K; expectedSize = 131072; }
		else if (car_type == 44)	{ cart_type = CART_TYPE_OSS_8K; expectedSize = 8192; }
		else if (car_type == 45) 	{ cart_type = CART_TYPE_OSS_16K_043M; expectedSize = 16384; }
		else if (car_type == 46) 	{ cart_type = CART_TYPE_BLIZZARD_4K; expectedSize = 4096; }
		else if (car_type == 50)	{ cart_type = CART_TYPE_TURBOSOFT_64K; expectedSize = 65536; }
		else if (car_type == 51)	{ cart_type = CART_TYPE_TURBOSOFT_128K; expectedSize = 131072; }
		else if (car_type == 52)	{ cart_type = CART_TYPE_MICROCALC; expectedSize = 32768; }
		else if (car_type == 54)	{ cart_type = CART_TYPE_SIC_128K; expectedSize = 131072; }
		else if (car_type == 57)	{ cart_type = CART_TYPE_2K; expectedSize = 2048; }
		else if (car_type == 58)	{ cart_type = CART_TYPE_4K; expectedSize = 4096; }
		else {
			strcpy(errorBuf, "Unsupported CAR type");
			goto closefile;
		}
	}

	// set a default error
	strcpy(errorBuf, "Can't read file");

	unsigned char *dst = &cart_ram[0];
	int bytes_to_read = 128 * 1024;
	if (xex_file) {
		dst += 4;	// leave room for the file length at the start of sram
		bytes_to_read -= 4;
	}
	// read the file to SRAM
	if (f_read(&fil, dst, bytes_to_read, &br) != FR_OK) {
		cart_type = CART_TYPE_NONE;
		goto closefile;
	}
	size += br;
	if (br == bytes_to_read) {
		// that's 128k read, is there any more?
		if (f_read(&fil, carFileHeader, 1, &br) != FR_OK) {
			cart_type = CART_TYPE_NONE;
			goto closefile;
		}
		if	(br == 1) {
			strcpy(errorBuf, "Cart file/XEX too big (>128k)");
			cart_type = CART_TYPE_NONE;
			goto closefile;
		}
	}

	if (car_file) {
		if (size != expectedSize) {
			strcpy(errorBuf, "CAR file is wrong size");
			cart_type = CART_TYPE_NONE;
			goto closefile;
		}
	}
	else if (xex_file) {
		cart_type = CART_TYPE_XEX;
		// stick the size of the file as the first 4 bytes (little endian)
		cart_ram[0] = size & 0xFF;
		cart_ram[1] = (size >> 8) & 0xFF;
		cart_ram[2] = (size >> 16) & 0xFF;
		cart_ram[3] = 0;	// has to be zero!
	}
	else {	// not a car/xex file - guess the type based on size
		if (size == 8*1024) cart_type = CART_TYPE_8K;
		else if (size == 16*1024) cart_type = CART_TYPE_16K;
		else if (size == 32*1024) cart_type = CART_TYPE_XEGS_32K;
		else if (size == 64*1024) cart_type = CART_TYPE_XEGS_64K;
		else if (size == 128*1024) cart_type = CART_TYPE_XEGS_128K;
		else {
			strcpy(errorBuf, "Unsupported ROM size ");
			cart_type = CART_TYPE_NONE;
			goto closefile;
		}
	}

	// special case for 4K carts to allow the standard 8k emulation to be used
	if (cart_type == CART_TYPE_4K) {
		memcpy(&cart_ram[4096], &cart_ram[0], 4096);
		memset(&cart_ram[0], 0xFF, 4096);
	}

	// special case for 2K carts to allow the standard 8k emulation to be used
	if (cart_type == CART_TYPE_2K) {
		memcpy(&cart_ram[6144], &cart_ram[0], 6144);
		memset(&cart_ram[0], 0xFF, 6144);
	}

	// special case for 4K carts to allow the phoenix 8k emulation to be used
	if (cart_type == CART_TYPE_BLIZZARD_4K) {
		memcpy(&cart_ram[4096], &cart_ram[0], 4096);
	}

closefile:
	f_close(&fil);
cleanup:
	f_mount(0, "", 1);

	return cart_type;
}


/*
 Theory of Operation
 -------------------
 Atari sends command to mcu on cart by writing to $D5DF ($D5E0-$D5FF = SDX)
 (extra paramters for the command in $D500-$D5DE)
 Atari must be running from RAM when it sends a command, since the mcu on the cart will
 go away at that point.
 Atari polls $D500 until it reads $11. At this point it knows the mcu is back
 and it is safe to rts back to code in cartridge ROM again.
 Results of the command are in $D501-$D5DF
*/

/*
 400/800 ATR mode
 ----------------
 Every machine, XL/XE included (upstream's XL/XE way, a patched OS copied
 into the RAM under the OS ROM, is gone: a 400/800 has no such RAM, and
 programs on an XL/XE may want it): the boot ROM traps the ROM OS's own SIO
 routine for D1: (A8PicoCart.asm, "400/800 ATR MODE"; docs/atr-400-800.md). Its trap
 code runs in the CCTL window, so here the window must stay served while the
 ATR file is read or written, which takes the flash file system tens of
 microseconds to many milliseconds: core 1 serves the bus (emulate_atr400 in
 cart_engines.h) and core 0 does the disk commands (atr400_run, atr_sio.c).

 The window, $D5xx (keep in step with AW_* in A8PicoCart.asm):
   $00-$EF  the trap's code, copied from the boot ROM at $1E00
   $F0-$F7  bytes the 6502 writes and reads back (saved vectors, command frame)
   $F8      AW_DATA: the sector buffer, moving on one byte per read or write
   $F9      AW_GO: a write starts the command in $F4-$F7; reads give 0 until
            it's done, then the SIO status
   $FA      AW_SHOW: write 1: the boot ROM visible at $A000 (RD5 high); 2:
            the 400/800's BASIC there instead (load_basic_rom); 0: nothing.
            Reads 2 if there is that BASIC, else 0
   $FB      AW_REWIND: write: AW_DATA back to the first byte
   $FC-$FF  'A8PC'
*/
#define ATR_WIN_ROM_OFFSET	0x1E00
#define AW_REGS			0xF0	// first register; writes below it are ignored
#define AW_CFB			0xF4
#define AW_DATA			0xF8
#define AW_GO			0xF9
#define AW_SHOW			0xFA
#define AW_REWIND		0xFB
#define AW_SIG			0xFC
#define ATR_BUF_SIZE	1024	// a power of two, >= 512 (atr_sio_command)

uint8_t atr_win[256];
uint8_t atr_buf[ATR_BUF_SIZE];
volatile uint32_t atr_go_seq;	// core 1 counts AW_GO writes; core 0 answers the latest
const uint8_t *atr_basic_rom;	// the 400/800's BASIC from /BASIC-ROM, or NULL

/* ---- Pass 1, XL/XE: pin S is PHI2. Exactly the original loops. ---- */
#define ENGINE(name)				name
#define BUS_CYCLE_VARS
#define WAIT_PHI2_HIGH(pins)		while (!((pins = gpio_get_all()) & PHI2_GPIO_MASK))
#define WAIT_PHI2_LOW()				while (gpio_get_all() & PHI2_GPIO_MASK)
#define CAPTURE_WRITE(pins, last)	last = pins; while ((pins = gpio_get_all()) & PHI2_GPIO_MASK) last = pins
#include "cart_engines.h"
#undef ENGINE
#undef BUS_CYCLE_VARS
#undef WAIT_PHI2_HIGH
#undef WAIT_PHI2_LOW
#undef CAPTURE_WRITE

/* ---- Pass 2, stock 400/800: pin S is RASTIME, falling with PHI2. ---- */
#define ENGINE(name)				name##_ras

#define BUS_CYCLE_VARS \
	const uint32_t ras_delay = ras_sample_delay; \
	const uint32_t ras_late = ras_late_delay; \
	bool fell = false;		/* this cycle's PHI2 fall already seen */ \
	uint32_t t_fall = 0;	/* SysTick at that fall */

// Wait for PHI2 to fall (unless this cycle's handler already saw it), then
// for ras_delay more core cycles, just before PHI2 rises, with the address
// valid. S4/S5 (74LS42 on the motherboard) are valid by then too, but CCTL
// comes through one more decoder on the 800's personality board (74LS138 after
// the 74LS42's S6) and can settle later: a missed $D5DF write leaves the menu
// waiting for $D500 = $11 for ever. So while no select is active, keep
// sampling until ras_late (~70ns after PHI2 rises, still in time to answer a
// read) and act on the first one that appears.
#define BUS_SELECT_MASK	(CCTL_GPIO_MASK | S4_GPIO_MASK | S5_GPIO_MASK)
#define WAIT_PHI2_HIGH(pins) do { \
	if (!fell) { while (gpio_get_all() & PHI2_GPIO_MASK) ; t_fall = systick_hw->cvr; } \
	fell = false; \
	while (((t_fall - systick_hw->cvr) & SYSTICK_MASK) < ras_delay) ;	/* SysTick counts down */ \
	pins = gpio_get_all(); \
	if (__builtin_expect((pins & BUS_SELECT_MASK) == BUS_SELECT_MASK, 0)) \
		while (((pins = gpio_get_all()) & BUS_SELECT_MASK) == BUS_SELECT_MASK && \
		       ((t_fall - systick_hw->cvr) & SYSTICK_MASK) < ras_late) ; \
} while (0)

// Pin S is low for only ~100ns, so if this cycle's fall was already seen
// (by CAPTURE_WRITE) don't wait for another one.
#define WAIT_PHI2_LOW() do { \
	if (!fell) { while (gpio_get_all() & PHI2_GPIO_MASK) ; t_fall = systick_hw->cvr; fell = true; } \
} while (0)

// RASTIME falls ~10ns after PHI2 (one gate), so keep the bus sample from one
// poll before the fall to stay inside the CPU's write data hold time.
#define CAPTURE_WRITE(pins, last) do { \
	uint32_t _p1 = pins, _p2 = pins; \
	while ((pins = gpio_get_all()) & PHI2_GPIO_MASK) { _p2 = _p1; _p1 = pins; } \
	t_fall = systick_hw->cvr; fell = true; \
	last = _p2; \
} while (0)

#include "cart_engines.h"
#undef ENGINE
#undef BUS_CYCLE_VARS
#undef WAIT_PHI2_HIGH
#undef WAIT_PHI2_LOW
#undef CAPTURE_WRITE

void __ram_deferred_func(emulate_standard_8k)() {
	// 8k
	RD4_LOW;
	RD5_HIGH;

    uint32_t pins;
    uint16_t addr;
	while (1)
	{      
		// wait for s5 low
        while ((pins = gpio_get_all()) & S5_GPIO_MASK) ;
        SET_DATA_MODE_OUT;
		// while s5 low
		while(!((pins = gpio_get_all()) & S5_GPIO_MASK)) {
			addr = pins & ADDR_GPIO_MASK;
			gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[addr]) << 13);
		}
        SET_DATA_MODE_IN;
	}
}

void __ram_deferred_func(emulate_standard_16k)() {
	// 16k
	RD4_HIGH;
	RD5_HIGH;

    uint32_t pins;
    uint16_t addr;
	while (1)
	{
		// wait for either s4 or s5 low
		while (((pins = gpio_get_all()) & S4_S5_GPIO_MASK) == S4_S5_GPIO_MASK) ;
		SET_DATA_MODE_OUT;
		if (!(pins & S4_GPIO_MASK)) {
			// while s4 low
			while(!((pins = gpio_get_all()) & S4_GPIO_MASK)) {
				addr = pins & ADDR_GPIO_MASK;
				gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[addr]) << 13);
			}
		}
		else {
			// while s5 low
			while(!((pins = gpio_get_all()) & S5_GPIO_MASK)) {
				addr = pins & ADDR_GPIO_MASK;
				gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_ram[0x2000|addr]) << 13);
			}
		}
		SET_DATA_MODE_IN;
	}
}

void emulate_cartridge(int cartType) {
	if (cartType == CART_TYPE_8K) emulate_standard_8k();
	else if (cartType == CART_TYPE_16K) emulate_standard_16k();
	else if (cartType == CART_TYPE_XEGS_32K) CALL_ENGINE(emulate_XEGS_32k, 0);
	else if (cartType == CART_TYPE_XEGS_64K) CALL_ENGINE(emulate_XEGS_64k, 0);
	else if (cartType == CART_TYPE_XEGS_128K) CALL_ENGINE(emulate_XEGS_128k, 0);
	else if (cartType == CART_TYPE_SW_XEGS_32K) CALL_ENGINE(emulate_XEGS_32k, 1);
	else if (cartType == CART_TYPE_SW_XEGS_64K) CALL_ENGINE(emulate_XEGS_64k, 1);
	else if (cartType == CART_TYPE_SW_XEGS_128K) CALL_ENGINE(emulate_XEGS_128k, 1);
	else if (cartType == CART_TYPE_BOUNTY_BOB) CALL_ENGINE(emulate_bounty_bob);
	else if (cartType == CART_TYPE_ATARIMAX_1MBIT) CALL_ENGINE(emulate_atarimax_128k);
	else if (cartType == CART_TYPE_WILLIAMS_64K) CALL_ENGINE(emulate_williams);
	else if (cartType == CART_TYPE_OSS_16K_TYPE_B) CALL_ENGINE(emulate_OSS_B);
	else if (cartType == CART_TYPE_OSS_8K) CALL_ENGINE(emulate_OSS_B);
	else if (cartType == CART_TYPE_OSS_16K_034M) CALL_ENGINE(emulate_OSS_A, 1);
	else if (cartType == CART_TYPE_OSS_16K_043M) CALL_ENGINE(emulate_OSS_A, 0);
	else if (cartType == CART_TYPE_MEGACART_16K) CALL_ENGINE(emulate_megacart, 16);
	else if (cartType == CART_TYPE_MEGACART_32K) CALL_ENGINE(emulate_megacart, 32);
	else if (cartType == CART_TYPE_MEGACART_64K) CALL_ENGINE(emulate_megacart, 64);
	else if (cartType == CART_TYPE_MEGACART_128K) CALL_ENGINE(emulate_megacart, 128);
	else if (cartType == CART_TYPE_SIC_128K) CALL_ENGINE(emulate_SIC);
	else if (cartType == CART_TYPE_SDX_64K) CALL_ENGINE(emulate_SDX, 64);
	else if (cartType == CART_TYPE_SDX_128K) CALL_ENGINE(emulate_SDX, 128);
	else if (cartType == CART_TYPE_DIAMOND_64K) CALL_ENGINE(emulate_diamond_express, 0xD0);
	else if (cartType == CART_TYPE_EXPRESS_64K) CALL_ENGINE(emulate_diamond_express, 0x70);
	else if (cartType == CART_TYPE_BLIZZARD_16K) CALL_ENGINE(emulate_blizzard);
	else if (cartType == CART_TYPE_4K) emulate_standard_8k();	// patch in load_file()
	else if (cartType == CART_TYPE_TURBOSOFT_64K) CALL_ENGINE(emulate_turbosoft, 64);
	else if (cartType == CART_TYPE_TURBOSOFT_128K) CALL_ENGINE(emulate_turbosoft, 128);
	else if (cartType == CART_TYPE_ATRAX_128K) CALL_ENGINE(emulate_atrax);
	else if (cartType == CART_TYPE_MICROCALC) CALL_ENGINE(emulate_microcalc);
	else if (cartType == CART_TYPE_2K) emulate_standard_8k();
	else if (cartType == CART_TYPE_PHOENIX_8K) CALL_ENGINE(emulate_phoenix_8k);
	else if (cartType == CART_TYPE_BLIZZARD_4K) CALL_ENGINE(emulate_phoenix_8k);
	else if (cartType == CART_TYPE_XEX) CALL_ENGINE(feed_XEX_loader);
	else
	{	// no cartridge (cartType = 0)
		RD4_LOW;
		RD5_LOW;
		while (1) ;
	}
}

/*
 The latest point in the cycle a late select (BUS_SAMPLE_LATE_CYCLES) is still
 looked for: a read found later than this can't be answered before PHI2
 falls (~30 cycles to the data, plus the 6502's setup time).
*/
#define BUS_LATE_BEFORE_END	45
static uint32_t ras_late_limit(void) { return measured_s_period > BUS_LATE_BEFORE_END ? measured_s_period - BUS_LATE_BEFORE_END : 0; }

static void set_ras_delay(uint32_t delay)
{
	ras_sample_delay = delay;
	ras_late_delay = delay + BUS_SAMPLE_LATE_CYCLES;
	if (ras_late_delay > ras_late_limit()) ras_late_delay = ras_late_limit() > delay ? ras_late_limit() : delay;
}

/*
 Measure pin S (PHI2 on XL/XE, RASTIME on a stock 400/800): average low time
 and period over MEASURE_CYCLES bus cycles, in core clock cycles, timed with
 SysTick, plus the shortest and longest low time (a short minimum would mean
 glitches on pin S).

 At power-on the Atari's clock may still be starting (the 800's 3.58MHz
 oscillator runs off its +12V rail) while the Pico, which now boots in a few
 ms, is already measuring. So measure_bus_timing() repeats the measurement
 until two in a row agree and the period is plausible, rather than falling
 back to XL/XE timing on the first odd reading.

 After a power-on it also keeps measuring until MEASURE_SETTLE_MS after the
 Pico's boot, and uses the last steady measurement from then: the first one,
 ~13ms after power-on, is taken while the 800's supplies are still coming up
 (an 800 needs a quick power off/on, which keeps the Pico and its first
 measurement, to start reliably). The first steady low time is kept for the
 banner (eN). With RD5 high from power-on (atari_cart_power_on) an 800's OS
 needs the menu ROM only at its cartridge check, ~329ms after its 6502
 starts, which is itself ~35-40ms after power-on (Altirra: the bus may float
 until then). After a reboot with the Atari already running (the cart's
 reset button, a watchdog reboot) it doesn't wait.

 It stops at MEASURE_DEADLINE_MS after the Pico's boot whatever it has, and
 takes the last plausible measurement, or XL/XE timing if there was none (no
 clock: nothing to serve yet anyway).
*/
#define MEASURE_CYCLES		128		// ~72us per attempt
#define MEASURE_TIMEOUT		200000	// polls, ~6ms at 250MHz; pin S toggles every ~0.56us
#define MEASURE_SETTLE_MS	200		// after a power-on: measure until then
#define MEASURE_DEADLINE_MS	250		// ms since the Pico's boot: the menu is served by then
uint32_t measured_s_low_min, measured_s_low_max, measured_tries, measured_at_ms;
uint32_t measured_early_low;		// the first steady measurement's low time
bool measured_stable;				// false: stopped by MEASURE_DEADLINE_MS

typedef struct { uint32_t low, period, low_min, low_max; } pin_s_timing_t;

// Wait for pin S to reach a level; t = SysTick then. Inlined, so a fall can
// be followed straight away by polling for the rise: RASTIME is low for only
// ~25 cycles, and work done in between would make it look longer.
#define WAIT_PIN_S(level, t) ({ 	uint32_t _n = MEASURE_TIMEOUT; 	while (_n && (((gpio_get_all() & PHI2_GPIO_MASK) != 0) != (level))) _n--; 	(t) = systick_hw->cvr; 	_n != 0; })

static bool __not_in_flash_func(measure_pin_s)(pin_s_timing_t *m)
{
	uint32_t t_rise, t_fall, t_prev_fall, low = 0, period = 0;
	uint32_t low_min = ~0u, low_max = 0;
	bool ok = WAIT_PIN_S(true, t_rise) && WAIT_PIN_S(false, t_prev_fall);
	for (int i = 0; ok && i < MEASURE_CYCLES; i++) {
		// pin S low: only poll for the rise
		ok = WAIT_PIN_S(true, t_rise);
		if (!ok) break;
		// pin S high (most of the cycle): book the low just ended
		uint32_t l = (t_prev_fall - t_rise) & SYSTICK_MASK;
		low += l;
		if (l < low_min) low_min = l;
		if (l > low_max) low_max = l;
		ok = WAIT_PIN_S(false, t_fall);
		period += (t_prev_fall - t_fall) & SYSTICK_MASK;
		t_prev_fall = t_fall;
	}
	if (!ok) return false;
	m->low = low / MEASURE_CYCLES;
	m->period = period / MEASURE_CYCLES;
	m->low_min = low_min;
	m->low_max = low_max;
	return true;
}

static bool close_to(uint32_t a, uint32_t b, uint32_t d) { return a + d >= b && b + d >= a; }

void __not_in_flash_func(measure_bus_timing)(uint32_t settle_ms)
{
	pin_s_timing_t prev = {0}, cur = {0};
	bool have_prev = false, stable = false, have_early = false;
	uint32_t irq = save_and_disable_interrupts();
	// SysTick: 24-bit down counter on the core clock, no interrupt
	systick_hw->csr = 0;
	systick_hw->rvr = SYSTICK_MASK;
	systick_hw->cvr = 0;
	systick_hw->csr = 0x5;	// ENABLE | CLKSOURCE=processor

	// the timer counts us since boot, with interrupts off too
	uint32_t tries = 0;
	while (1) {
		tries++;
		if (measure_pin_s(&cur)) {
			bool plausible = cur.period >= BUS_PERIOD_MIN_CYCLES && cur.period <= BUS_PERIOD_MAX_CYCLES;
			stable = plausible && have_prev && close_to(cur.period, prev.period, 2) && close_to(cur.low, prev.low, 3);
			prev = cur;
			have_prev = plausible;
			if (stable && !have_early) { measured_early_low = cur.low; have_early = true; }
		}
		else
			have_prev = stable = false;
		uint32_t now = time_us_32();
		if (stable && now >= settle_ms * 1000u)
			break;
		if (tries >= 2 && now >= MEASURE_DEADLINE_MS * 1000u)
			break;
	}
	restore_interrupts(irq);

	measured_tries = tries;
	measured_stable = stable;
	measured_at_ms = to_ms_since_boot(get_absolute_time());
	if (have_prev) {
		measured_s_low = prev.low;
		measured_s_period = prev.period;
		measured_s_low_min = prev.low_min;
		measured_s_low_max = prev.low_max;
	}
	bus_timing_t t = bus_timing_classify(measured_s_low, measured_s_period);
	ras_mode = t.ras_mode;
	set_ras_delay(t.sample_delay);
}

/*
 Test builds: a status line on the menu's credits line, in the 22 blank
 characters before "Electrotrains 2023". Until the first command, the bus
 measurement, e.g.
     R37/35-43 139 e37 t200
 R = 400/800 (RASTIME) timing, X = XL/XE (PHI2) timing; then pin S low time
 average/min-max and period, in 4ns core clock cycles; eN = the low time of
 the first steady measurement, ~13ms after power-on (the one used before
 MEASURE_SETTLE_MS), or dN = none steady by MEASURE_DEADLINE_MS; tN = ms from
 the Pico's boot to the menu being served.
 Once commands have come, the command log, which the menu shows when it draws
 its title again (RESET), e.g.
     R37 n12 r1 d0 01 02
 n12 = commands since power-on; r1 = commands the menu had to send again;
 d0 = of those, ones already run (only the answer was lost); then the last
 two commands, the newest last.
*/
#ifndef SHOW_BUS_TIMING_IN_MENU
#define SHOW_BUS_TIMING_IN_MENU 1
#endif

uint32_t cmd_count;		// commands received since power-on (kept over a watchdog reboot)
uint32_t cmd_last4;		// the last four command bytes, the newest in the low byte
uint32_t cmd_resends;	// commands the menu had to send again (no answer in ~0.5s)
uint32_t cmd_dups;		// ... of them, ones already run (only the answer was missed)

static uint8_t atascii_to_internal(char c)
{
	return (c >= 0x20 && c < 0x60) ? c - 0x20 : (c < 0x20 ? c + 0x40 : c);
}

static void show_status_in_menu(void)
{
	static const char credit[] = "Electrotrains 2023";
	static int at = -1;		// where the 22 blank characters start in boot_rom
	const size_t gap = 22, len = sizeof(credit) - 1;
	if (at < 0) {
		for (size_t i = gap; at < 0 && i + len <= sizeof(boot_rom); i++) {
			size_t j = 0;
			while (j < len && boot_rom[i + j] == atascii_to_internal(credit[j])) j++;
			if (j == len) at = i - gap;
		}
		if (at < 0) return;
	}
	char text[23];	// up to the 22 blank characters, and the NUL
	if (cmd_count == 0)
		snprintf(text, sizeof text, "%c%lu/%lu-%lu %lu %c%lu t%lu", ras_mode ? 'R' : 'X',
			(unsigned long)measured_s_low, (unsigned long)measured_s_low_min, (unsigned long)measured_s_low_max,
			(unsigned long)measured_s_period, measured_stable ? 'e' : 'd',
			(unsigned long)(measured_stable ? measured_early_low : (measured_tries < 99 ? measured_tries : 99)),
			(unsigned long)measured_at_ms);
	else
		snprintf(text, sizeof text, "%c%lu s%lu n%lu r%lu d%lu %02lX", ras_mode ? 'R' : 'X',
			(unsigned long)measured_s_low, (unsigned long)ras_sample_delay, (unsigned long)cmd_count,
			(unsigned long)cmd_resends, (unsigned long)cmd_dups, (unsigned long)(cmd_last4 & 0xFF));
	size_t n = strlen(text);
	for (size_t k = 0; k < gap; k++)
		boot_rom[at + k] = atascii_to_internal(k < n ? text[k] : ' ');
}

/* 400/800 ATR mode (see above) */

static int atr400_read_page(void *ctx, uint32_t sector, uint8_t page, uint8_t *buf)
{
	(void)ctx;
	return read_atr_sector(sector, page, buf);
}

static int atr400_write_page(void *ctx, uint32_t sector, uint8_t page, const uint8_t *buf)
{
	(void)ctx;
	return write_atr_sector(sector, page, (uint8_t *)buf);
}

static int atr400_format(void *ctx)
{
	(void)ctx;
	// in RAM, not const: FatFs writes whole sectors straight from it, and
	// flash can't be read while it's being programmed
	static uint8_t zero[512];
	MountedATR *m = &mountedATRs[0];
	UINT bw;
	if (f_lseek(&m->fil, ATR_HEADER_SIZE) != FR_OK)
		return 1;
	for (int left = m->filesize - ATR_HEADER_SIZE; left > 0; left -= sizeof(zero)) {
		UINT n = left < (int)sizeof(zero) ? (UINT)left : sizeof(zero);
		if (f_write(&m->fil, zero, n, &bw) != FR_OK || bw != n)
			return 1;
	}
	return f_sync(&m->fil) != FR_OK;
}

// The boot ROM holds the window's code (A8PicoCart.asm, AtrWin) and marks it
bool atr400_rom_ok(void)
{
	return memcmp(&boot_rom[ATR_WIN_ROM_OFFSET + AW_SIG], "A8PC", 4) == 0;
}

// core 1: the bus, forever. In RAM, like all it calls: core 0 writes flash.
static void __ram_deferred_func(atr400_core1)(void)
{
	// SysTick is per core; the 400/800 bus loop times bus cycles with it
	systick_hw->csr = 0;
	systick_hw->rvr = SYSTICK_MASK;
	systick_hw->cvr = 0;
	systick_hw->csr = 0x5;	// ENABLE | CLKSOURCE=processor
	CALL_ENGINE(emulate_atr400);
}

// core 0: start core 1 on the bus, then do the disk commands. Never returns.
void atr400_run(void)
{
	MountedATR *m = &mountedATRs[0];
	atr_disk_t disk = {
		.sector_size = m->atrHeader.secSize,
		.num_sectors = atr_num_sectors(m->atrHeader.secSize, m->filesize - ATR_HEADER_SIZE),
		.read_only = false,
		.read_page = atr400_read_page,
		.write_page = atr400_write_page,
		.format = atr400_format,
		.ctx = NULL,
	};
	memcpy(atr_win, &boot_rom[ATR_WIN_ROM_OFFSET], sizeof(atr_win));
	atr_win[AW_GO] = 0;
	atr_win[AW_SHOW] = atr_basic_rom ? 2 : 0;	// (writes don't change it)
	uint32_t done_seq = atr_go_seq;

	// core 1 wins RAM bank conflicts with core 0's file system work
	bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_PROC1_BITS;
	multicore_launch_core1(atr400_core1);

	while (1) {
		uint32_t seq = atr_go_seq;
		if (seq == done_seq) {
			__wfe();
			continue;
		}
		uint8_t cfb[4];
		memcpy(cfb, &atr_win[AW_CFB], sizeof(cfb));
		uint8_t status = atr_sio_command(&disk, cfb, atr_buf);
		done_seq = seq;
		__dmb();	// the buffer before the status
		if (atr_go_seq == seq)	// (else a newer command, after a RESET: answer that)
			atr_win[AW_GO] = status;
	}
}

/*
 Diagnostics for the 400/800 hang after the menu's title: a firmware crash or
 stall while it works on a command looks, from the Atari, like a lost command
 (the menu waits for $D500 = $11 for ever). So a HardFault, or a command that
 takes over CMD_WATCHDOG_MS, reboots the Pico through the watchdog, and the
 rebooted firmware hands the menu an error message instead: the menu shows it
 (READ_CUR_DIR) or lists it (GET_DIR_ENTRY). What happened survives the reboot
 in the watchdog's scratch registers 0-3 (the SDK uses 4-7).
*/
#define DIAG_MAGIC			0xA8D1A000u
#define DIAG_MAGIC_MASK		0xFFFFF000u
#define DIAG_FAULT			1	// HardFault; scratch 1 = the faulting PC
#define DIAG_HANG			2	// a command ran over CMD_WATCHDOG_MS
#define CMD_WATCHDOG_MS		4000

static void __no_inline_not_in_flash_func(diag_reboot)(uint32_t kind, uint32_t pc)
{
	watchdog_hw->scratch[0] = DIAG_MAGIC | kind;
	watchdog_hw->scratch[1] = pc;
	watchdog_hw->scratch[2] = cmd_count;
	watchdog_hw->scratch[3] = cmd_last4;
	hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
	watchdog_hw->scratch[4] = 0;	// a normal boot, not the SDK's reboot to a PC
	psm_hw->wdsel = PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS);
	watchdog_hw->ctrl = WATCHDOG_CTRL_TRIGGER_BITS;
	while (1) ;
}

// false once a cartridge or the 400/800 ATR mode runs: a reboot would then
// take the cartridge away from a running program (in ATR mode core 1 keeps
// serving the bus even if core 0 faults)
volatile bool diag_in_menu = true;

void __no_inline_not_in_flash_func(hardfault_report)(const uint32_t *frame)
{
	if (diag_in_menu)
		diag_reboot(DIAG_FAULT, frame[6]);	// the stacked PC
	while (1) ;		// as the SDK's handler: this core stops
}

// replaces the SDK's (crt0.S, weak): find the exception frame, then report
void __attribute__((naked)) isr_hardfault(void)
{
	__asm volatile (
		"movs r0, #4\n"
		"mov r1, lr\n"
		"tst r0, r1\n"
		"beq 1f\n"
		"mrs r0, psp\n"
		"b 2f\n"
		"1: mrs r0, msp\n"
		"2: ldr r1, =hardfault_report\n"
		"bx r1\n"
		".ltorg\n");
}

// a command starts: if it doesn't finish in time, the watchdog says so
static void cmd_watch(int cmd)
{
	watchdog_hw->scratch[0] = DIAG_MAGIC | DIAG_HANG;
	watchdog_hw->scratch[1] = 0;
	watchdog_hw->scratch[2] = cmd_count;
	watchdog_hw->scratch[3] = cmd_last4;
	watchdog_enable(CMD_WATCHDOG_MS, true);
}

static void cmd_done(void)
{
	hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);	// (SDK 1.5.1 has no watchdog_disable)
	watchdog_hw->scratch[0] = 0;
}

/*
 Bus timing scan (400/800, CART_CMD_BUS_SCAN): the RAS-mode sample point,
 found on the machine itself rather than from the pin S measurement alone.
 The menu runs a loop in RAM (A8PicoCart.asm, ScanLoop) that reads a pattern
 from the CCTL window ($D5A0-$D5AF) and from the cartridge ROM ($BF00-$BF0F)
 and writes each byte straight back ($D5B0+i and $D5C0+i). The cartridge
 knows what the 6502 should have read, so each echo is a check of a read and
 a write cycle. Here the sample point steps through SCAN_STEPS delays after
 the pin S fall, SCAN_STEP_CYCLES bus cycles each, counting good echoes; the
 new sample point is the middle of the widest run of delays with (nearly)
 the best count. Then $D5D0 = $A5 ends the menu's loop, and $D560 holds a
 map of the scan for the menu to show:
     45 ...+++####*#####++.... 107
 one character per delay: '#' as good as the best, '+' over 90%, '-' over
 10%, '.' the rest, '*' the chosen one.
 It starts with SCAN_WARMUP_CYCLES at the old sample point, for the menu to
 finish the command's handshake and start its loop. The delays scanned go
 from the sample point in use (never earlier: see bus_scan) to
 SCAN_LAST_BEFORE_END cycles before the cycle ends.
*/
#define SCAN_STEPS			32		// at most: from the old minimum to SCAN_LAST_BEFORE_END
#define SCAN_STEP			2		// core cycles between delays
#define SCAN_LAST_BEFORE_END	55	// the last delay: this many cycles before the cycle ends.
									// Later, a read can't be answered in time and the
									// cart misframes cycles and drives RAM cycles (rp2040js)
#define SCAN_STEP_CYCLES	16384	// bus cycles per delay (~9ms)
#define SCAN_WARMUP_CYCLES	16384
#define SCAN_PAT_CCTL		0xA0	// $D5A0-$D5AF: pattern; echoes to $D5B0+i
#define SCAN_ECHO_CCTL		0xB0
#define SCAN_PAT_ROM		0x1F00	// $BF00-$BF0F in the menu ROM: pattern; echoes to $D5C0+i
#define SCAN_ECHO_ROM		0xC0
#define SCAN_DONE			0xD0	// $D5D0 = $A5: the scan is over
#define SCAN_MAP			0x60	// $D560: the map, 40 characters
uint32_t scan_ok[SCAN_STEPS];
uint32_t scan_first, scan_chosen;	// for the banner

static uint8_t scan_pattern(int i) { return (uint8_t)(0x5A ^ (i * 0x3B)); }

// a read answered: keep driving until pin S falls (as WAIT_PHI2_LOW)
#define SCAN_END_OF_READ() do { \
	while (gpio_get_all() & PHI2_GPIO_MASK) ; \
	t_fall = systick_hw->cvr; fell = true; \
	SET_DATA_MODE_IN; \
} while (0)

// returns the steps scanned: it stops SCAN_PAST_EDGE steps after the echoes
// fall below half the best so far (past the eye's late edge, where the cart
// can misframe cycles and drive RAM cycles: rp2040js, td=130, 12 steps past)
#define SCAN_PAST_EDGE	2
static int __no_inline_not_in_flash_func(bus_scan_loop)(uint32_t first, int steps, uint32_t base, uint32_t limit)
{
	uint32_t best_so_far = 0, past_edge = 0;
	for (int i = 0; i < 16; i++)
		cart_d5xx[SCAN_PAT_CCTL + i] = scan_pattern(i);
	for (int i = 0; i < SCAN_STEPS; i++)
		scan_ok[i] = 0;
	uint32_t irq = save_and_disable_interrupts();
	uint32_t delay = base, late = base + BUS_SAMPLE_LATE_CYCLES;
	uint32_t left = SCAN_WARMUP_CYCLES, pins, t_fall = 0;
	int step = -1;
	bool fell = false;
	while (1) {
		if (!fell) { while (gpio_get_all() & PHI2_GPIO_MASK) ; t_fall = systick_hw->cvr; }
		fell = false;
		if (--left == 0) {
			if (step >= 0) {
				if (scan_ok[step] > best_so_far) best_so_far = scan_ok[step];
				else if (scan_ok[step] * 2 < best_so_far && ++past_edge >= SCAN_PAST_EDGE) { step++; break; }
			}
			if (++step == steps)
				break;
			delay = first + step * SCAN_STEP;
			late = delay + BUS_SAMPLE_LATE_CYCLES;
			if (late > limit) late = limit;
			left = SCAN_STEP_CYCLES;
		}
		// as WAIT_PHI2_HIGH in RAS mode, with this step's delay
		while (((t_fall - systick_hw->cvr) & SYSTICK_MASK) < delay) ;
		pins = gpio_get_all();
		if ((pins & BUS_SELECT_MASK) == BUS_SELECT_MASK)
			while (((pins = gpio_get_all()) & BUS_SELECT_MASK) == BUS_SELECT_MASK &&
			       ((t_fall - systick_hw->cvr) & SYSTICK_MASK) < late) ;
		if (!(pins & CCTL_GPIO_MASK)) {
			uint8_t addr = pins & 0xFF;
			if (pins & RW_GPIO_MASK) {
				SET_DATA_MODE_OUT;
				gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)cart_d5xx[addr]) << 13);
				SCAN_END_OF_READ();
			}
			else {
				uint32_t p1 = pins, p2 = pins;
				while ((pins = gpio_get_all()) & PHI2_GPIO_MASK) { p2 = p1; p1 = pins; }
				t_fall = systick_hw->cvr; fell = true;
				uint8_t data = (p2 & DATA_GPIO_MASK) >> 13;
				if (step >= 0) {
					if ((addr & 0xF0) == SCAN_ECHO_CCTL) {
						if (data == cart_d5xx[SCAN_PAT_CCTL + (addr & 15)]) scan_ok[step]++;
					}
					else if ((addr & 0xF0) == SCAN_ECHO_ROM) {
						if (data == boot_rom[SCAN_PAT_ROM + (addr & 15)]) scan_ok[step]++;
					}
				}
			}
		}
		else if (!(pins & S5_GPIO_MASK)) {
			SET_DATA_MODE_OUT;
			gpio_put_masked(DATA_GPIO_MASK, ((uint32_t)boot_rom[pins & ADDR_GPIO_MASK]) << 13);
			SCAN_END_OF_READ();
		}
	}
	restore_interrupts(irq);
	return step;
}

// Returns the new sample delay (or the old one, if the menu didn't take part)
static uint32_t bus_scan(void)
{
	uint32_t base = ras_sample_delay;
	// never earlier than the sample point in use: earlier, the address and
	// selects may not have settled, and the cart would drive RAM cycles
	// (rp2040js, tads=200), which could crash the 6502 running ScanLoop
	uint32_t first = base;
	uint32_t last = measured_s_period - SCAN_LAST_BEFORE_END;
	if (last < first) last = first;
	int steps = (last - first) / SCAN_STEP + 1;
	if (steps > SCAN_STEPS) steps = SCAN_STEPS;
	steps = bus_scan_loop(first, steps, base, ras_late_limit());

	uint32_t best = 0;
	for (int i = 0; i < steps; i++)
		if (scan_ok[i] > best) best = scan_ok[i];
	// the widest run of steps within 1/256 of the best
	int run_start = -1, best_start = -1, best_len = 0;
	for (int i = 0; i <= steps; i++) {
		bool good = i < steps && best > 0 && scan_ok[i] + best / 256 >= best;
		if (good && run_start < 0) run_start = i;
		if (!good && run_start >= 0) {
			if (i - run_start > best_len) { best_len = i - run_start; best_start = run_start; }
			run_start = -1;
		}
	}
	uint32_t chosen = base;
	int chosen_step = -1;
	if (best >= 64 && best_len > 0) {	// (64: the menu's loop ran)
		chosen_step = best_start + best_len / 2;
		chosen = first + chosen_step * SCAN_STEP;
	}
	char map[SCAN_STEPS + 1];
	for (int i = 0; i < steps; i++)
		map[i] = i == chosen_step ? '*' : best == 0 ? '?' : scan_ok[i] + best / 256 >= best ? '#' :
			scan_ok[i] * 10 >= best * 9 ? '+' : scan_ok[i] * 10 >= best ? '-' : '.';
	map[steps] = 0;
	memset(&cart_d5xx[SCAN_MAP], ' ', 40);
	char line[48];
	int n = snprintf(line, sizeof line, "%2lu %s %lu", (unsigned long)first, map,
		(unsigned long)(first + (steps - 1) * SCAN_STEP));
	memcpy(&cart_d5xx[SCAN_MAP], line, n < 40 ? n : 40);
	scan_first = first;
	scan_chosen = chosen;
	return chosen;
}

void __not_in_flash_func(atari_cart_main)()
{
	// RD4/RD5 are already outputs (atari_cart_power_on): re-initialising them
	// would make them inputs for a moment, and the 800's pull-downs would
	// drop RD5
    gpio_init_mask(ALL_GPIO_MASK & ~RD_GPIO_MASK);

    gpio_set_dir_in_masked(ADDR_GPIO_MASK|DATA_GPIO_MASK|CCTL_GPIO_MASK|PHI2_GPIO_MASK|RW_GPIO_MASK|S4_GPIO_MASK|S5_GPIO_MASK);

	// overclocking isn't necessary for most functions - but XEGS carts weren't working without it
	// I guess we might as well have it on all the time.
	set_sys_clock_khz(250000, true);

	// RAM that crt0 left alone to get here sooner (see "Power-on" above)
	_Static_assert(sizeof(A8PicoCart_rom) == sizeof(boot_rom), "rom.h must be an 8K ROM");
	memcpy(boot_rom, A8PicoCart_rom, sizeof(boot_rom));

	// a watchdog reboot (diag_reboot, cmd_watch) with the Atari running: what
	// went wrong, and the command log, survive in the watchdog's scratch
	bool wd_reboot = watchdog_caused_reboot();
	uint32_t diag = watchdog_hw->scratch[0], diag_pc = watchdog_hw->scratch[1];
	watchdog_hw->scratch[0] = 0;
	if (wd_reboot && (diag & DIAG_MAGIC_MASK) == DIAG_MAGIC) {
		cmd_count = watchdog_hw->scratch[2];
		cmd_last4 = watchdog_hw->scratch[3];
	}
	else
		diag = 0;
	// wait for the Atari's supplies to settle only after a power-on (not
	// after the RUN pin, the cart's reset button, or a watchdog reboot)
	bool power_on = !wd_reboot && !(vreg_and_chip_reset_hw->chip_reset & VREG_AND_CHIP_RESET_CHIP_RESET_HAD_RUN_BITS);

	// XL/XE PHI2 or 400/800 RASTIME on cartridge pin S?
	measure_bus_timing(power_on ? MEASURE_SETTLE_MS : 0);

	// All of the cart's own set-up before the menu is served, so the menu's
	// first command finds nothing heavy left to do: with RD5 high from
	// power-on the OS needs the menu ROM only at its cartridge check (~329ms
	// after the 6502 starts), and this takes a few ms
	memcpy(__ram_deferred_start__, __ram_deferred_source__, __ram_deferred_end__ - __ram_deferred_start__);
	memset(cart_ram, 0, sizeof(cart_ram));
	if (!fatfs_is_mounted())
		mount_fatfs_disk();
	measured_at_ms = to_ms_since_boot(get_absolute_time());	// (the banner's tN: menu served)
	if (SHOW_BUS_TIMING_IN_MENU)
		show_status_in_menu();

	int cartType = 0;
	char curPath[256] = "";
	char path[256];

	/*
	 The menu's command handshake (A8PicoCart.asm, WaitCode): with each
	 command it writes a sequence number to $D5DE (never 0) and the re-send
	 count to $D5DC, and waits for $D500 = $11 with the number echoed in
	 $D5DD, re-sending after ~0.5s. A re-send of the command already run (its
	 answer was missed) is answered again, not run twice: UP_DIR or opening a
	 folder twice would change the path. Other clients (the XEX loader, the
	 boot ROM's own reboot code) never write $D5DE, and it's cleared after each command, so
	 for them it's 0: no sequence, as before.
	*/
	uint8_t last_seq = 0;
    while (1) {
		cmd_done();
		cart_d5xx[0xDD] = last_seq;
		if (SHOW_BUS_TIMING_IN_MENU && cmd_count)
			show_status_in_menu();
        int cmd = CALL_ENGINE(emulate_boot_rom, boot_rom_atr_mode);

		uint8_t seq = cart_d5xx[0xDE];
		if (cart_d5xx[0xDC])
			cmd_resends++;
		cart_d5xx[0xDE] = cart_d5xx[0xDC] = 0;
		if (seq && seq == last_seq) {
			cmd_dups++;
			continue;
		}
		last_seq = seq;

		if (diag) {
			// after a watchdog reboot: the menu's (re-sent) command gets what
			// went wrong as its error, read at $D502, instead of running
			cart_d5xx[0x01] = 1;
			if ((diag & ~DIAG_MAGIC_MASK) == DIAG_FAULT)
				snprintf((char*)&cart_d5xx[0x02], 31, "Pico fault PC %08lX cmd %02lX", (unsigned long)diag_pc, (unsigned long)(cmd_last4 & 0xFF));
			else
				snprintf((char*)&cart_d5xx[0x02], 31, "Pico stalled in cmd %02lX n%lu", (unsigned long)(cmd_last4 & 0xFF), (unsigned long)cmd_count);
			diag = 0;
			continue;
		}

		cmd_count++;
		cmd_last4 = cmd_last4 << 8 | (cmd & 0xFF);
		// formatting the flash takes minutes, and ACTIVATE_CART never comes back
		if (cmd != CART_CMD_RESET_FLASH && cmd != CART_CMD_ACTIVATE_CART)
			cmd_watch(cmd);

        // OPEN ITEM n
        if (cmd == CART_CMD_OPEN_ITEM) 
        {
			int n = cart_d5xx[0x00];
			DIR_ENTRY *entry = (DIR_ENTRY *)&cart_ram[0];
			if (entry[n].isDir)
			{	// directory
				strcat(curPath, "/");
				strcat(curPath, entry[n].filename);
				cart_d5xx[0x01] = 0; // path changed
			}
			else
			{	// file/search result
				if (entry[n].full_path[0])
					strcpy(path, entry[n].full_path);	// search result
				else
					strcpy(path, curPath); // file in current directory
				strcat(path, "/");
				strcat(path, entry[n].filename);
				if (strcasecmp(get_filename_ext(entry[n].filename), "ATR")==0)
				{	// ATR: the menu then sends CART_CMD_MOUNT_ATR_400 (the SIO
					// trap, on every machine)
					cart_d5xx[0x01] = 3;	// ATR
					cartType = CART_TYPE_ATR;
				}
				else
				{	// ROM,CAR or XEX
					cartType = load_file(path);
					if (cartType)
						cart_d5xx[0x01] = (cartType != CART_TYPE_XEX ? 1 : 2);	// file was loaded
					else
					{
						cart_d5xx[0x01] = 4;	// error
						strcpy((char*)&cart_d5xx[0x02], errorBuf);
					}
				}
			}
		}
		// READ DIR
		else if (cmd == CART_CMD_READ_CUR_DIR)
        {
 			int ret = read_directory(curPath);
			if (ret) {
				cart_d5xx[0x01] = 0;	// ok
				cart_d5xx[0x02] = num_dir_entries;
			}
			else
			{
				cart_d5xx[0x01] = 1;	// error
				strcpy((char*)&cart_d5xx[0x02], errorBuf);
			}           
        }
		// GET DIR ENTRY n
		else if (cmd == CART_CMD_GET_DIR_ENTRY)
		{
			int n = cart_d5xx[0x00];
			DIR_ENTRY *entry = (DIR_ENTRY *)&cart_ram[0];
			cart_d5xx[0x01] = entry[n].isDir;
			strcpy((char*)&cart_d5xx[0x02], entry[n].long_filename);
		}
		// UP A DIRECTORY LEVEL
		else if (cmd == CART_CMD_UP_DIR)
		{
			int len = strlen(curPath);
			while (len && curPath[--len] != '/');
			curPath[len] = 0;
		}
		// ROOT DIR (when atari reset pressed)
		else if (cmd == CART_CMD_ROOT_DIR)
			curPath[0] = 0;
		// SEARCH str
		else if (cmd == CART_CMD_SEARCH)
		{
			char searchStr[32];
			strcpy(searchStr, (char*)&cart_d5xx[0x00]);
			int	ret = search_directory(curPath, searchStr);
			if (ret) {
				cart_d5xx[0x01] = 0;	// ok
				cart_d5xx[0x02] = num_dir_entries;
			}
			else
			{
				cart_d5xx[0x01] = 1;	// error
				strcpy((char*)&cart_d5xx[0x02], errorBuf);
			}
		}
		// MOUNT ATR FOR THE 400/800 ATR MODE (activated by CART_CMD_ACTIVATE_CART)
		else if (cmd == CART_CMD_MOUNT_ATR_400)
		{
			int ret = 4;
			if (cartType == CART_TYPE_ATR && atr400_rom_ok()) {
				doneFatFsInit = 0;	// the menu's directory reads unmount the volume
				ret = mount_atr(path);
			}
			if (ret == 0) {
				atr_basic_rom = load_basic_rom();
				cartType = CART_TYPE_ATR_400;
				cart_d5xx[0x01] = 0;
			}
			else {
				cart_d5xx[0x01] = 1;	// error
				strcpy((char*)&cart_d5xx[0x02], ret == 3 ? "Bad ATR file" : ret == 4 ? "No 400/800 ATR code in ROM" : "Can't open ATR file");
			}
		}
		// BUS TIMING SCAN (400/800): the menu runs its echo loop meanwhile
		else if (cmd == CART_CMD_BUS_SCAN)
		{
			memset(&cart_d5xx[SCAN_MAP], ' ', 40);
			if (ras_mode) {
				// the scan serves cart_d5xx: it answers the handshake itself
				cart_d5xx[0x00] = 0x11;
				cart_d5xx[0xDD] = last_seq;
				cart_d5xx[SCAN_DONE] = 0;
				cmd_done();
				set_ras_delay(bus_scan());
			}
			else
				memcpy(&cart_d5xx[SCAN_MAP], "XL/XE: PHI2 timing, no scan", 27);
			cart_d5xx[SCAN_DONE] = 0xA5;
		}
		// RESET FLASH FS (when boot with joystick 0 fire pressed)
		else if (cmd == CART_CMD_RESET_FLASH)
			create_fatfs_disk();
		// NO CART
		else if (cmd == CART_CMD_NO_CART)
			cartType = 0;
		// REBOOT TO CART
		else if (cmd == CART_CMD_ACTIVATE_CART)
		{
			if (cartType == CART_TYPE_NONE && (cmd_last4 >> 8 & 0xFF) != CART_CMD_NO_CART) {
				// Not something the menu sends: with nothing chosen it sends
				// NO_CART first (X=Boot). Most likely a misread command byte,
				// and obeying it would drop RD5 and leave the menu waiting for
				// ever, so say so instead (the menu lists or shows it)
				cart_d5xx[0x01] = 1;
				snprintf((char*)&cart_d5xx[0x02], 31, "Ignored cmd FF n%lu, prev %02lX", (unsigned long)cmd_count, (unsigned long)(cmd_last4 >> 8 & 0xFF));
			}
			else if (cartType == CART_TYPE_ATR_400) {
				diag_in_menu = false;
				atr400_run();
			}
			else {
				diag_in_menu = false;
				emulate_cartridge(cartType);
			}
		}
    }
}
