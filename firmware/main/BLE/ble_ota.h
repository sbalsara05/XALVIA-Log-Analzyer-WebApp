/*
 * ble_ota.h
 *
 * NimBLE peripheral -- firmware-OTA GATT service.
 *
 * Separate peripheral identity from ble_time_sync.c (same "RICOVR Xaliva"
 * name, own NimBLE host lifecycle) -- the two are never shown on screen at
 * the same time, so only one is ever brought up at once. See ble_ota.c for
 * why that's a deliberate simplification rather than a shared BLE core.
 *
 * Service   UUID : 0xFFB0
 * Control   UUID : 0xFFB1  (WRITE / WRITE NO RESPONSE)
 *   START opcode (0x01): [0]=0x01 [1]=target(1=STM32,2=ESP32)
 *                        [2..5]=total size, little-endian
 *                        [6..25]=SHA-1 of the whole image (20 bytes)
 *   ABORT opcode (0x02): [0]=0x02
 *   CHECK opcode (0x03): same layout as START -- [1]=target [2..5]=size of
 *                        the server binary [6..25]=its SHA-1. The device
 *                        determines the hash of what it currently runs
 *                        (STM32: F2/verify command, ESP32: SHA-1 of the
 *                        running partition's first `size` bytes), compares,
 *                        and answers with a single status notification:
 *                        UP_TO_DATE (skip this target) or UPDATE_NEEDED
 *                        (phone should follow with START for this target).
 * Data      UUID : 0xFFB2  (WRITE / WRITE NO RESPONSE)
 *   [0..3]=offset, little-endian   [4..]=chunk bytes
 * Status    UUID : 0xFFB3  (NOTIFY)
 *   [0]=phase [1]=target [2]=percent [3]=error [4..7]=resend-from-offset
 *
 * Flow: phone sends STM32 image first (STM32_silent_update() runs while
 * still connected, no reboot involved), then sends the ESP32 image; once
 * that's verified and committed the ESP32 sends a final SUCCESS status
 * notification and reboots -- the whole thing happens over one continuous
 * BLE connection.
 */

#ifndef MAIN_BLE_BLE_OTA_H_
#define MAIN_BLE_BLE_OTA_H_

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    BLE_OTA_PHASE_IDLE = 0,
    BLE_OTA_PHASE_RECEIVING,
    BLE_OTA_PHASE_VERIFYING,
    BLE_OTA_PHASE_FLASHING,     /* STM32 leg only -- the actual UART flash step */
    BLE_OTA_PHASE_SUCCESS,
    BLE_OTA_PHASE_ERROR,
    /* Update-check handshake (CHECK opcode). Appended after the original
     * values so the on-air phase byte stays backward compatible. */
    BLE_OTA_PHASE_CHECKING      = 6,  /* device is determining/comparing hashes */
    BLE_OTA_PHASE_UP_TO_DATE    = 7,  /* hashes match -- phone must skip this target */
    BLE_OTA_PHASE_UPDATE_NEEDED = 8,  /* hashes differ -- phone should send START */
} ble_ota_phase_t;

typedef enum {
    BLE_OTA_TARGET_NONE  = 0,
    BLE_OTA_TARGET_STM32 = 1,
    BLE_OTA_TARGET_ESP32 = 2,
} ble_ota_target_t;

typedef enum {
    BLE_OTA_ERR_NONE = 0,
    BLE_OTA_ERR_HASH_MISMATCH,
    BLE_OTA_ERR_BAD_REQUEST,
    BLE_OTA_ERR_WRITE_FAILED,
    BLE_OTA_ERR_STM32_VERIFY_TIMEOUT,
    BLE_OTA_ERR_STM32_FLASH_FAILED,
    BLE_OTA_ERR_ESP32_OTA_FAILED,
} ble_ota_error_t;

/** Call once from system_init(), before any task that needs BLE OTA. */
void ble_ota_init(void);

/** What this BLE session exposes. The device exposes exactly one function per
 *  screen so the phone's single CONNECT button can pick the right action from
 *  the services it finds. */
typedef enum {
    BLE_OTA_MODE_UPDATE = 0,  /* firmware-OTA service 0xFFB0 (Firmware Update screen) */
    BLE_OTA_MODE_LOGS   = 1,  /* test-log transfer service 0xFFC0 (File Vault > Transfer) */
} ble_ota_mode_t;

/** Start advertising as "RICOVR Xaliva" with the OTA service. Call when the
 *  BLE OTA screen becomes visible. */
void ble_ota_start_adv(void);

/** Same, but choose which service the session exposes (see ble_ota_mode_t). */
void ble_ota_start_adv_mode(ble_ota_mode_t mode);

/** Stop advertising and fully shut down the NimBLE stack, freeing heap for
 *  the rest of the UI. Call on every return path of the BLE OTA screen. */
void ble_ota_stop_adv(void);

bool ble_ota_is_connected(void);

/** Current progress, polled by the UI task once per screen refresh. */
ble_ota_phase_t  ble_ota_get_phase(void);
ble_ota_target_t ble_ota_get_target(void);
uint8_t          ble_ota_get_percent(void);
ble_ota_error_t  ble_ota_get_error(void);

/** Reset internal state back to idle and discard any in-progress transfer
 *  (partial file / partial OTA write). Call when leaving the screen, e.g.
 *  on cancel or timeout. Safe to call even if nothing was in progress. */
void ble_ota_abort(void);

#endif /* MAIN_BLE_BLE_OTA_H_ */
