/**
 *    _   ___ ___ _       ___          _   
 *   /_\ ( _ ) _ (_)__ _ / __|__ _ _ _| |_ 
 *  / _ \/ _ \  _/ / _/_\ (__/ _` | '_|  _|
 * /_/ \_\___/_| |_\__\_/\___\__,_|_|  \__|
 *                                         
 * 
 * Atari 8-bit cartridge for Raspberry Pi Pico (16MB clone with all GPIO)
 *
 * Robin Edwards 2023
 *
 * Needs to be a release NOT debug build for the cartridge emulation to work
 * 
 * Edit myboard.h depending on the type of flash memory on the pico clone
 */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/time.h"
#include "tusb.h"
#include "hardware/clocks.h"
#include "hardware/resets.h"
#include "hardware/structs/rosc.h"
#include "hardware/structs/xip_ctrl.h"
#include "pico/bootrom.h"

#include "atari_cart.h"
#include "fatfs_disk.h"
#include "flash_test.h"

void cdc_task(void);

// Boot diagnostics, for the 400/800 power-on race: flash cache (XIP) reads
// and misses before main(), most of them crt0 copying .data at the ring
// oscillator clock. Send '?' on the USB serial port to print them.
static uint32_t boot_xip_acc, boot_xip_hit;

int main(void)
{
    boot_xip_acc = xip_ctrl_hw->ctr_acc;
    boot_xip_hit = xip_ctrl_hw->ctr_hit;

    // RD5 high before anything else: a 400/800 sizes its RAM (and so decides
    // whether there's a cartridge) ~0.25ms after its 6502 starts
    atari_cart_power_on();

    // check to see if we are plugged into Atari 8-bit
    // by checking for high on PHI2 gpio for 100ms
    gpio_init(ATARI_PHI2_PIN);
    gpio_set_dir(ATARI_PHI2_PIN, GPIO_IN);
    while (to_ms_since_boot(get_absolute_time()) < 100)
    {
      if (gpio_get(ATARI_PHI2_PIN))
        atari_cart_main();
    }

  // we are presumably powered from USB
  // enter USB mass storage mode
  atari_cart_usb_mode();

  // the 400/800's BASIC for disk images goes in /BASIC-ROM: make it (with a
  // README) before the PC sees the drive, if it isn't there. USB off first:
  // the SDK doesn't reset it at start-up, so after a reboot from the
  // bootloader (a new UF2) the PC still sees a device, which doesn't answer
  // while the flash is written, and Windows gives up on the port
  reset_block(RESETS_RESET_USBCTRL_BITS);
  if (!mount_fatfs_disk())
    create_fatfs_disk();
  basic_rom_folder_init();

  stdio_init_all();   // for serial output, via printf()
  printf("Start up\n");  

  // init device stack on configured roothub port
  tud_init(BOARD_TUD_RHPORT);

  while (1)
  {
    tud_task(); // tinyusb device task

    cdc_task();
  }

  return 0;
}

//--------------------------------------------------------------------+
// Device callbacks
//--------------------------------------------------------------------+

// Invoked when device is mounted
void tud_mount_cb(void)
{
  printf("Device mounted\n"); 
  if (!mount_fatfs_disk())
    create_fatfs_disk();
}

// Invoked when device is unmounted
void tud_umount_cb(void)
{
  printf("Device unmounted\n");  
}

// Invoked when usb bus is suspended
// remote_wakeup_en : if host allow us  to perform remote wakeup
// Within 7ms, device must draw an average of current less than 2.5 mA from bus
void tud_suspend_cb(bool remote_wakeup_en)
{
  (void) remote_wakeup_en;
//  blink_interval_ms = BLINK_SUSPENDED;
}

// Invoked when usb bus is resumed
void tud_resume_cb(void)
{
//  blink_interval_ms = BLINK_MOUNTED;
}


//--------------------------------------------------------------------+
// USB CDC
//--------------------------------------------------------------------+

// the CDC transmit buffer is smaller than a line: send it in pieces
static void cdc_puts(const char *s)
{
  int n = strlen(s);
  for (int sent = 0, tries = 0; sent < n && tries < 1000; tries++)
  {
    sent += tud_cdc_write(s + sent, n - sent);
    tud_cdc_write_flush();
    tud_task();
  }
}

// USB serial commands:
//   ?  boot diagnostics, flash chip and RX sample delay
//   F  flash read test at the cart's 250MHz clock (flash_test.c, ~10s)
//   B  reboot into the RP2040's USB bootloader (RPI-RP2), as if BOOTSEL
//      were held, to flash a new UF2 without opening the case
void cdc_task(void)
{
  // connected() check for DTR bit
  // Most but not all terminal client set this when making connection
  // if ( tud_cdc_connected() )
  {
    // connected and there are data available
    if ( tud_cdc_available() )
    {
      // read data
      char buf[64];
      uint32_t count = tud_cdc_read(buf, sizeof(buf));
      (void) count;

      if (memchr(buf, '?', count))
      {
        // each miss is ~32 flash clocks = 128 system clocks (flash divider 4)
        uint32_t rosc_khz = frequency_count_khz(CLOCKS_FC0_SRC_VALUE_ROSC_CLKSRC);
        uint32_t div = rosc_hw->div & 0x1f, misses = boot_xip_acc - boot_xip_hit;
        char line[300];
        snprintf(line, sizeof line,
          "A8PicoCart-400-800 boot: ring osc %lu kHz (/%lu); before main() %lu flash reads, %lu misses"
          " = ~%lu ms of flash waits (~%lu ms with the old /16); flash JEDEC id %06lx, RX sample delay %lu\r\n",
          (unsigned long)rosc_khz, (unsigned long)(div ? div : 32), (unsigned long)boot_xip_acc,
          (unsigned long)misses, (unsigned long)(rosc_khz ? misses * 128 / rosc_khz : 0),
          (unsigned long)(rosc_khz && div ? misses * 128 * (16 / div) / rosc_khz : 0),
          (unsigned long)flash_jedec_id(), (unsigned long)flash_rx_sample_dly());
        cdc_puts(line);
        return;
      }
      if (memchr(buf, 'F', count))
      {
        flash_read_test(cdc_puts);
        return;
      }
      if (memchr(buf, 'B', count))
      {
        // eject the drive first; the wait lets msc_disk.c's pending sector
        // map write (250ms after the last write) finish
        cdc_puts("rebooting into the USB bootloader (RPI-RP2)\r\n");
        for (int i = 0; i < 50; i++)
        {
          tud_task();
          sleep_ms(10);
        }
        reset_usb_boot(0, 0);
      }

      // Echo back
      // Note: Skip echo by commenting out write() and write_flush()
      // for throughput test e.g
      //    $ dd if=/dev/zero of=/dev/ttyACM0 count=10000
      tud_cdc_write(buf, count);
      tud_cdc_write_flush();
    }
  }
}

// Invoked when cdc when line state changed e.g connected/disconnected
void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts)
{
  (void) itf;
  (void) rts;

  // TODO set some indicator
  if ( dtr )
  {
    // Terminal connected
  }else
  {
    // Terminal disconnected
  }
}

// Invoked when CDC interface received data from host
void tud_cdc_rx_cb(uint8_t itf)
{
  (void) itf;
}

