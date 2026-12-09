/*
 * ble_ota.c
 *
 * NimBLE peripheral -- firmware-OTA GATT service.
 *
 * This deliberately clones ble_time_sync.c's lazy-init/full-deinit NimBLE
 * lifecycle pattern instead of sharing one BLE core with it: the two
 * screens (Time & Date > Update Via Bluetooth, and Firmware Update > Update
 * Via Bluetooth) are mutually exclusive in the UI, so only one of these
 * ever calls nimble_port_init() at a time. That keeps this file
 * self-contained and avoids touching the already-debugged time-sync BLE
 * code at all.
 *
 * The actual flash/file I/O for each received chunk happens on a small
 * dedicated task (ble_ota_task), never inside a NimBLE host callback --
 * esp_ota_write() and fwrite() can block for tens of milliseconds on a
 * flash-sector erase, which is too long to spend inside the BLE host task.
 */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_system.h"

/* NimBLE */
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "esp_rom_sys.h"

/* Project headers */
#include "ble_ota.h"
#include "ble_logxfer.h"
#include "OTA/OTA_update.h"
#include "OTA/sha1.h"
#include "NvsHandle/nvs_handle.h"

static const char *TAG = "BLE_OTA";

/* ── UUIDs ────────────────────────────────────────────────────────────────── */
#define BLE_SVC_OTA_UUID16          0xFFB0
#define BLE_CHR_OTA_CONTROL_UUID16  0xFFB1
#define BLE_CHR_OTA_DATA_UUID16     0xFFB2
#define BLE_CHR_OTA_STATUS_UUID16   0xFFB3

#define BLE_OTA_MAX_CHUNK   252   /* payload bytes per data write, excluding the 4-byte offset prefix */
#define BLE_OTA_QUEUE_DEPTH 32    /* was 4 -- too shallow: a single flash-sector-erase stall in the
                                   * writer task (tens of ms, completely normal for STM32_UPDATE_FILE
                                   * fwrite()s / esp32_ota_write_chunk()s) let the queue fill and start
                                   * silently dropping chunks while the phone kept sending on a fixed
                                   * timer, which then permanently wedged the transfer (see the Android
                                   * side's OTA_WINDOW_BYTES/handleGapRewind for the other half of the
                                   * fix -- real backpressure + gap recovery instead of relying on the
                                   * queue alone). ~32*296B =~ 9.5KB, trivial next to typical S3 free heap. */

/* ── Wire protocol ────────────────────────────────────────────────────────── */
#define OTA_OP_START 0x01
#define OTA_OP_ABORT 0x02
#define OTA_OP_CHECK 0x03
#define OTA_START_LEN 26   /* 1 opcode + 1 target + 4 size + 20 sha1 */
#define OTA_CHECK_LEN 26   /* identical layout to START, size/sha1 describe the server binary */

/* ── State ────────────────────────────────────────────────────────────────── */
static bool              s_ble_initialised = false;
static bool              s_adv_requested   = false;
static bool              s_connected       = false;
static SemaphoreHandle_t s_host_stopped    = NULL;
static uint16_t          s_conn_handle     = 0;
static uint16_t          s_status_val_handle = 0;

static volatile ble_ota_phase_t  s_phase   = BLE_OTA_PHASE_IDLE;
static volatile ble_ota_target_t s_target  = BLE_OTA_TARGET_NONE;
static volatile uint8_t          s_percent = 0;
static volatile ble_ota_error_t  s_error   = BLE_OTA_ERR_NONE;

static uint32_t  s_total_size      = 0;
static uint32_t  s_received        = 0;
static uint32_t  s_expected_offset = 0;
static uint32_t   s_last_resend_notified    = 0xFFFFFFFFu; /* sentinel: "none sent yet" */
static TickType_t s_last_resend_notify_tick = 0;
static uint8_t   s_expected_sha1[20];
static SHA1_CTX  s_sha_ctx;
static FILE     *s_stm32_fp = NULL;
static char      s_stm32_fwrite_buf[4096]; /* fwrite() buffer -- see fopen() below */

static QueueHandle_t s_evt_queue = NULL;
static TaskHandle_t  s_ota_task_handle = NULL;

typedef enum {
    EVT_START,
    EVT_ABORT,
    EVT_DATA,
    EVT_CHECK,   /* update-check handshake: uses the same fields as START */
} ble_ota_evt_type_t;

typedef struct {
    ble_ota_evt_type_t type;
    /* START */
    uint8_t  target;
    uint32_t total_size;
    uint8_t  sha1[20];
    /* DATA */
    uint32_t offset;
    uint16_t data_len;
    uint8_t  data[BLE_OTA_MAX_CHUNK];
} ble_ota_evt_t;

/* ── Forward declarations ─────────────────────────────────────────────────── */
static void ble_ota_on_sync(void);
static void ble_ota_on_reset(int reason);
static void ble_ota_gatt_reg_cb(struct ble_gatt_register_ctxt *ctxt, void *arg);
static int  ble_ota_control_write_cb(uint16_t conn_handle, uint16_t attr_handle,
                                      struct ble_gatt_access_ctxt *ctxt, void *arg);
static int  ble_ota_data_write_cb(uint16_t conn_handle, uint16_t attr_handle,
                                   struct ble_gatt_access_ctxt *ctxt, void *arg);
static int  ble_ota_status_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                      struct ble_gatt_access_ctxt *ctxt, void *arg);
static void ble_ota_host_task(void *param);
static void do_advertise(void);
static void ble_ota_task(void *arg);
static void ble_ota_send_status(uint32_t resend_offset);
static void ble_ota_cleanup_session(void);

/* ── GATT service table ───────────────────────────────────────────────────── */
static const ble_uuid16_t s_svc_uuid     = BLE_UUID16_INIT(BLE_SVC_OTA_UUID16);
static const ble_uuid16_t s_chr_control_uuid = BLE_UUID16_INIT(BLE_CHR_OTA_CONTROL_UUID16);
static const ble_uuid16_t s_chr_data_uuid    = BLE_UUID16_INIT(BLE_CHR_OTA_DATA_UUID16);
static const ble_uuid16_t s_chr_status_uuid  = BLE_UUID16_INIT(BLE_CHR_OTA_STATUS_UUID16);

static const struct ble_gatt_chr_def s_ota_chars[] = {
    {
        .uuid      = &s_chr_control_uuid.u,
        .access_cb = ble_ota_control_write_cb,
        .flags     = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
    },
    {
        .uuid      = &s_chr_data_uuid.u,
        .access_cb = ble_ota_data_write_cb,
        .flags     = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
    },
    {
        .uuid      = &s_chr_status_uuid.u,
        .access_cb = ble_ota_status_access_cb,
        .flags     = BLE_GATT_CHR_F_NOTIFY,
    },
    { 0 }   /* sentinel */
};

/* Filled in by ble_do_init() for the current mode: [0]=OTA service (update
 * mode) or the test-log transfer service from ble_logxfer.c (logs mode),
 * [1]=sentinel. Not a constant initializer because the log service's
 * definition lives in another translation unit. */
static struct ble_gatt_svc_def s_gatt_svcs[2];
static ble_ota_mode_t          s_mode = BLE_OTA_MODE_UPDATE;

/* ── Status notification ─────────────────────────────────────────────────── */
static void ble_ota_send_status(uint32_t resend_offset)
{
    if (!s_connected || s_status_val_handle == 0)
        return;

    uint8_t buf[8];
    buf[0] = (uint8_t)s_phase;
    buf[1] = (uint8_t)s_target;
    buf[2] = s_percent;
    buf[3] = (uint8_t)s_error;
    buf[4] = (uint8_t)(resend_offset & 0xFF);
    buf[5] = (uint8_t)((resend_offset >> 8) & 0xFF);
    buf[6] = (uint8_t)((resend_offset >> 16) & 0xFF);
    buf[7] = (uint8_t)((resend_offset >> 24) & 0xFF);

    struct os_mbuf *om = ble_hs_mbuf_from_flat(buf, sizeof(buf));
    if (om == NULL)
        return;

    int rc = ble_gatts_notify_custom(s_conn_handle, s_status_val_handle, om);
    if (rc != 0)
        printf("BLE_OTA: status notify failed: %d\n", rc);
}

/* ── Session cleanup (writer task context only) ──────────────────────────── */
static void ble_ota_cleanup_session(void)
{
    if (s_target == BLE_OTA_TARGET_ESP32)
    {
        esp32_ota_abort_update();
    }
    if (s_stm32_fp != NULL)
    {
        fclose(s_stm32_fp);
        s_stm32_fp = NULL;
        remove(STM32_UPDATE_FILE);
    }
    s_target          = BLE_OTA_TARGET_NONE;
    s_total_size      = 0;
    s_received        = 0;
    s_expected_offset = 0;
    s_last_resend_notified    = 0xFFFFFFFFu;
    s_last_resend_notify_tick = 0;
}

/* ── Writer task: does the actual flash/file I/O ─────────────────────────── */
static void ble_ota_finish_receiving(void)
{
    s_phase = BLE_OTA_PHASE_VERIFYING;
    ble_ota_send_status(0);

    uint8_t computed[20];
    SHA1_Final(&s_sha_ctx, computed);

    if (memcmp(computed, s_expected_sha1, 20) != 0)
    {
        ESP_LOGE(TAG, "hash mismatch for target %d", s_target);
        ble_ota_target_t failed_target = s_target;
        ble_ota_cleanup_session();
        s_target  = failed_target;   /* keep for the status notify, then clear */
        s_phase   = BLE_OTA_PHASE_ERROR;
        s_error   = BLE_OTA_ERR_HASH_MISMATCH;
        ble_ota_send_status(0);
        s_target  = BLE_OTA_TARGET_NONE;
        return;
    }

    if (s_target == BLE_OTA_TARGET_ESP32)
    {
        esp32_ota_result_t r = esp32_ota_finish_update();
        if (r != ESP32_OTA_OK)
        {
            s_phase  = BLE_OTA_PHASE_ERROR;
            s_error  = BLE_OTA_ERR_ESP32_OTA_FAILED;
            ble_ota_send_status(0);
            s_target = BLE_OTA_TARGET_NONE;
            return;
        }

        /* Remember this update came over BLE; the next boot logs it (event 0x0A). */
        nvs_set_fw_ble(NVS_FW_BLE_ESP32);

        s_phase   = BLE_OTA_PHASE_SUCCESS;
        s_percent = 100;
        ble_ota_send_status(0);

        /* Give the notify + LCD a moment to actually be seen before the
         * reboot drops the connection and blanks the screen. */
        vTaskDelay(pdMS_TO_TICKS(1500));
        esp_restart();
        /* unreachable */
    }
    else /* STM32 */
    {
        fclose(s_stm32_fp);
        s_stm32_fp = NULL;

        s_phase   = BLE_OTA_PHASE_FLASHING;
        s_percent = 0;
        ble_ota_send_status(0);

        stm32_ota_result_t r = STM32_silent_update();
        if (r == STM32_OTA_OK || r == STM32_OTA_ALREADY_UP_TO_DATE)
        {
            if (r == STM32_OTA_OK)
                nvs_set_fw_ble(NVS_FW_BLE_STM32);   /* logged (0x0A) at next boot */
            s_phase   = BLE_OTA_PHASE_SUCCESS;
            s_percent = 100;
            ble_ota_send_status(0);
        }
        else
        {
            s_phase = BLE_OTA_PHASE_ERROR;
            s_error = (r == STM32_OTA_VERIFY_TIMEOUT) ? BLE_OTA_ERR_STM32_VERIFY_TIMEOUT
                                                       : BLE_OTA_ERR_STM32_FLASH_FAILED;
            ble_ota_send_status(0);
        }
        s_target = BLE_OTA_TARGET_NONE;
    }
}

static void ble_ota_handle_start(ble_ota_evt_t *evt)
{
    if (evt->target != BLE_OTA_TARGET_STM32 && evt->target != BLE_OTA_TARGET_ESP32)
    {
        s_error = BLE_OTA_ERR_BAD_REQUEST;
        s_phase = BLE_OTA_PHASE_ERROR;
        ble_ota_send_status(0);
        return;
    }

    /* Discard any previous half-finished session before starting fresh. */
    ble_ota_cleanup_session();

    s_target          = (ble_ota_target_t)evt->target;
    s_total_size      = evt->total_size;
    s_received        = 0;
    s_expected_offset = 0;
    memcpy(s_expected_sha1, evt->sha1, 20);
    SHA1_Init(&s_sha_ctx);

    bool ok;
    if (s_target == BLE_OTA_TARGET_ESP32)
    {
        ok = esp32_ota_begin_update(s_total_size);
    }
    else
    {
        s_stm32_fp = fopen(STM32_UPDATE_FILE, "wb");
        ok = (s_stm32_fp != NULL);
        if (ok)
        {
            /* Default stdio buffering is small relative to the 249-byte
             * chunks arriving every ~20ms from the phone; each fwrite()
             * that crosses a buffer boundary hits the FAT layer directly,
             * and that latency is exactly what was starving the writer
             * task and triggering the constant gap/resend churn seen in
             * testing. A bigger buffer means far fewer actual FS writes
             * per transfer. */
            setvbuf(s_stm32_fp, s_stm32_fwrite_buf, _IOFBF, sizeof(s_stm32_fwrite_buf));
        }
    }

    if (!ok)
    {
        ESP_LOGE(TAG, "failed to start session for target %d", s_target);
        ble_ota_target_t failed_target = s_target;
        s_target = BLE_OTA_TARGET_NONE;
        s_phase  = BLE_OTA_PHASE_ERROR;
        s_error  = BLE_OTA_ERR_WRITE_FAILED;
        s_target = failed_target;
        ble_ota_send_status(0);
        s_target = BLE_OTA_TARGET_NONE;
        return;
    }

    s_phase   = BLE_OTA_PHASE_RECEIVING;
    s_percent = 0;
    s_error   = BLE_OTA_ERR_NONE;
    ble_ota_send_status(0);
}

/* Update-check handshake (CHECK opcode). Runs on the writer task -- the
 * STM32 branch blocks for several seconds on bootloader-mode UART
 * round-trips, exactly like STM32_silent_update() already does from here.
 * Answers with exactly one status notification: UP_TO_DATE, UPDATE_NEEDED,
 * or ERROR (STM32 not responding). Prints all four hash keys (device +
 * server, per target) to the CLI as they become known. */
static void ble_ota_handle_check(ble_ota_evt_t *evt)
{
    if (evt->target != BLE_OTA_TARGET_STM32 && evt->target != BLE_OTA_TARGET_ESP32)
    {
        s_error = BLE_OTA_ERR_BAD_REQUEST;
        s_phase = BLE_OTA_PHASE_ERROR;
        ble_ota_send_status(0);
        return;
    }

    const char *name = (evt->target == BLE_OTA_TARGET_STM32) ? "Core" : "UI  ";

    s_target  = (ble_ota_target_t)evt->target;
    s_phase   = BLE_OTA_PHASE_CHECKING;
    s_percent = 0;
    s_error   = BLE_OTA_ERR_NONE;
    ble_ota_send_status(0);

    printf("FW_CHECK: %s (server) = ", name);
    print_sha1_key(evt->sha1);

    uint8_t device_key[20] = {0};
    fw_check_result_t r;

    if (evt->target == BLE_OTA_TARGET_STM32)
        r = STM32_check_key(evt->total_size, evt->sha1, device_key);
    else
        r = esp32_check_running_image(evt->total_size, evt->sha1, device_key);

    if (r == FW_CHECK_TIMEOUT)
    {
        printf("FW_CHECK: %s (device) = <no response>\n", name);
        s_phase = BLE_OTA_PHASE_ERROR;
        s_error = BLE_OTA_ERR_STM32_VERIFY_TIMEOUT;
        ble_ota_send_status(0);
        s_target = BLE_OTA_TARGET_NONE;
        return;
    }

    printf("FW_CHECK: %s (device) = ", name);
    print_sha1_key(device_key);

    if (r == FW_CHECK_MATCH)
    {
        printf("FW_CHECK: %s firmware up to date, skipping update\n",
               (evt->target == BLE_OTA_TARGET_STM32) ? "Core" : "UI");
        s_phase = BLE_OTA_PHASE_UP_TO_DATE;
    }
    else
    {
        printf("FW_CHECK: %s firmware mismatch, update needed\n",
               (evt->target == BLE_OTA_TARGET_STM32) ? "Core" : "UI");
        s_phase = BLE_OTA_PHASE_UPDATE_NEEDED;
    }
    /* Keep s_target set -- the UI polls it to label the result screen.
     * A following START (or the screen's exit path calling ble_ota_abort())
     * resets it. */
    ble_ota_send_status(0);
}

static void ble_ota_handle_data(ble_ota_evt_t *evt)
{
    if (s_phase != BLE_OTA_PHASE_RECEIVING || s_target == BLE_OTA_TARGET_NONE)
        return;   /* stale chunk from a session that's already ended -- ignore */

    if (evt->offset != s_expected_offset)
    {
        /* Gap: tell the phone where to resume from rather than silently
         * accepting an image with a hole in it. Deliberately NOT logged
         * per-chunk: gaps are normal, by-design flow-control recovery on a
         * pipelined BLE transfer (one dropped chunk manifests as a burst of
         * N of these), and the per-chunk printf flooded the CLI. The
         * debounced resend notification below is the actual recovery
         * mechanism and stays fully intact. */

        /* Once behind, every stale/out-of-order chunk still sitting in the
         * queue hits this same branch and used to fire its own GATT notify
         * -- a burst of identical "resume from X" notifications that both
         * floods the link and steals NimBLE host task time from actually
         * catching up.
         *
         * IMPORTANT: this must be a *time-based* debounce, not a permanent
         * per-offset latch. An earlier version only notified once per
         * distinct s_expected_offset value ever -- but if the phone's
         * resend of that exact offset also gets dropped (queue still
         * congested), s_expected_offset never changes, so that version
         * would never notify again and the session would deadlock forever:
         * the phone sits waiting for a percent-confirmation that can now
         * never come, and we've gone permanently silent. Confirmed via
         * testing -- the stall reproduced at the *identical* byte offset
         * across separate runs, which is a signature of a deterministic
         * protocol bug, not timing-dependent flakiness. Re-notifying every
         * ~300ms still collapses a burst of dozens of stale queued chunks
         * down to a handful of notifies, while guaranteeing the phone gets
         * reminded periodically for as long as we're actually stuck. */
        TickType_t now_tick = xTaskGetTickCount();
        if (s_expected_offset != s_last_resend_notified ||
            (now_tick - s_last_resend_notify_tick) >= pdMS_TO_TICKS(300))
        {
            s_last_resend_notified    = s_expected_offset;
            s_last_resend_notify_tick = now_tick;
            ble_ota_send_status(s_expected_offset);
        }
        return;
    }

    SHA1_Update(&s_sha_ctx, evt->data, evt->data_len);

    bool ok = (s_target == BLE_OTA_TARGET_ESP32)
                  ? esp32_ota_write_chunk(evt->data, evt->data_len)
                  : (fwrite(evt->data, 1, evt->data_len, s_stm32_fp) == evt->data_len);

    if (!ok)
    {
        ble_ota_target_t failed_target = s_target;
        ble_ota_cleanup_session();
        s_target = failed_target;
        s_phase  = BLE_OTA_PHASE_ERROR;
        s_error  = BLE_OTA_ERR_WRITE_FAILED;
        ble_ota_send_status(0);
        s_target = BLE_OTA_TARGET_NONE;
        return;
    }

    s_expected_offset += evt->data_len;
    s_received         += evt->data_len;

    uint8_t new_percent = (s_total_size > 0)
                               ? (uint8_t)(((uint64_t)s_received * 100) / s_total_size)
                               : 0;
    if (new_percent != s_percent)
    {
        s_percent = new_percent;
        ble_ota_send_status(0);
    }

    if (s_received >= s_total_size)
        ble_ota_finish_receiving();
}

static void ble_ota_task(void *arg)
{
    (void)arg;
    ble_ota_evt_t evt;
    for (;;)
    {
        if (xQueueReceive(s_evt_queue, &evt, portMAX_DELAY) != pdTRUE)
            continue;

        switch (evt.type)
        {
        case EVT_START:
            ble_ota_handle_start(&evt);
            break;
        case EVT_DATA:
            ble_ota_handle_data(&evt);
            break;
        case EVT_CHECK:
            ble_ota_handle_check(&evt);
            break;
        case EVT_ABORT:
            ble_ota_cleanup_session();
            s_phase = BLE_OTA_PHASE_IDLE;
            s_error = BLE_OTA_ERR_NONE;
            s_percent = 0;
            ble_ota_send_status(0);
            break;
        }
    }
}

/* ── Write callbacks (NimBLE host task context -- keep these fast) ──────── */
static int ble_ota_control_write_cb(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_UNLIKELY;

    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    uint8_t  buf[OTA_START_LEN];
    if (len < 1)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (len > sizeof(buf))
        len = sizeof(buf);

    if (ble_hs_mbuf_to_flat(ctxt->om, buf, len, NULL) != 0)
        return BLE_ATT_ERR_UNLIKELY;

    ble_ota_evt_t evt = {0};

    if (buf[0] == OTA_OP_START || buf[0] == OTA_OP_CHECK)
    {
        if (len < OTA_START_LEN)
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        evt.type       = (buf[0] == OTA_OP_START) ? EVT_START : EVT_CHECK;
        evt.target     = buf[1];
        evt.total_size = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8) |
                          ((uint32_t)buf[4] << 16) | ((uint32_t)buf[5] << 24);
        memcpy(evt.sha1, &buf[6], 20);
    }
    else if (buf[0] == OTA_OP_ABORT)
    {
        evt.type = EVT_ABORT;
    }
    else
    {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    if (xQueueSend(s_evt_queue, &evt, 0) != pdTRUE)
        printf("BLE_OTA: control queue full, dropping opcode 0x%02x\n", buf[0]);

    return 0;
}

static int ble_ota_data_write_cb(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_UNLIKELY;

    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len < 5 || len > (4 + BLE_OTA_MAX_CHUNK))
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;

    uint8_t buf[4 + BLE_OTA_MAX_CHUNK];
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, len, NULL) != 0)
        return BLE_ATT_ERR_UNLIKELY;

    ble_ota_evt_t evt = {0};
    evt.type     = EVT_DATA;
    evt.offset   = (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) |
                   ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24);
    evt.data_len = len - 4;
    memcpy(evt.data, &buf[4], evt.data_len);

    if (xQueueSend(s_evt_queue, &evt, 0) != pdTRUE)
    {
        /* Writer task fell behind -- drop the chunk. The offset check in
         * ble_ota_handle_data() will catch the resulting gap and the phone
         * will get a resend-from notification once we do keep up.
         *
         * Do NOT printf/log here: this callback runs on the nimble_host
         * task, which has only a 3072-byte stack (CONFIG_BT_NIMBLE_TASK_
         * STACK_SIZE). A printf() call in this exact spot previously blew
         * that stack (stack overflow panic + reboot) once drops started
         * arriving back to back. The gap is already logged safely from
         * ble_ota_handle_data(), which runs on the 8192-byte ble_ota_task
         * writer task instead. Keep this callback fast and log-free.
         */
    }

    return 0;
}

/* Notify-only characteristic: NimBLE's registration-time validation
 * (ble_gatts_count_cfg) requires every characteristic to have a non-NULL
 * access_cb regardless of its flags, or it fails with BLE_HS_EINVAL(3)
 * before advertising ever starts. This one is never actually invoked --
 * status updates go out purely via ble_gatts_notify_custom() -- it just
 * needs to exist. */
static int ble_ota_status_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                     struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)ctxt; (void)arg;
    return BLE_ATT_ERR_UNLIKELY;
}

/* ── GAP event handler ────────────────────────────────────────────────────── */
static int ble_ota_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type)
    {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0)
        {
            s_connected   = true;
            s_conn_handle = event->connect.conn_handle;
            ble_logxfer_on_connect(s_conn_handle);
            /* printf, not ESP_LOGI: this build's CONFIG_LOG_MAXIMUM_LEVEL
             * is ESP_LOG_ERROR, so ESP_LOGI/W never reach the console --
             * that's why past disconnect investigations found this line
             * silent even when the event definitely fired. */
            printf("BLE_OTA: central connected, handle=%u\n", s_conn_handle);
        }
        break;

    case BLE_GAP_EVENT_DISCONNECT:
        s_connected = false;
        ble_logxfer_on_disconnect();
        printf("BLE_OTA: central disconnected, reason=%d\n", event->disconnect.reason);
        /* Mid-transfer disconnect: abort so a reconnect starts clean. */
        if (s_phase == BLE_OTA_PHASE_RECEIVING || s_phase == BLE_OTA_PHASE_VERIFYING ||
            s_phase == BLE_OTA_PHASE_CHECKING)
        {
            ble_ota_evt_t evt = { .type = EVT_ABORT };
            xQueueSend(s_evt_queue, &evt, 0);
        }
        if (s_adv_requested)
            do_advertise();
        break;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ESP_LOGI(TAG, "advertising complete");
        break;

    default:
        break;
    }
    return 0;
}

/* ── Advertising ─────────────────────────────────────────────────────────── */
static void do_advertise(void)
{
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

    const char *name = "RICOVR Xaliva";
    fields.name             = (const uint8_t *)name;
    fields.name_len         = (uint8_t)strlen(name);
    fields.name_is_complete = 1;

    static const ble_uuid16_t svc_uuid      = BLE_UUID16_INIT(BLE_SVC_OTA_UUID16);
    static const ble_uuid16_t svc_uuid_logs = BLE_UUID16_INIT(0xFFC0);   /* ble_logxfer.c service */
    fields.uuids16             = (s_mode == BLE_OTA_MODE_LOGS) ? &svc_uuid_logs : &svc_uuid;
    fields.num_uuids16         = 1;
    fields.uuids16_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0)
    {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields failed: %d", rc);
        return;
    }

    struct ble_gap_adv_params adv_params = {0};
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER,
                            &adv_params, ble_ota_gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY)
        ESP_LOGE(TAG, "ble_gap_adv_start failed: %d", rc);
    else
        ESP_LOGI(TAG, "advertising started");
}

/* ── NimBLE host callbacks ───────────────────────────────────────────────── */
static void ble_ota_on_sync(void)
{
    ble_hs_util_ensure_addr(0);

    uint16_t val_handle = 0;
    ble_gatts_find_chr(&s_svc_uuid.u, &s_chr_status_uuid.u, NULL, &val_handle);
    s_status_val_handle = val_handle;
    ble_logxfer_on_sync();
    ESP_LOGI(TAG, "synced, status char handle=%u", s_status_val_handle);
}

static void ble_ota_on_reset(int reason)
{
    ESP_LOGE(TAG, "BLE host reset, reason=%d", reason);
}

static void ble_ota_gatt_reg_cb(struct ble_gatt_register_ctxt *ctxt, void *arg)
{
    (void)ctxt; (void)arg;
}

/* ── NimBLE host task ────────────────────────────────────────────────────── */
static void ble_ota_host_task(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "BLE OTA host task started");
    nimble_port_run();
    nimble_port_freertos_deinit();
    if (s_host_stopped)
        xSemaphoreGive(s_host_stopped);
}

/* ── Internal init / deinit ─────────────────────────────────────────────── */
static void ble_do_init(void)
{
    int rc;

    if (s_host_stopped == NULL)
        s_host_stopped = xSemaphoreCreateBinary();

    rc = nimble_port_init();
    if (rc != ESP_OK)
    {
        ESP_LOGE(TAG, "nimble_port_init failed: %d", rc);
        return;
    }

    ble_hs_cfg.sync_cb           = ble_ota_on_sync;
    ble_hs_cfg.reset_cb          = ble_ota_on_reset;
    ble_hs_cfg.gatts_register_cb = ble_ota_gatt_reg_cb;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    memset(s_gatt_svcs, 0, sizeof(s_gatt_svcs));
    if (s_mode == BLE_OTA_MODE_LOGS)
    {
        s_gatt_svcs[0] = *ble_logxfer_service();
    }
    else
    {
        s_gatt_svcs[0].type            = BLE_GATT_SVC_TYPE_PRIMARY;
        s_gatt_svcs[0].uuid            = &s_svc_uuid.u;
        s_gatt_svcs[0].characteristics = s_ota_chars;
    }
    /* s_gatt_svcs[1] stays zeroed: sentinel */

    rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0)
    {
        ESP_LOGE(TAG, "ble_gatts_count_cfg: %d", rc);
        /* nimble_port_init() above already brought up the shared BT
         * controller -- if we bail out here without releasing it, it's
         * left enabled while s_ble_initialised stays false, so the *next*
         * nimble_port_init() call (ours or ble_time_sync.c's -- they share
         * the one physical controller) fails with ESP_ERR_INVALID_STATE. */
        nimble_port_deinit();
        return;
    }

    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0)
    {
        ESP_LOGE(TAG, "ble_gatts_add_svcs: %d", rc);
        nimble_port_deinit();
        return;
    }

    nimble_port_freertos_init(ble_ota_host_task);

    s_ble_initialised = true;
    ESP_LOGI(TAG, "BLE OTA stack initialised");
}

static void ble_do_deinit(void)
{
    if (!s_ble_initialised)
        return;

    if (ble_gap_adv_active())
        ble_gap_adv_stop();

    /* Don't pull the host out from under a log transfer that's mid-notify:
     * ask it to stop and give it up to ~1.5 s to leave its loop. */
    ble_logxfer_abort();
    for (int i = 0; i < 150 && ble_logxfer_is_busy(); i++)
        vTaskDelay(1);

    nimble_port_stop();

    if (s_host_stopped)
        xSemaphoreTake(s_host_stopped, pdMS_TO_TICKS(2000));

    nimble_port_deinit();

    /* s_host_stopped used to be created once (guarded by "if NULL") and
     * never deleted -- see the identical fix + full explanation in
     * ble_time_sync.c's ble_do_deinit(): a small allocation that stays
     * permanently resident in the heap can block coalescing of the freed
     * space around it even after everything else is freed, which is
     * exactly what the BLE-time-sync heap-fragmentation investigation
     * found (total free heap recovers after deinit, largest contiguous
     * block doesn't). This module clones ble_time_sync.c's lifecycle, so
     * it gets the same fix: delete and recreate every cycle instead of
     * once-ever. */
    if (s_host_stopped) {
        vSemaphoreDelete(s_host_stopped);
        s_host_stopped = NULL;
    }

    s_ble_initialised = false;
    s_connected        = false;
    ESP_LOGI(TAG, "BLE OTA stack shut down, heap freed");
}

/* ── Public API ──────────────────────────────────────────────────────────── */
void ble_ota_init(void)
{
    ble_logxfer_init();

    if (s_evt_queue == NULL)
        s_evt_queue = xQueueCreate(BLE_OTA_QUEUE_DEPTH, sizeof(ble_ota_evt_t));

    if (s_ota_task_handle == NULL)
        /* 4096 -> 8192: this task now runs esp_ota_write()'s full call chain
         * (SHA1 update + esp_ota_write -> esp_partition_write -> flash driver
         * layers) synchronously for the ESP32 leg, on top of the STM32 leg's
         * fopen/fwrite path -- more headroom than the original write-only-
         * to-FATFS design needed. Cheap insurance against a stack overflow
         * masquerading as a hang. */
        xTaskCreate(ble_ota_task, "ble_ota_task", 8192, NULL, 5, &s_ota_task_handle);
}

void ble_ota_start_adv(void)
{
    ble_ota_start_adv_mode(BLE_OTA_MODE_UPDATE);
}

void ble_ota_start_adv_mode(ble_ota_mode_t mode)
{
    /* The GATT table is built once per stack bring-up, so a different mode
     * than the running one needs a clean restart. */
    if (s_ble_initialised && s_mode != mode)
        ble_do_deinit();
    s_mode = mode;

    s_adv_requested = true;

    if (!s_ble_initialised)
    {
        ble_do_init();
        if (!s_ble_initialised)
        {
            ESP_LOGE(TAG, "BLE OTA init failed");
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    if (!ble_hs_synced())
    {
        ESP_LOGW(TAG, "BLE host not synced yet");
        return;
    }

    if (ble_gap_adv_active())
        ble_gap_adv_stop();

    do_advertise();
}

void ble_ota_stop_adv(void)
{
    s_adv_requested = false;
    ble_do_deinit();
}

bool ble_ota_is_connected(void)
{
    return s_connected;
}

ble_ota_phase_t ble_ota_get_phase(void)
{
    return s_phase;
}

ble_ota_target_t ble_ota_get_target(void)
{
    return s_target;
}

uint8_t ble_ota_get_percent(void)
{
    return s_percent;
}

ble_ota_error_t ble_ota_get_error(void)
{
    return s_error;
}

void ble_ota_abort(void)
{
    ble_logxfer_abort();
    if (s_evt_queue != NULL)
    {
        ble_ota_evt_t evt = { .type = EVT_ABORT };
        xQueueSend(s_evt_queue, &evt, 0);
    }
}
