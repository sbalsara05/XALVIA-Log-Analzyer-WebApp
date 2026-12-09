/*
 * ble_logxfer.h
 *
 * BLE test-log transfer (device -> phone, download only).
 *
 * This is a second GATT service that lives in the SAME NimBLE session as the
 * firmware-OTA service (ble_ota.c owns the NimBLE lifecycle and merges this
 * service into its GATT table), so it is reachable from the existing
 * Firmware Update > Update Via Bluetooth screen. No separate screen/menu.
 *
 * Service   UUID : 0xFFC0
 * Control   UUID : 0xFFC1  (WRITE / WRITE NO RESPONSE)
 *   LIST  (0x01): [0]=0x01
 *   GET   (0x02): [0]=0x02 [1..4]=start offset (LE) [5..]=file name (ASCII)
 *   ACK   (0x03): [0]=0x03 [1..4]=offset (LE): all bytes below it received
 *   ABORT (0x04): [0]=0x04
 *   SKIPPED (0x05): [0]=0x05 [1..2]=number of listed files the phone already
 *                 has and will not request (sent once, before the first GET)
 *   SAVED (0x06): [0]=0x06 -- the phone verified and saved the current file
 * Data      UUID : 0xFFC2  (NOTIFY) -- first byte is the record type:
 *   0x01 ENTRY     : [1..4]=file size (LE) [5..]=file name
 *   0x02 LIST_END  : [1..2]=number of entries (LE)
 *   0x12 FILE_START: [1..4]=total file size  [5..8]=start offset
 *   0x10 DATA      : [1..4]=offset (LE)      [5..]=file bytes
 *   0x11 FILE_END  : [1..4]=total file size  [5..8]=CRC-32 of the whole file
 *                    (standard CRC-32, same as java.util.zip.CRC32)
 *   0x7F ERROR     : [1]=error code (see LOGX_ERR_*)
 *
 * Only these files in /fatfs/log/ are served: test results
 * <id>_<testid>.txt and <id>_<yyyymmdd>_<hhmmss>_<testid>.txt (all-digit
 * fields), plus the per-device result-track file <id>_logtrack.txt. Anything
 * else (device log, temp log, payload.csv, images) is refused.
 *
 * Flow control: the device keeps at most LOGX_WINDOW bytes in flight beyond
 * the last ACK offset; the phone ACKs every ~4 KB. A transfer can resume
 * after a disconnect by sending GET again with the offset it already has.
 */

#ifndef MAIN_BLE_BLE_LOGXFER_H_
#define MAIN_BLE_BLE_LOGXFER_H_

#include <stdint.h>
#include <stdbool.h>

/* Forward declaration only: keeps NimBLE headers out of every file that just
 * wants the status accessors (e.g. lcdModule.c). */
struct ble_gatt_svc_def;

#define LOGX_OP_LIST   0x01
#define LOGX_OP_GET    0x02
#define LOGX_OP_ACK    0x03
#define LOGX_OP_ABORT  0x04
#define LOGX_OP_SKIPPED 0x05
#define LOGX_OP_SAVED   0x06

#define LOGX_REC_ENTRY       0x01
#define LOGX_REC_LIST_END    0x02
#define LOGX_REC_DATA        0x10
#define LOGX_REC_FILE_END    0x11
#define LOGX_REC_FILE_START  0x12
#define LOGX_REC_ERROR       0x7F

#define LOGX_ERR_BAD_REQUEST 1
#define LOGX_ERR_NOT_FOUND   2
#define LOGX_ERR_IO          3
#define LOGX_ERR_BUSY        4
#define LOGX_ERR_TIMEOUT     5

#define LOGX_WINDOW          8192   /* max un-ACKed bytes in flight */

/** The service definition, to be copied into the GATT table by ble_ota.c. */
const struct ble_gatt_svc_def *ble_logxfer_service(void);

/** Create the worker task/queue. Call once at startup (from ble_ota_init). */
void ble_logxfer_init(void);

/** Hooks called by ble_ota.c's NimBLE callbacks. */
void ble_logxfer_on_sync(void);
void ble_logxfer_on_connect(uint16_t conn_handle);
void ble_logxfer_on_disconnect(void);

/** Stop whatever is being sent (safe to call any time, any task). */
void ble_logxfer_abort(void);

/** True while a LIST/GET is actually executing on the worker task. */
bool ble_logxfer_is_busy(void);

/** True while a transfer is running or ended less than ~1.5 s ago -- used by
 *  the screen so it doesn't flicker between consecutive files. */
bool ble_logxfer_is_active(void);

/** Progress (0-100) of the file currently/last being sent. */
uint8_t ble_logxfer_get_percent(void);

/** Session progress for the screen: total files listed, 1-based index of the
 *  file being sent, and files the phone confirmed (saved or already had). */
void ble_logxfer_get_stats(uint16_t *total, uint16_t *current, uint16_t *done);

/** Increments whenever bytes move -- lets the UI's stall timer see progress. */
uint32_t ble_logxfer_activity(void);

#endif /* MAIN_BLE_BLE_LOGXFER_H_ */
