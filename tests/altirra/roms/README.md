# Atari OS ROMs for the Altirra tests

This folder is empty on purpose. Atari's OS ROMs are copyrighted, so this
repository doesn't include them. Put your own copies here (for example
dumped from your own machines). Git ignores everything in this folder except
this README.

`tests/altirra/run_all.py` uses this folder unless `--osdir` names another.
It finds the ROMs by CRC32, whatever the file names:

| ROM | Size | CRC32 |
|---|---|---|
| 400/800 OS rev. A NTSC | 10240 | `C1B3BB02` |
| 400/800 OS rev. A PAL | 10240 | `72B3FED4` |
| 400/800 OS rev. B NTSC | 10240 | `0E86D61D` |
| 400/800 OS rev. B PAL | 10240 | `0C913DFC` |
| XL/XE OS rev. 2 | 16384 | `1F9CD270` |
| XL/XE OS rev. 3 | 16384 | `29F133F7` |

Any that are missing are skipped. Note that some OS-B files in
circulation are patched (Xformer's, CRC `3E28A1FE`); they aren't the
genuine ROM and are ignored.

The cartridge firmware itself needs no Atari ROM. In 400/800 ATR mode it
uses the OS already in the machine. The XL/XE ATR path uses the Altirra OS
compiled into the firmware (`osrom.h`, by Avery Lee, used with permission),
or `UNO_OS.ROM` if you copy one to the cartridge's drive.
