/*
 * version.c
 *
 *  Created on: 22-Apr-2024
 *      Author: root
 *
 *  Fixes applied:
 *    1. get_hw_version(): bitwise '&' operators replaced with logical '&&'.
 *       Using '&' on integer operands is defined behaviour, but prevents
 *       short-circuit evaluation and masks likely intent.
 *    2. get_version(): NULL return value of get_hw_version() is checked
 *       before use; snprintf used instead of sprintf (bounds-safe).
 */

#include "version.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <inttypes.h>
#include <unistd.h>
#include "esp_log.h"
#include "esp_console.h"
#include "esp_chip_info.h"
#include "esp_sleep.h"
#include "esp_flash.h"
#include "driver/rtc_io.h"
#include "driver/uart.h"
#include "argtable3/argtable3.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "common_config.h"
#include "sdkconfig.h"
#include "Xaliva_UI_main.h"

static const char *TAG = "cmd_version";

/*
 * Hardware-revision bands on the 12-bit ADC raw reading. Entry n is the
 * exclusive upper bound of revision n+1 (the lower bound is the previous
 * entry's bound, or 0 for rev1). Nominal 0.33 V steps (~436 counts), except
 * rev2/rev3 which are shifted to match what rev3 boards actually read (~780).
 * Anything above the last bound (or negative) is "unknown".
 */
static const int hw_rev_upper[] = {
    436,   /* rev1.0  :    0 -  435 */
    700,   /* rev2.0  :  436 -  699 */
    1308,  /* rev3.0  :  700 - 1307 */
    1744,  /* rev4.0  : 1308 - 1743 */
    2180,  /* rev5.0  : 1744 - 2179 */
    2616,  /* rev6.0  : 2180 - 2615 */
    3052,  /* rev7.0  : 2616 - 3051 */
    3488,  /* rev8.0  : 3052 - 3487 */
    3924,  /* rev9.0  : 3488 - 3923 */
    4096,  /* rev10.0 : 3924 - 4095 */
};
static const char *const hw_rev_name[] = {
    "rev1.0", "rev2.0", "rev3.0", "rev4.0", "rev5.0",
    "rev6.0", "rev7.0", "rev8.0", "rev9.0", "rev10.0",
};

static adc_oneshot_unit_handle_t adc2_handle = NULL;

/* -------------------------------------------------------------------------
 * adc_deinit
 * ---------------------------------------------------------------------- */
void adc_deinit(void)
{
    adc_oneshot_del_unit(adc2_handle);
}

/* -------------------------------------------------------------------------
 * adc_read_raw
 * ---------------------------------------------------------------------- */
void adc_read_raw(int *adc_raw)
{
    ESP_ERROR_CHECK(adc_oneshot_read(adc2_handle, ADC_CHANNEL, adc_raw));
    ESP_LOGD(TAG, "ADC%d Channel[%d] Raw Data: %d", ADC_UNIT_2 + 1, ADC_CHANNEL, *adc_raw);
}

/* -------------------------------------------------------------------------
 * adc_init
 * ---------------------------------------------------------------------- */
void adc_init(void)
{
    adc_oneshot_unit_init_cfg_t init_config =
    {
        .unit_id  = ADC_UNIT_2,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config, &adc2_handle));

    adc_oneshot_chan_cfg_t config =
    {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten    = ADC_ATTEN_DB_11,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc2_handle, ADC_CHANNEL, &config));
}

/* -------------------------------------------------------------------------
 * get_hw_version
 *
 * FIX: replaced bitwise '&' with logical '&&' throughout so that short-
 * circuit evaluation works correctly and the intent is clear.
 * ---------------------------------------------------------------------- */
char *get_hw_version(int *adc_raw)
{
    if (*adc_raw < 0)
        return NULL;

    for (size_t i = 0; i < sizeof(hw_rev_upper) / sizeof(hw_rev_upper[0]); i++)
    {
        if (*adc_raw < hw_rev_upper[i])
            return (char *)hw_rev_name[i];
    }

    return NULL;  /* ADC value out of expected range */
}

/* -------------------------------------------------------------------------
 * get_version
 *
 * FIX: get_hw_version() can return NULL when the ADC reading is out of the
 * defined range.  Passing NULL directly to sprintf/snprintf is undefined
 * behaviour.  The return value is now checked; "unknown" is stored when no
 * revision matches.  snprintf is used instead of sprintf for bounds safety.
 * ---------------------------------------------------------------------- */
void get_version(void)
{
    int         adc_raw = 0;
    const char *hw_ver  = NULL;

    adc_init();
    vTaskDelay(300 / portTICK_PERIOD_MS);
    adc_read_raw(&adc_raw);
    vTaskDelay(300 / portTICK_PERIOD_MS);
    adc_read_raw(&adc_raw);

    hw_ver = get_hw_version(&adc_raw);
    if (hw_ver != NULL) {
        snprintf(event_flags.hw_version, sizeof(event_flags.hw_version), "%s", hw_ver);
    } else {
        snprintf(event_flags.hw_version, sizeof(event_flags.hw_version), "unknown");
        printf("\nHardware Version: ADC=%d — no matching revision\n", adc_raw);
    }

    printf("\nHardware Version: ADC=%d  %s\n", adc_raw, event_flags.hw_version);
    printf("\nFirmware Version: %d.%d\n", FW_MAJOR_VERSION, FW_MINOR_VERSION);
    printf("Firmware Name: %s\n", FW_NAME);

    adc_deinit();
}
