/*
 * fpga_data_flash.c - see fpga_data_flash.h.
 */
#include <inttypes.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "spi_flash_mmap.h"   /* SPI_FLASH_SEC_SIZE */

#include "fpga_data_flash.h"
#include "fpga_bootloader.h"
#include "spi_flash_bridge.h"
#include "wifi_log.h"

static const char *TAG = "fpga_data_flash";

#define CHUNK 4096

static void cors(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Private-Network", "true");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "POST, GET, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type, Content-Length");
}

static esp_err_t send_err(httpd_req_t *req, httpd_err_code_t code, const char *msg)
{
    ESP_LOGE(TAG, "%s", msg);
    cors(req);
    return httpd_resp_send_err(req, code, msg);
}

/* Query parameter as a number (0x.. hex or decimal). Returns false if absent or malformed. */
static bool query_u32(httpd_req_t *req, const char *key, uint32_t *out)
{
    char query[128], val[24];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) return false;
    if (httpd_query_key_value(query, key, val, sizeof(val)) != ESP_OK) return false;
    char *end = NULL;
    unsigned long v = strtoul(val, &end, 0);
    if (end == val || *end != '\0') return false;
    *out = (uint32_t)v;
    return true;
}

static bool query_is(httpd_req_t *req, const char *key, const char *want)
{
    char query[128], val[24];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) return false;
    if (httpd_query_key_value(query, key, val, sizeof(val)) != ESP_OK) return false;
    return strcmp(val, want) == 0;
}

/* Make the flash reachable: load the embedded bridge into FPGA SRAM (unless
 * the caller says one is already running), then probe the chip. */
static esp_err_t prepare_bridge(httpd_req_t *req, uint32_t *flash_size)
{
    if (!query_is(req, "bridge", "current")) {
        ESP_LOGI(TAG, "Loading embedded SPI bridge to FPGA SRAM");
        if (fpga_bootloader_load_to_sram() != ESP_OK) {
            send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to load bridge to FPGA SRAM");
            return ESP_FAIL;
        }
        vTaskDelay(pdMS_TO_TICKS(1500));  /* same settle time as /fpga-update */
    }
    if (spi_flash_bridge_reinit() != ESP_OK) {
        send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "SPI flash not accessible through the bridge");
        return ESP_FAIL;
    }
    uint32_t id = 0;
    if (spi_flash_bridge_read_id(&id, flash_size) != ESP_OK || *flash_size == 0) {
        send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "SPI flash size unknown");
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void finish_bridge(httpd_req_t *req)
{
    if (query_is(req, "reset", "0")) {
        ESP_LOGI(TAG, "reset=0: leaving the bridge running");
        return;
    }
    spi_flash_bridge_fpga_reset();  /* cold boot the FPGA from flash */
}

/* Range must lie in the data area and inside the chip. */
static bool range_ok(uint32_t addr, uint32_t len, uint32_t flash_size)
{
    return addr >= FPGA_DATA_FLASH_MIN && len > 0 && len <= FPGA_DATA_FLASH_MAX_LEN &&
           addr < flash_size && len <= flash_size - addr;
}

static esp_err_t handle_read(httpd_req_t *req)
{
    uint32_t addr, len;
    if (!query_u32(req, "addr", &addr) || !query_u32(req, "len", &len)) {
        return send_err(req, HTTPD_400_BAD_REQUEST, "Need ?addr=<0x..>&len=<n>");
    }
    if (addr < FPGA_DATA_FLASH_MIN || len == 0 || len > FPGA_DATA_FLASH_MAX_LEN) {
        return send_err(req, HTTPD_400_BAD_REQUEST,
                        "addr must be >= 0x100000 (data area) and len 1..0x200000");
    }

    uint8_t *buf = malloc(CHUNK);
    if (!buf) return send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");

    uint32_t flash_size = 0;
    if (prepare_bridge(req, &flash_size) != ESP_OK) { free(buf); return ESP_FAIL; }
    if (!range_ok(addr, len, flash_size)) {
        free(buf);
        finish_bridge(req);
        return send_err(req, HTTPD_400_BAD_REQUEST, "Range outside the flash chip");
    }

    ESP_LOGI(TAG, "Read 0x%06" PRIx32 " +%" PRIu32, addr, len);
    cors(req);
    httpd_resp_set_type(req, "application/octet-stream");
    char hdr[16];
    snprintf(hdr, sizeof(hdr), "0x%06" PRIx32, addr);
    httpd_resp_set_hdr(req, "X-Flash-Addr", hdr);

    esp_err_t result = ESP_OK;
    spi_flash_bridge_lock();
    for (uint32_t done = 0; done < len; ) {
        uint32_t n = (len - done < CHUNK) ? (len - done) : CHUNK;
        if (spi_flash_bridge_read(addr + done, buf, n) != ESP_OK ||
            httpd_resp_send_chunk(req, (const char *)buf, n) != ESP_OK) {
            ESP_LOGE(TAG, "Read/send failed at 0x%06" PRIx32, addr + done);
            result = ESP_FAIL;
            break;
        }
        done += n;
    }
    spi_flash_bridge_unlock();
    if (result == ESP_OK) httpd_resp_send_chunk(req, NULL, 0);

    free(buf);
    finish_bridge(req);
    return result;
}

static esp_err_t handle_write(httpd_req_t *req)
{
    uint32_t addr;
    uint32_t len = (uint32_t)req->content_len;
    if (!query_u32(req, "addr", &addr)) {
        return send_err(req, HTTPD_400_BAD_REQUEST, "Need ?addr=<0x..>");
    }
    if (addr < FPGA_DATA_FLASH_MIN || addr % SPI_FLASH_SEC_SIZE != 0 ||
        len == 0 || len > FPGA_DATA_FLASH_MAX_LEN) {
        return send_err(req, HTTPD_400_BAD_REQUEST,
                        "addr must be 4 KB aligned and >= 0x100000; body 1..0x200000 bytes");
    }

    uint8_t *buf = malloc(CHUNK);
    uint8_t *tail = malloc(SPI_FLASH_SEC_SIZE);
    if (!buf || !tail) {
        free(buf); free(tail);
        return send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    }

    uint32_t flash_size = 0;
    if (prepare_bridge(req, &flash_size) != ESP_OK) { free(buf); free(tail); return ESP_FAIL; }
    if (!range_ok(addr, len, flash_size)) {
        free(buf); free(tail);
        finish_bridge(req);
        return send_err(req, HTTPD_400_BAD_REQUEST, "Range outside the flash chip");
    }

    /* The erase covers whole sectors. Keep what follows the data in the last one. */
    uint32_t end = addr + len;
    uint32_t tail_len = (SPI_FLASH_SEC_SIZE - (end % SPI_FLASH_SEC_SIZE)) % SPI_FLASH_SEC_SIZE;

    wifi_log_flash_begin();
    ESP_LOGI(TAG, "Write 0x%06" PRIx32 " +%" PRIu32 " (keeping %" PRIu32 " tail bytes)", addr, len, tail_len);

    const char *fail = NULL;
    uint32_t crc = 0, written = 0;
    int stalls = 0;

    spi_flash_bridge_lock();
    if (tail_len && spi_flash_bridge_read(end, tail, tail_len) != ESP_OK) fail = "Tail read failed";
    if (!fail && spi_flash_bridge_erase_region(addr, len) != ESP_OK) fail = "Erase failed";

    while (!fail && written < len) {
        uint32_t want = (len - written < CHUNK) ? (len - written) : CHUNK;
        int got = httpd_req_recv(req, (char *)buf, want);
        if (got == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++stalls >= 3) fail = "Upload stalled";
            continue;
        }
        stalls = 0;
        if (got <= 0) { fail = "Receive error"; break; }
        if (spi_flash_bridge_write(addr + written, buf, got) != ESP_OK) { fail = "Write failed"; break; }
        crc = esp_rom_crc32_le(crc, buf, got);
        written += got;
    }
    if (!fail && tail_len && spi_flash_bridge_write(end, tail, tail_len) != ESP_OK) fail = "Tail restore failed";

    /* Verify by reading everything back. */
    uint32_t crc_back = 0;
    for (uint32_t done = 0; !fail && done < len; ) {
        uint32_t n = (len - done < CHUNK) ? (len - done) : CHUNK;
        if (spi_flash_bridge_read(addr + done, buf, n) != ESP_OK) { fail = "Verify read failed"; break; }
        crc_back = esp_rom_crc32_le(crc_back, buf, n);
        done += n;
    }
    if (!fail && crc_back != crc) fail = "Verify failed: read-back CRC differs";
    spi_flash_bridge_unlock();
    wifi_log_flash_end();

    free(buf); free(tail);
    finish_bridge(req);
    if (fail) return send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, fail);

    char msg[128];
    snprintf(msg, sizeof(msg), "Wrote %" PRIu32 " bytes at 0x%06" PRIx32 ", crc32=0x%08" PRIx32 ", verified.\n",
             len, addr, crc);
    ESP_LOGI(TAG, "%s", msg);
    cors(req);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t handle_preflight(httpd_req_t *req)
{
    cors(req);
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

void fpga_data_flash_register(httpd_handle_t server)
{
    static const httpd_uri_t read_uri = {
        .uri = "/fpga-flash-read", .method = HTTP_GET, .handler = handle_read,
    };
    static const httpd_uri_t write_uri = {
        .uri = "/fpga-flash-write", .method = HTTP_POST, .handler = handle_write,
    };
    static const httpd_uri_t write_options_uri = {
        .uri = "/fpga-flash-write", .method = HTTP_OPTIONS, .handler = handle_preflight,
    };
    httpd_register_uri_handler(server, &read_uri);
    httpd_register_uri_handler(server, &write_uri);
    httpd_register_uri_handler(server, &write_options_uri);
}
