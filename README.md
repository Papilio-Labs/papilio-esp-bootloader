# papilio-esp-bootloader
Papilio ESP Bootloader — always-resident factory-partition firmware providing universal OTA, JTAG, and USB-serial programming for Papilio ESP32-S3 boards.

ESP-IDF log output and UDP log forwarding are paused during active flash transfers; serial transfer progress and completion/error responses remain available.

Persistent FPGA uploads erase complete 4 KB sectors, including the final
partial sector of a bitstream. USB and HTTP uploads stop on erase/write errors
instead of acknowledging failed operations. Completion acknowledgements do
not provide full-image readback verification.

`GET /fpga-flash-read` and `POST /fpga-flash-write` give access to the FPGA
flash data area (0x100000 and up), where cores keep extra files such as the
C64 core's 1541 drive ROMs. Writes must be 4 KB aligned, never touch the
bitstream area below 0x100000 (a bitstream update erases only the bitstream's own length, at most 1 MB), and are verified by a CRC32 read-back.
