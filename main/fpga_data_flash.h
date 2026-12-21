/*
 * fpga_data_flash.h - read and write the data area of the FPGA's SPI flash
 * over HTTP.
 *
 * The FPGA bitstream lives at 0x000000-0x1FFFFF (written by /fpga-update).
 * Cores keep extra data above that, in the same chip, which /fpga-update
 * never touches: e.g. C64Nano reads its 1541 drive DOS ROMs from 0x200000
 * (Dolphin DOS 2 at 0x200000, CBM DOS at 0x20C000, SpeedDOS Plus at
 * 0x214000, JiffyDOS at 0x21C000). These endpoints give tools a way to back
 * that area up and to install such files:
 *
 *   GET  /fpga-flash-read?addr=0x200000&len=0x24000[&bridge=current][&reset=0]
 *        -> the raw bytes (application/octet-stream)
 *   POST /fpga-flash-write?addr=0x20C000[&bridge=current][&reset=0]   body = data
 *        -> erases the 4 KB sectors it covers (keeping any bytes after the
 *           data in the last sector), writes, reads back and compares CRC32
 *
 * Both refuse addresses below FPGA_DATA_FLASH_MIN, so they cannot damage the
 * bitstream. By default they load the embedded SPI bridge into FPGA SRAM
 * first and cold-boot the FPGA from flash afterwards (reset=0 leaves the
 * bridge running, e.g. to chain several requests with bridge=current).
 *
 * Kept in its own file and registered with one call so it can be left out
 * of a release without touching the rest of the loader.
 */
#ifndef LOADER_FPGA_DATA_FLASH_H
#define LOADER_FPGA_DATA_FLASH_H

#include "esp_http_server.h"

#define FPGA_DATA_FLASH_MIN  0x100000u   /* first byte above the bitstream area (bitstreams are capped at 1 MB) */
#define FPGA_DATA_FLASH_MAX_LEN 0x200000u /* largest single read or write */

/** Number of URI handlers fpga_data_flash_register() adds. */
#define FPGA_DATA_FLASH_URI_COUNT 3

/** Register GET /fpga-flash-read, POST /fpga-flash-write and its OPTIONS preflight. */
void fpga_data_flash_register(httpd_handle_t server);

#endif /* LOADER_FPGA_DATA_FLASH_H */
