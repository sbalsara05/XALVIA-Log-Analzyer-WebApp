/*
 * ble_time_sync.c
 *
 * NimBLE peripheral — time-sync GATT service.
 * BLE is initialised lazily on first ble_time_sync_start_adv() call and
 * fully shut down on ble_time_sync_stop_adv() to free heap for the rest
 * of the UI.
 */

#include <stdint.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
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
#include "STM32Communication/stm_uart_comm.h"
#include "lcdModule/lcdModule.h"
#include "Xaliva_UI_main.h"

static const char *TAG = "BLE_TIME";

/* Diagnostic: the fd-dump checkpoints already in this file (added to chase
 * the same "images disappear after BLE" symptom via the ENFILE theory)
 * showed zero fds open throughout an actual repro, ruling that theory out.
 * The next suspect is heap fragmentation: pngle_new() (lcdModule/pngle.c)
 * needs one ~44KB CONTIGUOUS block for struct pngle (no PSRAM on this
 * board), and NimBLE's full init/deinit cycle is heap-hungry (see this
 * file's own header comment). Logging free heap AND largest free block
 * (not just total free -- total can look fine while still having no single
 * block big enough) at the same checkpoints will show whether a BLE cycle
 * leaves the heap more fragmented than it found it. */
static void log_heap(const char *checkpoint)
{
    printf("HEAP_DUMP[%s]: free=%u largest_free_block=%u\n",
           checkpoint,
           (unsigned)esp_get_free_heap_size(),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

/* ── UUIDs ────────────────────────────────────────────────────────────────── */
#define BLE_SVC_TIME_UUID16       0xFFA0
#define BLE_CHR_TIME_WRITE_UUID16 0xFFA1

/* ── State ────────────────────────────────────────────────────────────────── */
static bool              s_ble_initialised    = false;
static bool              s_adv_requested      = false;
static bool              s_connected          = false;
static SemaphoreHandle_t s_host_stopped       = NULL;
static uint8_t           s_time_payload[8]    = {0};
static volatile bool     s_time_payload_valid = false;

/* ── Forward declarations ─────────────────────────────────────────────────── */
static void ble_time_on_sync(void);
static void ble_time_on_reset(int reason);
static void ble_time_gatt_reg_cb(struct ble_gatt_register_ctxt *ctxt, void *arg);
static int  ble_time_chr_write_cb(uint16_t conn_handle,
                                   uint16_t attr_handle,
                                   struct ble_gatt_access_ctxt *ctxt,
                                   void *arg);
static void ble_host_task(void *param);
static void do_advertise(void);

/* ── GATT service table ───────────────────────────────────────────────────── */
/* Use explicit static UUID structs — BLE_UUID16_DECLARE compound literals in
 * static const initialisers are a GCC extension and their flash addresses can
 * be misinterpreted by NimBLE on ESP32-S3.                                   */
static const ble_uuid16_t s_svc_uuid = BLE_UUID16_INIT(BLE_SVC_TIME_UUID16);
static const ble_uuid16_t s_chr_uuid = BLE_UUID16_INIT(BLE_CHR_TIME_WRITE_UUID16);

static const struct ble_gatt_chr_def s_time_chars[] = {
    {
        .uuid      = &s_chr_uuid.u,
        .access_cb = ble_time_chr_write_cb,
        .flags     = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
        /* Accept both Write Request and Write Command. The char is documented
         * as "no response" (see ble_time_sync.h), but only F_WRITE (write
         * request) was set here — a central sending a Write Command (the
         * common case for a fire-and-forget payload like this) was silently
         * dropped by the ATT layer: no callback, no error, no response.
         * That's why the UI would hang on "Updating..." until timeout. */
    },
    { 0 }   /* sentinel */
};

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type            = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid            = &s_svc_uuid.u,
        .characteristics = s_time_chars,
    },
    { 0 }   /* sentinel */
};

/* ── Write callback ───────────────────────────────────────────────────────── */
static int ble_time_chr_write_cb(uint16_t conn_handle,
                                  uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt,
                                  void *arg)
{
    /* esp_rom_printf bypasses all OS buffering — WILL appear in serial if called */
    esp_rom_printf(">>> BLE WRITE CB CALLED attr=%u <<<\n", attr_handle);

    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_UNLIKELY;

    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len < 8) {
        ESP_LOGW(TAG, "Time write too short: %u bytes", len);
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    uint8_t payload[8] = {0};
    int rc = ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "mbuf_to_flat failed: %d", rc);
        return BLE_ATT_ERR_UNLIKELY;
    }

    printf("BLE: payload = %02X %02X %02X %02X %02X %02X %02X %02X\n",
           payload[0], payload[1], payload[2], payload[3],
           payload[4], payload[5], payload[6], payload[7]);

    /* Save payload and signal UI task — heavy UART work done outside callback
     * so we return quickly and NimBLE can send the ATT Write Response. */
    memcpy(s_time_payload, payload, 8);
    s_time_payload_valid         = true;
    event_flags.ble_time_received = 1;
    printf("BLE: ble_time_received set\n");

    return 0;
}

/* ── GAP event handler ────────────────────────────────────────────────────── */
static int ble_time_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_connected = true;
            printf("BLE: nRF Connect (or Android) connected, handle=%u\n",
                   event->connect.conn_handle);
        } else {
            printf("BLE: connection attempt failed\n");
        }
        break;

    case BLE_GAP_EVENT_DISCONNECT:
        s_connected = false;
        printf("BLE: client disconnected, reason=%d\n", event->disconnect.reason);
        /* Only restart advertising if the UI is still showing the BLE screen */
        if (s_adv_requested)
            do_advertise();
        break;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ESP_LOGI(TAG, "Advertising complete");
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

    static const ble_uuid16_t svc_uuid = BLE_UUID16_INIT(BLE_SVC_TIME_UUID16);
    fields.uuids16              = &svc_uuid;
    fields.num_uuids16          = 1;
    fields.uuids16_is_complete  = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields failed: %d", rc);
        return;
    }

    struct ble_gap_adv_params adv_params = {0};
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER,
                           &adv_params, ble_time_gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY)
        ESP_LOGE(TAG, "ble_gap_adv_start failed: %d", rc);
    else
        ESP_LOGI(TAG, "Advertising started");
}

/* ── NimBLE host callbacks ───────────────────────────────────────────────── */
static void ble_time_on_sync(void)
{
    int rc;

    esp_rom_printf(">>> BLE ON_SYNC called <<<\n");

    /* Ensure the host has a valid own address */
    rc = ble_hs_util_ensure_addr(0);
    esp_rom_printf(">>> ensure_addr rc=%d <<<\n", rc);

    /* Find our characteristic's ATT handle — proves the service is in the DB */
    uint16_t chr_val_handle = 0;
    int frc = ble_gatts_find_chr(&s_svc_uuid.u, &s_chr_uuid.u, NULL, &chr_val_handle);
    esp_rom_printf(">>> TIME CHR val_handle=%u (find_rc=%d) <<<\n", chr_val_handle, frc);
}

static void ble_time_on_reset(int reason)
{
    ESP_LOGE(TAG, "BLE host reset, reason=%d", reason);
}

/* Fires once per attribute as NimBLE builds the ATT table */
static void ble_time_gatt_reg_cb(struct ble_gatt_register_ctxt *ctxt, void *arg)
{
    (void)arg;
    switch (ctxt->op) {
    case BLE_GATT_REGISTER_OP_SVC:
        esp_rom_printf(">>> GATT REG SVC  handle=%u <<<\n", ctxt->svc.handle);
        break;
    case BLE_GATT_REGISTER_OP_CHR:
        esp_rom_printf(">>> GATT REG CHR  def=%u val=%u <<<\n",
                       ctxt->chr.def_handle, ctxt->chr.val_handle);
        break;
    case BLE_GATT_REGISTER_OP_DSC:
        esp_rom_printf(">>> GATT REG DSC  handle=%u <<<\n", ctxt->dsc.handle);
        break;
    default:
        break;
    }
}

/* ── NimBLE host task ────────────────────────────────────────────────────── */
static void ble_host_task(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "BLE host task started");
    nimble_port_run();               /* blocks until nimble_port_stop() */
    nimble_port_freertos_deinit();
    /* Signal that the task has fully exited */
    if (s_host_stopped)
        xSemaphoreGive(s_host_stopped);
}

/* ── Internal init / deinit ─────────────────────────────────────────────── */
static void ble_do_init(void)
{
    int rc;

    /* Instrumentation for the suspected fd leak documented on
     * debug_dump_open_fds() (filesystemModule.c) -- that diagnostic was
     * added to chase an ENFILE hitting displayPNG1()'s fopen() calls
     * during the BLE OTA screen, which clones this exact lazy-init/
     * full-deinit NimBLE lifecycle. Bracketing every init/deinit here too
     * so a few repeated "Update via Bluetooth" cycles will show whether
     * the open-fd count climbs and never comes back down. Remove once
     * confirmed/root-caused. */
    debug_dump_open_fds("ble_time_do_init_entry");
    log_heap("ble_time_do_init_entry");

    if (s_host_stopped == NULL)
        s_host_stopped = xSemaphoreCreateBinary();

    rc = nimble_port_init();
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %d", rc);
        return;
    }

    ble_hs_cfg.sync_cb          = ble_time_on_sync;
    ble_hs_cfg.reset_cb         = ble_time_on_reset;
    ble_hs_cfg.gatts_register_cb = ble_time_gatt_reg_cb;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg: %d", rc);
        /* nimble_port_init() above already brought up the shared BT
         * controller -- if we bail out here without releasing it, it's
         * left enabled while s_ble_initialised stays false, so the *next*
         * nimble_port_init() call (ours or ble_ota.c's -- they share the
         * one physical controller) fails with ESP_ERR_INVALID_STATE. */
        nimble_port_deinit();
        return;
    }

    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs: %d", rc);
        nimble_port_deinit();
        return;
    }

    nimble_port_freertos_init(ble_host_task);

    s_ble_initialised = true;
    ESP_LOGI(TAG, "BLE initialised");
    debug_dump_open_fds("ble_time_do_init_exit");
    log_heap("ble_time_do_init_exit");
}

static void ble_do_deinit(void)
{
    if (!s_ble_initialised) return;

    debug_dump_open_fds("ble_time_do_deinit_entry");
    log_heap("ble_time_do_deinit_entry");

    /* Stop advertising first */
    if (ble_gap_adv_active())
        ble_gap_adv_stop();

    /* Signal the host task to exit */
    nimble_port_stop();

    /* Wait up to 2 s for the host task to fully exit */
    if (s_host_stopped)
        xSemaphoreTake(s_host_stopped, pdMS_TO_TICKS(2000));

    /* Deinit the port — frees mbuf pools and other heap allocations */
    nimble_port_deinit();

    /* s_host_stopped used to be created once (guarded by "if NULL") and
     * never deleted -- a small (~100-150 byte) allocation that persisted
     * across every init/deinit cycle. Its size wasn't the problem: if it
     * happened to land in the middle of the region NimBLE's larger buffers
     * also use, its mere permanent presence there would block the
     * allocator from ever coalescing the freed space on either side of it
     * back into one block -- exactly the "total free heap recovers, but
     * largest contiguous block doesn't" pattern the BLE-time-sync heap
     * investigation found. Deleting and recreating it every cycle (instead
     * of once-ever) means nothing from this module stays resident in the
     * heap between sessions. */
    if (s_host_stopped) {
        vSemaphoreDelete(s_host_stopped);
        s_host_stopped = NULL;
    }

    s_ble_initialised = false;
    s_connected       = false;
    printf("BLE: stack shut down, heap freed\n");
    debug_dump_open_fds("ble_time_do_deinit_exit");
    log_heap("ble_time_do_deinit_exit");
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void ble_time_sync_init(void)
{
    /* No-op: BLE is initialised lazily in ble_time_sync_start_adv() */
}

void ble_time_sync_start_adv(void)
{
    s_adv_requested = true;

    if (!s_ble_initialised) {
        ble_do_init();
        if (!s_ble_initialised) {
            ESP_LOGE(TAG, "BLE init failed");
            return;
        }
        /* Wait for host to sync before advertising */
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    if (!ble_hs_synced()) {
        ESP_LOGW(TAG, "BLE host not synced yet");
        return;
    }

    if (ble_gap_adv_active())
        ble_gap_adv_stop();

    do_advertise();
}

void ble_time_sync_stop_adv(void)
{
    s_adv_requested = false;   /* prevent disconnect handler from restarting */
    ble_do_deinit();           /* full shutdown — frees all BLE heap          */
}

bool ble_time_sync_is_connected(void)
{
    return s_connected;
}

bool ble_time_sync_get_payload(uint8_t out[8])
{
    if (!s_time_payload_valid) return false;
    memcpy(out, s_time_payload, 8);
    s_time_payload_valid = false;
    return true;
}
