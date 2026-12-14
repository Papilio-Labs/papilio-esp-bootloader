# Papilio ESP Bootloader v0.1.4

Adds read and write access to the FPGA flash data area over WiFi, so tools can
check and install the files cores keep there (such as the C64 core's 1541 drive
DOS ROMs).

## Changes

- `GET /fpga-flash-read?addr=&len=` streams bytes from the FPGA flash data area
  (0x200000 and up, up to 2 MB per request).
- `POST /fpga-flash-write?addr=` writes the request body there. The address must
  be 4 KB aligned and at or above 0x200000, so the bitstream area can't be
  touched. The rest of the last sector is preserved, and the written range is
  read back and compared by CRC32 before the reply.
- Both load the SPI bridge into FPGA SRAM first and reset the FPGA afterwards,
  so it boots its core from flash again (`reset=0` skips the reset).
- A loader running from an OTA slot (a test build installed with `/update`)
  now marks itself valid, so rollback can't leave it refusing every `/update`.
  No effect on the normal factory loader.
- Built with size optimization (`-Os`). With the new endpoints the debug-optimized
  image was 336 bytes larger than the 917,504-byte factory partition.
- Preserve the existing 4 MB factory/OTA partition layout and SPI bridge.

## Validation

- ESP-IDF 6.0.1 release build from a clean checkout of the tag, version v0.1.4,
  no WiFi credentials (placeholder SSID only). Image 837,536 bytes; the factory
  partition has 79,968 bytes free.
- Installed at `0x20000` over USB with esptool on a Papilio Retrocade (factory
  partition only, after a full flash backup). The boot log shows it running
  from `factory`.
- `/fpga-flash-read`: the C64 DOS ROM area (0x200000, 128 KB) matched an earlier
  dump byte for byte in 10 full reads. One other read, the first after
  installing, stopped after 5,449 bytes; it didn't happen again in 13 later
  reads, including 2 straight after a reboot. When a read fails partway, the server closes the
  connection without the final chunk, so clients see a transfer error.
- `/fpga-flash-write`: the 16 KB CBM DOS ROM written to 0x20C000 twice, each
  reply `verified`; a full read-back showed the rest of the area unchanged.
  Unaligned and below-0x200000 addresses were refused.
- Existing paths on the size-optimized build: `/fpga-update` installed the
  C64Nano v2.9.13-retrocade core, the DOS ROM area was unchanged afterwards, and
  after an FPGA cold boot from flash a `.d64` directory loaded and listed (HDMI
  checked). `/fpga-jtag-sram` loaded a C64 core that booted to BASIC (HDMI
  checked). `/update` installed FPGA-Companion into `ota_0` and it booted.
- Not tested: USB-serial uploads through Papilio Loader, injected flash errors,
  and interrupted uploads.

## Known issue

- After `/fpga-update`, `GET /fpga-flash-id` answers "SPI flash ID probe failed"
  until the loader restarts; `/fpga-flash-id-current` and the new data-flash
  endpoints still work. v0.1.3 does the same (checked on the same board), so
  this release doesn't change it.

## Installation

The versioned application binary is the resident **factory loader**, not a
normal user application. On an existing compatible 4 MB loader layout it
belongs at `0x20000`; do not upload it into a user OTA slot. Back up the factory
partition before updating it. Do not erase the whole ESP flash or rewrite the
partition table/OTA metadata merely to apply this patch.

The ZIP also contains the ESP second-stage bootloader, partition table, and
initial OTA metadata for provisioning workflows. These are not required for
an existing-board factory-loader-only update.

WiFi credentials are not included. Existing stored settings are preserved by
a factory-loader-only update.
