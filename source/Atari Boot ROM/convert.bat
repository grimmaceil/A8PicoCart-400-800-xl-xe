xxd -i A8PicoCart.rom > rom.h
REM A8PicoCart-400-800: make the array "const unsigned char A8PicoCart_rom[]"
REM (it stays in flash; the firmware copies it to RAM at start-up)
notepad rom.h