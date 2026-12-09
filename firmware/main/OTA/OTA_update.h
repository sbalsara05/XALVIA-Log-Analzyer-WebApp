/*
 * OTA_update.h
 *
 *  Created on: 03-Mar-2025
 *      Author: root
 */

#ifndef MAIN_OTA_OTA_UPDATE_H_
#define MAIN_OTA_OTA_UPDATE_H_

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fnmatch.h>
#include "spiFlashModule/filesystemModule.h"
#include "STM32Communication/stm_uart_comm.h"
#include "esp_flash.h"
#include "esp_flash_spi_init.h"
#include "esp_partition.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "esp_system.h"
#include "sha1.h"

/* Shared with ble_ota.c, which writes the BLE-received STM32 image to this
 * same path so STM32_silent_update() below picks it up exactly like the
 * existing PC/Ymodem console path does. */
#define STM32_UPDATE_FILE  "/fatfs/STM32_Update.bin"
#define STM32_FACTORY_FILE "/fatfs/STM32_Factory.bin"

void STM32_update_fw(void );
void STM32_restore_fw(void);
uint8_t STM32_Verify_update(uint8_t );
void esp32_calculate_sha1();
void JumptoApp(void);
void eraseFlash(void);

/* ── Non-interactive STM32 update (used by the BLE OTA flow) ───────────────
 * Same underlying sequence as the button-driven flow in updateSoftware()
 * (lcdModule.c): verify STM32_Update.bin against what's on the STM32,
 * flash it only if different, re-verify, retry up to twice on failure, and
 * leave the STM32 in application mode. Blocks for several seconds on UART
 * round-trips — call from a normal task, never from the NimBLE host task. */
typedef enum {
    STM32_OTA_OK = 0,               /* flashed and verified successfully   */
    STM32_OTA_ALREADY_UP_TO_DATE,   /* STM32 already matches the staged bin */
    STM32_OTA_VERIFY_TIMEOUT,       /* STM32 didn't respond to verify       */
    STM32_OTA_FLASH_FAILED,         /* flashed but re-verify failed twice   */
} stm32_ota_result_t;

stm32_ota_result_t STM32_silent_update(void);

/* ── Update-check (BLE OTA CHECK opcode) ───────────────────────────────────
 * Compare what the device currently runs against a server binary described
 * by (size, sha1) -- both provided by the phone, which downloaded the binary
 * and hashed it. The device never needs to hold the new binary to answer. */
typedef enum {
    FW_CHECK_MATCH = 0,   /* device already runs this exact binary          */
    FW_CHECK_MISMATCH,    /* different content (or size out of range)       */
    FW_CHECK_TIMEOUT,     /* STM32 didn't answer the verify (F2) command    */
} fw_check_result_t;

/* STM32: enter bootloader mode, issue CMD_Application_Code_verify (0xF2)
 * with the server binary's size, read back the STM32's SHA-1 over that many
 * flash bytes, return to app mode, compare. Blocks for several seconds on
 * UART round-trips -- call from a normal task (the ble_ota writer task is
 * fine), never from the NimBLE host task. out_key receives the STM32's key
 * (zeros on timeout). */
fw_check_result_t STM32_check_key(uint32_t size, const uint8_t expected_sha1[20],
                                  uint8_t out_key[20]);

/* ESP32: SHA-1 over the first `size` bytes of the running app partition.
 * Valid comparison because the flashed partition content is byte-identical
 * to the served .bin for its full length. size > partition size reports
 * FW_CHECK_MISMATCH (update needed; the START path's own size guard still
 * applies). out_key receives the computed key. */
fw_check_result_t esp32_check_running_image(uint32_t size, const uint8_t expected_sha1[20],
                                            uint8_t out_key[20]);

/* Print a 20-byte SHA-1 as lowercase hex + newline to the CLI. */
void print_sha1_key(const uint8_t key[20]);

/* ── ESP32 self-update (streamed, no fatfs staging needed) ─────────────────
 * begin -> write_chunk (repeatedly, in the order bytes are received) -> finish.
 * finish validates the image and sets the new boot partition; the caller is
 * responsible for esp_restart() afterwards. abort discards everything, e.g.
 * after a hash mismatch or a disconnect mid-transfer. */
typedef enum {
    ESP32_OTA_OK = 0,
    ESP32_OTA_BEGIN_FAILED,
    ESP32_OTA_WRITE_FAILED,
    ESP32_OTA_END_FAILED,
    ESP32_OTA_SET_BOOT_FAILED,
} esp32_ota_result_t;

bool esp32_ota_begin_update(size_t total_size);
bool esp32_ota_write_chunk(const uint8_t *data, size_t len);
esp32_ota_result_t esp32_ota_finish_update(void);
void esp32_ota_abort_update(void);

/* Call once, early in boot, after basic sanity checks pass. Confirms the
 * currently-running OTA image is good so the bootloader's auto-rollback
 * (CONFIG_APP_ROLLBACK_ENABLE) won't revert to the previous firmware on the
 * next boot. No-op / harmless if rollback checking isn't compiled in. */
void esp32_ota_confirm_boot_ok(void);

#endif /* MAIN_OTA_OTA_UPDATE_H_ */
