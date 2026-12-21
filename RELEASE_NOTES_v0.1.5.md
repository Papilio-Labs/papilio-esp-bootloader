# Papilio ESP Bootloader v0.1.5

A core update no longer wipes the first 2 MB of the FPGA flash, so system ROMs
can live from 0x100000 up (the upstream MiSTle-Dev layout: Atari ST TOS at
0x100000, C64 1541 DOS at 0x200000, Amiga Kickstart at 0x400000 and above).

## Changes

- `/fpga-update` erases only the length of the bitstream being written (rounded
  up to a 4 KB sector) instead of 0x000000-0x1FFFFF. The largest accepted
  bitstream is now 1 MB (the Tang Nano 20K bitstreams are about 907 KB).
- `/fpga-flash-read` and `/fpga-flash-write` now work from 0x100000 (was
  0x200000). Writes still must be 4 KB aligned and are verified by CRC32.
- README and endpoint help text updated.

## Validation

- ESP-IDF 6.0.1 build from the tag.
- Installed into `ota_0` on a Papilio Retrocade (flash 8 MB) with `/update`:
  - a 4 KB pattern written at 0x100000 was accepted; a write at 0xFF000 was refused;
  - a 907,418-byte NanoMig bitstream written with `/fpga-update` left 0x100000,
    0x1FF000, 0x200000, 0x20C000 and 0x400000 byte-identical (hashes compared
    before and after), and the core booted from flash;
  - the board was restored to FPGA-Companion with `/update` afterwards.
- Not tested: running it as the factory loader (partition `factory`), USB-serial
  uploads through Papilio Loader.

## Compatibility

A bitstream larger than 1 MB is now refused. Cores for the larger Tang boards
should check this before updating a board with this loader.

## Installation

As for v0.1.4: the versioned application binary is the resident factory loader
and belongs at `0x20000` on an existing compatible 4 MB loader layout. Back up
the factory partition first and do not erase the whole ESP flash.
