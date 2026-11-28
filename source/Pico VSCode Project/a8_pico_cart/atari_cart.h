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
 */

#ifndef __ATARI_CART_H__
#define __ATARI_CART_H__

#define ATARI_PHI2_PIN        22    // used on boot to check if we are plugged into an atari or usb

void atari_cart_power_on(void);	// first thing in main(): RD5 high (see atari_cart.c)
void atari_cart_usb_mode(void);		// not on an Atari after all: RD4/RD5 let go
void basic_rom_folder_init(void);	// on USB: /BASIC-ROM and its README, if missing
void atari_cart_main();

#endif