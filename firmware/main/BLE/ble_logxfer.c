/*
 * ble_logxfer.c
 *
 * BLE test-log transfer service (device -> phone, download only). See
 * ble_logxfer.h for the wire protocol and ble_ota.c for how this service is
 * merged into the shared NimBLE session.
 *
 * All file I/O and all notifications happen on a dedicated worker task
 * (ble_logxfer_task), never inside a NimBLE host callback -- same rule as
 * ble_ota_task: FATFS reads on the external SPI flash can block for tens of
 * milliseconds, and the NimBLE host task stack is tiny (no printf in there).
 * The control-write callback only parses the opcode and queues an event
 * (or, for ACK/ABORT, just updates a volatile word).
 *
 * Memory: only static buffers (no runtime malloc) -- this build has no PSRAM
 * and the BLE modules are already sensitive to heap fragmentation.
 */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_rom_crc.h"

#include "host/ble_hs.h"
#include "os/os_mbuf.h"
#include "ble_logxfer.h"

#define LOGX_SVC_UUID16      0xFFC0
#define LOGX_CTRL_UUID16     0xFFC1
#define LOGX_DATA_UUID16     0xFFC2

#define LOGX_DIR             "/fatfs/log"
#define LOGX_MAX_NAME        63
#define LOGX_MAX_PAYLOAD     240     /* data bytes per notification, upper bound */
#define LOGX_ACK_TIMEOUT_MS  8000
#define LOGX_NOTIFY_TRIES    300     /* x 1 tick (10 ms) = ~3 s of ENOMEM back-off */
#define LOGX_QUEUE_DEPTH     4
#define LOGX_MBUF_RESERVE    3       /* host mbuf blocks kept free for rx (ACK writes) */

typedef enum { LOGX_EVT_LIST = 1, LOGX_EVT_GET = 2 } logx_evt_type_t;

typedef struct {
    logx_evt_type_t type;
    uint32_t        offset;
    char            name[LOGX_MAX_NAME + 1];
} logx_evt_t;

/* ── State ────────────────────────────────────────────────────────────────── */
static QueueHandle_t s_queue       = NULL;
static TaskHandle_t  s_task        = NULL;
static volatile bool s_connected   = false;
static volatile bool s_busy        = false;
static volatile bool s_abort       = false;
static volatile uint32_t s_acked   = 0;
static volatile uint8_t  s_percent = 0;
static volatile uint32_t s_activity = 0;
static volatile TickType_t s_last_active_tick = 0;
static volatile uint16_t s_total_files = 0;   /* files listed to the phone */
static volatile uint16_t s_skipped     = 0;   /* phone already had these */
static volatile uint16_t s_saved       = 0;   /* phone confirmed saved */
static volatile uint16_t s_started     = 0;   /* distinct files begun this session */
static char     s_cur_name[LOGX_MAX_NAME + 1];
static uint16_t s_conn_handle      = 0;
static uint16_t s_data_val_handle  = 0;

static char    s_iobuf[4096];                       /* stdio buffer for the file being sent */
static uint8_t s_chunk[LOGX_MAX_PAYLOAD];           /* file bytes for one notification */
static uint8_t s_pkt[5 + LOGX_MAX_PAYLOAD];         /* one notification */

/* ── GATT service table ───────────────────────────────────────────────────── */
static const ble_uuid16_t s_svc_uuid  = BLE_UUID16_INIT(LOGX_SVC_UUID16);
static const ble_uuid16_t s_ctrl_uuid = BLE_UUID16_INIT(LOGX_CTRL_UUID16);
static const ble_uuid16_t s_data_uuid = BLE_UUID16_INIT(LOGX_DATA_UUID16);

static int logx_control_write_cb(uint16_t conn_handle, uint16_t attr_handle,
                                 struct ble_gatt_access_ctxt *ctxt, void *arg);
static int logx_data_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg);

static const struct ble_gatt_chr_def s_chars[] = {
    {
        .uuid      = &s_ctrl_uuid.u,
        .access_cb = logx_control_write_cb,
        .flags     = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
    },
    {
        .uuid      = &s_data_uuid.u,
        .access_cb = logx_data_access_cb,
        .flags     = BLE_GATT_CHR_F_NOTIFY,
    },
    { 0 }
};

static const struct ble_gatt_svc_def s_svc_def = {
    .type            = BLE_GATT_SVC_TYPE_PRIMARY,
    .uuid            = &s_svc_uuid.u,
    .characteristics = s_chars,
};

const struct ble_gatt_svc_def *ble_logxfer_service(void)
{
    return &s_svc_def;
}

/* Notify-only characteristic still needs an access_cb (see ble_ota.c). */
static int logx_data_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)ctxt; (void)arg;
    return BLE_ATT_ERR_UNLIKELY;
}

/* ── Helpers ──────────────────────────────────────────────────────────────── */
static inline void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;         p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static inline uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Only test-result files: <8 digits>_<digits>.txt or
 * <8 digits>_<8 digits>_<6 digits>_<digits>.txt. No path separators, no
 * other characters -- this is also the path-traversal guard. */
static bool logx_name_ok(const char *name)
{
    size_t len = strlen(name);
    if (len < 8 || len > 48)
        return false;

    /* The per-device result-track file: <8 digits>_logtrack.txt */
    if (len == 21 && strcmp(name + 8, "_logtrack.txt") == 0)
    {
        for (size_t i = 0; i < 8; i++)
        {
            if (name[i] < '0' || name[i] > '9')
                return false;
        }
        return true;
    }
    if (strcmp(name + len - 4, ".txt") != 0)
        return false;

    size_t stem   = len - 4;
    int    fields = 0;
    size_t fl     = 0;
    size_t flens[4] = {0};

    for (size_t i = 0; i <= stem; i++)
    {
        char c = (i < stem) ? name[i] : '_';   /* sentinel closes the last field */
        if (c == '_')
        {
            if (fl == 0 || fields >= 4)
                return false;
            flens[fields++] = fl;
            fl = 0;
        }
        else if (c >= '0' && c <= '9')
        {
            fl++;
        }
        else
        {
            return false;
        }
    }

    if (fields == 2)
        return flens[0] == 8;
    if (fields == 4)
        return flens[0] == 8 && flens[1] == 8 && flens[2] == 6;
    return false;
}

static uint16_t logx_payload_size(void)
{
    int mtu = ble_att_mtu(s_conn_handle);
    if (mtu < 23)
        mtu = 23;
    int pl = mtu - 3 - 5;          /* ATT header + record header */
    if (pl > LOGX_MAX_PAYLOAD)
        pl = LOGX_MAX_PAYLOAD;
    if (pl < 12)
        pl = 12;
    return (uint16_t)pl;
}

/* Send one notification, backing off while the host's mbuf pool is full.
 * Returns false if the link went away, an abort was requested, or the
 * stack kept refusing for ~3 s. */
static bool logx_notify(const uint8_t *buf, uint16_t len)
{
    for (int tries = 0; tries < LOGX_NOTIFY_TRIES; tries++)
    {
        if (!s_connected || s_abort || s_data_val_handle == 0)
            return false;

        /* The host's mbuf pool is tiny (CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT=6).
         * If the notification flood takes every block, the phone's ACK write
         * cannot be received, the window never reopens and the transfer
         * stalls (only files larger than the 8 KB window hit this). Always
         * leave a few blocks free for incoming ATT traffic. */
        if (os_msys_num_free() < LOGX_MBUF_RESERVE)
        {
            vTaskDelay(1);
            continue;
        }

        struct os_mbuf *om = ble_hs_mbuf_from_flat(buf, len);
        if (om == NULL)
        {
            vTaskDelay(1);
            continue;
        }

        int rc = ble_gatts_notify_custom(s_conn_handle, s_data_val_handle, om);
        if (rc == 0)
            return true;
        if (rc == BLE_HS_ENOTCONN)
            return false;

        vTaskDelay(1);   /* ENOMEM / busy: let the controller drain */
    }
    return false;
}

static void logx_send_error(uint8_t code)
{
    uint8_t pkt[2] = { LOGX_REC_ERROR, code };
    (void)logx_notify(pkt, sizeof(pkt));
}

/* ── LIST ─────────────────────────────────────────────────────────────────── */
static void logx_do_list(void)
{
    DIR *d = opendir(LOGX_DIR);
    if (d == NULL)
    {
        logx_send_error(LOGX_ERR_IO);
        return;
    }

    uint16_t count = 0;
    s_total_files = 0; s_skipped = 0; s_saved = 0; s_started = 0; s_cur_name[0] = '\0';
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
    {
        if (!logx_name_ok(e->d_name))
            continue;

        char path[96];
        snprintf(path, sizeof(path), LOGX_DIR "/%s", e->d_name);
        struct stat st;
        if (stat(path, &st) != 0)
            continue;

        size_t nlen = strlen(e->d_name);
        s_pkt[0] = LOGX_REC_ENTRY;
        put_u32(&s_pkt[1], (uint32_t)st.st_size);
        memcpy(&s_pkt[5], e->d_name, nlen);
        if (!logx_notify(s_pkt, (uint16_t)(5 + nlen)))
        {
            closedir(d);
            return;
        }
        count++;
        s_activity++;
    }
    closedir(d);

    s_total_files = count;
    uint8_t end[3] = { LOGX_REC_LIST_END, (uint8_t)count, (uint8_t)(count >> 8) };
    (void)logx_notify(end, sizeof(end));
}

/* ── GET ──────────────────────────────────────────────────────────────────── */
static void logx_do_get(const logx_evt_t *evt)
{
    if (!logx_name_ok(evt->name))
    {
        logx_send_error(LOGX_ERR_BAD_REQUEST);
        return;
    }

    char path[96];
    snprintf(path, sizeof(path), LOGX_DIR "/%s", evt->name);

    FILE *f = fopen(path, "rb");
    if (f == NULL)
    {
        logx_send_error(LOGX_ERR_NOT_FOUND);
        return;
    }
    setvbuf(f, s_iobuf, _IOFBF, sizeof(s_iobuf));

    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsize < 0 || (uint32_t)fsize < evt->offset)
    {
        fclose(f);
        logx_send_error(LOGX_ERR_BAD_REQUEST);
        return;
    }

    uint32_t total = (uint32_t)fsize;
    uint32_t sent  = evt->offset;
    uint32_t crc   = 0;

    /* Resuming: the CRC in FILE_END covers the whole file, so fold in the
     * bytes the phone already has (read, not sent). */
    uint32_t skipped = 0;
    while (skipped < sent)
    {
        size_t want = sent - skipped;
        if (want > sizeof(s_chunk))
            want = sizeof(s_chunk);
        size_t n = fread(s_chunk, 1, want, f);
        if (n == 0)
        {
            fclose(f);
            logx_send_error(LOGX_ERR_IO);
            return;
        }
        crc = esp_rom_crc32_le(crc, s_chunk, (uint32_t)n);
        skipped += (uint32_t)n;
        if (s_abort || !s_connected)
        {
            fclose(f);
            return;
        }
    }

    s_percent = (total > 0) ? (uint8_t)(((uint64_t)sent * 100) / total) : 100;

    s_pkt[0] = LOGX_REC_FILE_START;
    put_u32(&s_pkt[1], total);
    put_u32(&s_pkt[5], sent);
    if (!logx_notify(s_pkt, 9))
    {
        fclose(f);
        return;
    }

    if (strcmp(s_cur_name, evt->name) != 0)
    {
        strncpy(s_cur_name, evt->name, LOGX_MAX_NAME);
        s_cur_name[LOGX_MAX_NAME] = '\0';
        s_started++;
    }

    s_acked = sent;
    uint32_t last_acked_seen = sent;
    TickType_t last_progress_tick = xTaskGetTickCount();
    bool ok = true;

    while (sent < total)
    {
        if (s_abort || !s_connected)
        {
            ok = false;
            break;
        }

        uint32_t acked = s_acked;
        if (acked > sent)
            acked = sent;

        if ((sent - acked) >= LOGX_WINDOW)
        {
            /* Window full: wait for the phone's ACK. */
            if (acked != last_acked_seen)
            {
                last_acked_seen    = acked;
                last_progress_tick = xTaskGetTickCount();
            }
            else if ((xTaskGetTickCount() - last_progress_tick) >= pdMS_TO_TICKS(LOGX_ACK_TIMEOUT_MS))
            {
                logx_send_error(LOGX_ERR_TIMEOUT);
                ok = false;
                break;
            }
            vTaskDelay(1);
            continue;
        }
        last_progress_tick = xTaskGetTickCount();

        size_t want = total - sent;
        uint16_t pl = logx_payload_size();
        if (want > pl)
            want = pl;

        size_t n = fread(s_chunk, 1, want, f);
        if (n == 0)
        {
            logx_send_error(LOGX_ERR_IO);
            ok = false;
            break;
        }

        crc = esp_rom_crc32_le(crc, s_chunk, (uint32_t)n);

        s_pkt[0] = LOGX_REC_DATA;
        put_u32(&s_pkt[1], sent);
        memcpy(&s_pkt[5], s_chunk, n);
        if (!logx_notify(s_pkt, (uint16_t)(5 + n)))
        {
            ok = false;
            break;
        }

        sent += (uint32_t)n;
        s_percent = (uint8_t)(((uint64_t)sent * 100) / total);
        s_activity++;
    }

    fclose(f);

    if (!ok)
        printf("LOGX: %s stopped at %u/%u (acked=%u connected=%d abort=%d)\n",
               evt->name, (unsigned)sent, (unsigned)total, (unsigned)s_acked,
               (int)s_connected, (int)s_abort);

    if (ok)
    {
        s_pkt[0] = LOGX_REC_FILE_END;
        put_u32(&s_pkt[1], total);
        put_u32(&s_pkt[5], crc);
        (void)logx_notify(s_pkt, 9);
        s_percent = 100;
    }
}

/* ── Worker task ──────────────────────────────────────────────────────────── */
static void ble_logxfer_task(void *arg)
{
    (void)arg;
    logx_evt_t evt;
    for (;;)
    {
        if (xQueueReceive(s_queue, &evt, portMAX_DELAY) != pdTRUE)
            continue;
        if (!s_connected)
            continue;

        s_abort = false;
        s_busy  = true;

        if (evt.type == LOGX_EVT_LIST)
            logx_do_list();
        else if (evt.type == LOGX_EVT_GET)
            logx_do_get(&evt);

        s_last_active_tick = xTaskGetTickCount();
        s_busy  = false;
        s_abort = false;
    }
}

/* ── Control write callback (NimBLE host task: keep fast, no printf) ──────── */
static int logx_control_write_cb(uint16_t conn_handle, uint16_t attr_handle,
                                 struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_UNLIKELY;

    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    uint8_t  buf[5 + LOGX_MAX_NAME];
    if (len < 1)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (len > sizeof(buf))
        len = sizeof(buf);
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, len, NULL) != 0)
        return BLE_ATT_ERR_UNLIKELY;

    switch (buf[0])
    {
    case LOGX_OP_ACK:
        if (len < 5)
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        {
            uint32_t off = get_u32(&buf[1]);
            if (off > s_acked)
                s_acked = off;
        }
        break;

    case LOGX_OP_SKIPPED:
        if (len < 3)
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        s_skipped = (uint16_t)(buf[1] | (buf[2] << 8));
        break;

    case LOGX_OP_SAVED:
        s_saved++;
        break;

    case LOGX_OP_ABORT:
        if (s_busy)
            s_abort = true;
        break;

    case LOGX_OP_LIST:
    case LOGX_OP_GET:
    {
        logx_evt_t evt = {0};
        if (buf[0] == LOGX_OP_LIST)
        {
            evt.type = LOGX_EVT_LIST;
        }
        else
        {
            if (len < 6)
                return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            evt.type   = LOGX_EVT_GET;
            evt.offset = get_u32(&buf[1]);
            size_t nlen = len - 5;
            if (nlen > LOGX_MAX_NAME)
                nlen = LOGX_MAX_NAME;
            memcpy(evt.name, &buf[5], nlen);
            evt.name[nlen] = '\0';
        }
        if (s_queue == NULL || xQueueSend(s_queue, &evt, 0) != pdTRUE)
        {
            /* Previous request still pending: the phone will time out and
             * retry. Never block or log here. */
        }
        break;
    }

    default:
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    return 0;
}

/* ── Public API ───────────────────────────────────────────────────────────── */
void ble_logxfer_init(void)
{
    if (s_queue == NULL)
        s_queue = xQueueCreate(LOGX_QUEUE_DEPTH, sizeof(logx_evt_t));

    if (s_task == NULL)
        xTaskCreate(ble_logxfer_task, "ble_logxfer", 6144, NULL, 5, &s_task);
}

void ble_logxfer_on_sync(void)
{
    uint16_t h = 0;
    ble_gatts_find_chr(&s_svc_uuid.u, &s_data_uuid.u, NULL, &h);
    s_data_val_handle = h;
}

void ble_logxfer_on_connect(uint16_t conn_handle)
{
    s_conn_handle = conn_handle;
    s_acked       = 0;
    s_abort       = false;
    s_percent     = 0;
    s_total_files = 0; s_skipped = 0; s_saved = 0; s_started = 0; s_cur_name[0] = '\0';
    s_connected   = true;
}

void ble_logxfer_on_disconnect(void)
{
    s_connected = false;
    s_abort     = true;    /* unblocks a transfer waiting for an ACK */
}

void ble_logxfer_abort(void)
{
    if (s_busy)
        s_abort = true;
}

bool ble_logxfer_is_busy(void)
{
    return s_busy;
}

bool ble_logxfer_is_active(void)
{
    if (s_busy)
        return true;
    if (s_last_active_tick == 0)
        return false;
    return (xTaskGetTickCount() - s_last_active_tick) < pdMS_TO_TICKS(1500);
}

void ble_logxfer_get_stats(uint16_t *total, uint16_t *current, uint16_t *done)
{
    uint16_t t = s_total_files;
    uint32_t c = (uint32_t)s_skipped + s_started;
    uint32_t d = (uint32_t)s_skipped + s_saved;
    if (c > t) c = t;
    if (d > t) d = t;
    if (total)   *total   = t;
    if (current) *current = (uint16_t)c;
    if (done)    *done    = (uint16_t)d;
}

uint8_t ble_logxfer_get_percent(void)
{
    return s_percent;
}

uint32_t ble_logxfer_activity(void)
{
    return s_activity;
}
