#include "lcdModule.h"

#include <math.h>
#include <errno.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_spiffs.h"
#include "esp_vfs.h"
#include "esp_timer.h"

#include "Xaliva_UI_main.h"
#include "BLE/ble_time_sync.h"
#include "BLE/ble_ota.h"
#include "BLE/ble_logxfer.h"
#include "version/version.h"   /* FW_NAME -- single source for the version string */
#include "bmpfile.h"
#include "decode_png.h"
#include "pngle.h"
#include "st7789.h"
#include "st7789_driver.h"

/* =========================================================
 *          STREAMING PNG DRAW — no full-image buffer
 *
 * Each row is written to the LCD as it is decoded.
 * Peak heap usage: width*2 bytes (640 B) instead of ~115 KB.
 * ========================================================= */
#define _RGB565(r,g,b) (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))

typedef struct {
    TFT_t   *dev;
    uint16_t x_offset;    /* LCD column of image's left edge   */
    uint16_t y_offset;    /* LCD row    of image's top  edge   */
    uint16_t draw_width;  /* number of pixels per row to blit  */
    uint32_t last_y;      /* row currently being filled        */
    bool     first;       /* true until first pixel arrives    */
} png_stream_ctx_t;

static void _png_init_stream(pngle_t *pngle, uint32_t w, uint32_t h)
{
    /* reuse standard init (sets imageWidth/Height, scale_factor, reduction) */
    png_init(pngle, w, h);

    png_stream_ctx_t *ctx = (png_stream_ctx_t *)pngle_get_user_data(pngle);
    if (!ctx) return;
    ctx->draw_width = pngle->imageWidth;
    /* x_offset / y_offset are pre-set by the caller for displayPNG1;
     * for displayPNG they are computed here from centering logic. */
    if (ctx->x_offset == 0xFFFF)
        ctx->x_offset = (pngle->screenWidth  > pngle->imageWidth)  ?
                        (pngle->screenWidth  - pngle->imageWidth)  / 2 : 0;
    if (ctx->y_offset == 0xFFFF)
        ctx->y_offset = (pngle->screenHeight > pngle->imageHeight) ?
                        (pngle->screenHeight - pngle->imageHeight) / 2 : 0;
}

static void _png_draw_stream(pngle_t *pngle, uint32_t x, uint32_t y,
                              uint32_t w, uint32_t h, uint8_t rgba[4])
{
    (void)w; (void)h;
    uint32_t _x = x, _y = y;
    if (pngle->reduction) {
        _x = (uint32_t)(x * pngle->scale_factor);
        _y = (uint32_t)(y * pngle->scale_factor);
    }
    if (_y >= pngle->screenHeight || _x >= pngle->screenWidth) return;

    png_stream_ctx_t *ctx = (png_stream_ctx_t *)pngle_get_user_data(pngle);
    if (!ctx) return;

    /* Row changed → flush previous row to LCD */
    if (!ctx->first && _y != ctx->last_y) {
        lcdDrawMultiPixels(ctx->dev, ctx->x_offset,
                           ctx->last_y + ctx->y_offset,
                           ctx->draw_width, pngle->row_buf);
    }
    ctx->first  = false;
    ctx->last_y = _y;
    pngle->row_buf[_x] = _RGB565(rgba[0], rgba[1], rgba[2]);
}

static void _png_finish_stream(pngle_t *pngle)
{
    png_stream_ctx_t *ctx = (png_stream_ctx_t *)pngle_get_user_data(pngle);
    if (!ctx || ctx->first) return;
    /* Flush the final row */
    lcdDrawMultiPixels(ctx->dev, ctx->x_offset,
                       ctx->last_y + ctx->y_offset,
                       ctx->draw_width, pngle->row_buf);
}

/* =========================================================
 *                      DEFINES
 * ========================================================= */
#define TAG "LCD"

/* =========================================================
 *                  GLOBAL OBJECTS / EXTERNS
 * ========================================================= */
TFT_t dev;

extern struct State *stateidle;
extern uint16_t pass_mode_enable;
extern logging_status log_bootupstatus;

/* =========================================================
 *                      TIMERS
 * ========================================================= */
static TimerHandle_t xLCDTimer = NULL;

/* =========================================================
 *                  FLAGS & STATES
 * ========================================================= */
bool firmware_update_timeout = 0;
volatile bool file_vault_dashboard = 0;
volatile bool file_vault_dashboard_screen = 0;

/* Forward declarations for time-source sub-menu */
static uint8_t timeUpdateMenu(uint8_t execute_once);
static uint8_t dateTimeBLE(uint8_t execute_once);

/* Forward declarations for firmware-source sub-menu */
static uint8_t firmwareSourceMenu(uint8_t execute_once);
static uint8_t firmwareBLE(uint8_t execute_once);
/* firmwareBLE() serves two entry points: Firmware Update > Update Via Bluetooth
 * (OTA service) and File Vault > Transfer (test-log service). The caller sets
 * this before calling firmwareBLE(1). */
static bool fwble_logs_only = false;

bool log_last_cartridge = 0;

button_event_flags button_flags = {0};
display_time displaytime = {0};

/* =========================================================
 *                  FUNCTION PROTOTYPES
 * ========================================================= */
uint8_t settingMainlist(uint8_t execute_once);

/* =========================================================
 *                  DATE / TIME TABLES
 * ========================================================= */
char *month[13] =
{
    "0",
    "January",
    "February",
    "March",
    "April",
    "May",
    "June",
    "July",
    "August",
    "September",
    "October",
    "November",
    "December"
};

char *month_f[13] =
{
    "0",
    "Jan",
    "Feb",
    "Mar",
    "Apr",
    "May",
    "Jun",
    "Jul",
    "Aug",
    "Sep",
    "Oct",
    "Nov",
    "Dec"
};

uint8_t month_x[13] =
{
    0, 109, 106, 116, 122, 125, 123, 123, 113, 98, 109, 101, 101
};

/* =========================================================
 *                  RESULT STRINGS & ICONS
 * ========================================================= */
char *result_name[4] =
{
    "NON-NEGATIVE",
    "NEGATIVE",
    "INVALID",
    "INCOMPLETE"
};

char *result_deselect[5] =
{
    "/fatfs/nonnegative_d.png",
    "/fatfs/negative_d.png",
    "/fatfs/invalid_d.png",
    "/fatfs/incomplete_d.png",
    "/fatfs/abs_d.png"
};

char *result_select[5] =
{
    "/fatfs/nonnegative_s.png",
    "/fatfs/negative_s.png",
    "/fatfs/invalid_s.png",
    "/fatfs/incomplete_s.png",
    "/fatfs/abs_s.png"
};

char *result_transfer[7] =
{
    "/fatfs/nonnegative_fm.png",
    "/fatfs/negative_fm.png",
    "/fatfs/invalid_fm.png",
    "/fatfs/incomplete_fm.png",
    "/fatfs/abs.png",
    "/fatfs/abs_neg.png",
    "/fatfs/abs_pos.png"
};

/* =========================================================
 *                  SETTINGS MENU
 * ========================================================= */
char *setting_menu_select[6] =
{
    "/fatfs/sound_s.png",
    "/fatfs/brightness_s.png",
    "/fatfs/date_time_s.png",
    "/fatfs/software_s.png",
    "/fatfs/support_s.png",
    "/fatfs/poweroff_s.png"
};

char *setting_menu_deselect[6] =
{
    "/fatfs/sound.png",
    "/fatfs/brightness.png",
    "/fatfs/date_time.png",
    "/fatfs/software.png",
    "/fatfs/support.png",
    "/fatfs/poweroff.png"
};

char *setting_menu_name[6] =
{
    "Sound",
    "Brightness",
    "Date & Time",
    "About Xaliva Device",
    "Support",
    "Power Off"
};

/* =========================================================
 *              SETTINGS STATE & VERSION
 * ========================================================= */
char setting_state[6][10] = {0};
char local_version[50] = {0};

/*
 * Backlight and buzzer initialization function
 */
void Backlit_init(void)
{
	/* -------- LEDC Timer Configuration -------- */
    ledc_timer_config_t ledc_timer = {
        .speed_mode       = LEDC_MODE,
        .timer_num        = LEDC_TIMER,
        .duty_resolution  = LEDC_DUTY_RES,
        .freq_hz          = LEDC_FREQUENCY,  // Set output frequency at 4 kHz
        .clk_cfg          = LEDC_AUTO_CLK
    };
    ESP_ERROR_CHECK(ledc_timer_config(&ledc_timer));

    /* -------- LEDC Channel Configuration (Backlight) -------- */
    ledc_channel_config_t ledc_channel = {
        .speed_mode     = LEDC_MODE,
        .channel        = LEDC_CHANNEL,
        .timer_sel      = LEDC_TIMER,
        .intr_type      = LEDC_INTR_DISABLE,
        .gpio_num       = LEDC_OUTPUT_IO,
        .duty           = LEDC_DUTY_HIGH, // Set duty to 0%
        .hpoint         = 0
    };
    /* -------- LEDC Channel Configuration (Buzzer) -------- */
    ledc_channel_config_t ledc_channel_1 = {
        .speed_mode     = LEDC_MODE,
        .channel        = LEDC_CHANNEL1,
        .timer_sel      = LEDC_TIMER,
        .intr_type      = LEDC_INTR_DISABLE,
        .gpio_num       = LEDC_OUTPUT_IO_BUZZ,
        .duty           = 0, // Set duty to 0%
        .hpoint         = 0
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ledc_channel));
    ESP_ERROR_CHECK(ledc_channel_config(&ledc_channel_1));
}

/**
 * @brief Set LCD brightness level
 *
 * @param level Brightness level
 *              1 = Low
 *              2 = Medium
 *              3 = High
 */
void set_brightness(uint8_t level )
{
	if(level == 1)// LOW
	{
		ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, LEDC_DUTY_LOW);
		ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
	}
	else if(level == 2) // Med
	{
		ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, LEDC_DUTY_MED);
		ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
	}
	else if(level == 3)// high
	{
		ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, LEDC_DUTY_HIGH);
		ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
	}
}
/******************************************************************************/
/**
 * @brief This will display PNG image to the LCD screen
 *
 * @param dev    pointer to the TFT_t handle
 *
 * @param file   pointer to imagefile
 *
 * @param width  Image width
 *
 * @param height Image heightlcd
 *
 * @return ESP_OK if success else ESP_FAIL
 */
/******************************************************************************/
uint8_t displayPNG(TFT_t * dev, char * file, uint16_t width, uint16_t height)
{
	// open PNG file
	FILE* fp = fopen(file, "rb");
	if (fp == NULL)
	{
		/* fopen() returns NULL for more than just "file doesn't exist" --
		 * e.g. a FATFS lock-acquisition timeout (CONFIG_FATFS_TIMEOUT_MS)
		 * under heavy contention from another task also hitting /fatfs
		 * also lands here. Log errno so a real missing file (ENOENT) can
		 * be told apart from a transient open failure under load. */
		ESP_LOGE(__FUNCTION__, "fopen failed [%s]: errno=%d (%s)", file, errno, strerror(errno));
		return ESP_FAIL;
	}

	char buf[1024];
	size_t remain = 0;
	int len;

	pngle_t *pngle = pngle_new(width, height);

	if (pngle == NULL)
	{
		fclose(fp);
		return ESP_FAIL;
	}
	/* Streaming: rows go to LCD as they are decoded — no full-image buffer */
	png_stream_ctx_t stream_ctx = {
		.dev      = dev,
		.x_offset = 0xFFFF,  /* sentinel → compute from centering in _png_init_stream */
		.y_offset = 0xFFFF,
		.last_y   = 0,
		.first    = true,
	};
	pngle_set_user_data(pngle, &stream_ctx);
	pngle_set_init_callback(pngle, _png_init_stream);
	pngle_set_draw_callback(pngle, _png_draw_stream);
	pngle_set_done_callback(pngle, _png_finish_stream);
	pngle_set_display_gamma(pngle, 2.2);

	while (!feof(fp))
	{
		if (remain >= sizeof(buf))
		{
			ESP_LOGD(__FUNCTION__, "Buffer exceeded");
			fclose(fp);
			pngle_destroy(pngle, width, height);
			return ESP_FAIL;
		}

		len = fread(buf + remain, 1, sizeof(buf) - remain, fp);
		if (len <= 0) break;

		int fed = pngle_feed(pngle, buf, remain + len);
		if (fed < 0)
		{
			ESP_LOGD(__FUNCTION__, "ERROR; %s", pngle_error(pngle));
			fclose(fp);
			pngle_destroy(pngle, width, height);
			return ESP_FAIL;
		}

		remain = remain + len - fed;
		if (remain > 0) memmove(buf, buf + fed, remain);

		/* Yield every chunk: fread() hits the same SPI flash chip that
		 * esp_ota_write() may be writing to concurrently on the other
		 * core (flash ops briefly pause both cores' caches), and the
		 * per-scanline SPI draw callback adds more time on top. Without
		 * an explicit yield here this loop can run long enough to
		 * starve the idle task and trip the task watchdog. */
		vTaskDelay(1);
	}

	fclose(fp);
	pngle_destroy(pngle, width, height);
	return ESP_OK;
}

/******************************************************************************/
/**
 * @brief Display PNG image on LCD at custom position
 */
/******************************************************************************/
uint8_t displayPNG1(TFT_t * dev, char * file, uint16_t width, uint16_t height,uint16_t _cc,uint16_t _rr)
{
	// open PNG file
	FILE* fp = fopen(file, "rb");
	if (fp == NULL)
	{
		/* fopen() returns NULL for more than just "file doesn't exist" --
		 * e.g. a FATFS lock-acquisition timeout (CONFIG_FATFS_TIMEOUT_MS)
		 * under heavy contention from another task also hitting /fatfs
		 * also lands here. Log errno so a real missing file (ENOENT) can
		 * be told apart from a transient open failure under load. */
		ESP_LOGE(__FUNCTION__, "fopen failed [%s]: errno=%d (%s)", file, errno, strerror(errno));
		return ESP_FAIL;
	}

	char buf[1024];
	size_t remain = 0;
	int len;

	pngle_t *pngle = pngle_new(width, height);

	if(pngle == NULL)
	{
		fclose(fp);
		return ESP_FAIL;
	}
	/* Streaming: _cc/_rr are explicit LCD offsets (no centering needed) */
	png_stream_ctx_t stream_ctx1 = {
		.dev      = dev,
		.x_offset = _cc,
		.y_offset = _rr,
		.last_y   = 0,
		.first    = true,
	};
	pngle_set_user_data(pngle, &stream_ctx1);
	pngle_set_init_callback(pngle, _png_init_stream);
	pngle_set_draw_callback(pngle, _png_draw_stream);
	pngle_set_done_callback(pngle, _png_finish_stream);
	pngle_set_display_gamma(pngle, 2.2);

	while (!feof(fp))
	{
		if (remain >= sizeof(buf))
		{
			ESP_LOGD(__FUNCTION__, "Buffer exceeded");
			fclose(fp);
			pngle_destroy(pngle, width, height);
			return ESP_FAIL;
		}

		len = fread(buf + remain, 1, sizeof(buf) - remain, fp);
		if (len <= 0) break;

		int fed = pngle_feed(pngle, buf, remain + len);
		if (fed < 0)
		{
			ESP_LOGD(__FUNCTION__, "ERROR; %s", pngle_error(pngle));
			fclose(fp);
			pngle_destroy(pngle, width, height);
			return ESP_FAIL;
		}

		remain = remain + len - fed;
		if (remain > 0) memmove(buf, buf + fed, remain);

		/* Yield every chunk: fread() hits the same SPI flash chip that
		 * esp_ota_write() may be writing to concurrently on the other
		 * core (flash ops briefly pause both cores' caches), and the
		 * per-scanline SPI draw callback adds more time on top. Without
		 * an explicit yield here this loop can run long enough to
		 * starve the idle task and trip the task watchdog. */
		vTaskDelay(1);
	}

	fclose(fp);
	pngle_destroy(pngle, width, height);
	return ESP_OK;
}

/**
 * @brief Initialize LCD
 *
 * @return ESP_OK on success, ESP_FAIL on failure
 */
int8_t lcd_init()
{
	if(spi_master_init(&dev, LCD_MOSI,LCD_MISO, LCD_SCK, LCD_CS, LCD_DC, LCD_RESET, LCD_BKL) != ESP_OK)
	{
		printf("Failed to initialise the SPI bus for LCD \n");
		return ESP_FAIL;
	}
	lcdInit(&dev,LCD_HEIGHT,  LCD_WIDTH, LCD_OFFSETX, LCD_OFFSETY);
	ST7789_rotation(&dev,4);
	lcdInversionOff(&dev);
//	lcdFillScreen(&dev,ST7789_COLOR_BLACK);
//	vTaskDelay(100/portTICK_PERIOD_MS);
//	Backlit_init();
//	set_brightness(2);
	return ESP_OK;
}

/**
 * @brief This will update the battery percentage on shutdown screen in LCD
 *
 * @return void
 */
void update_charging()
{
	char temp[20]={0};
	static uint8_t battery_last=0,last_image=0;
	if(Battery_CHG==1 || Input_Voltage >= (float)4.5)
	{
		if(battery_last!= battery_per || battery_per ==0)
		{
			battery_last = battery_per;

			 int curr_image = (battery_per <= 20) ? 20 :
					 	 (battery_per <= 40) ? 40 :
						 (battery_per <= 60) ? 60 :
						 (battery_per <= 80) ? 80 : 100;
			 if (curr_image != last_image)
			 {
				 char path[32];
				 snprintf(path, sizeof(path), "/fatfs/%d.png", curr_image);
				 if (displayPNG(&dev, path, LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
				 {
					 printf("\n LCD Image Load Failed: %s \n", path);
				 }
				 last_image = curr_image;
				 if(event_flags.Fatal_error==1)
				 {
					 displayPNG1(&dev, (char *)"/fatfs/fatal_s.png", LCD_HEIGHT, LCD_WIDTH,282,10);
					 displayStringBold_15(&dev,120,195,"Device Error!",ST7789_COLOR_WHITE,ST7789_COLOR_BLACK);
					 displayStringBold_15(&dev,20,215,"Please Contact Support to Return Device",ST7789_COLOR_WHITE,ST7789_COLOR_BLACK);
				 }
			 }
			 lcdDrawFillRect(&dev, 130, 150, 200, 170, ST7789_COLOR_BLACK);
			 sprintf(temp, "%d %%", battery_per >= 5 ? battery_per : 0);
			 displayStringBold(&dev, 140, 150, temp, ST7789_COLOR_WHITE, ST7789_COLOR_BLACK);

		}
	}
}
/**
 * @brief This will splash battery charging screen in LCD on usb plug in
 *
 * @return void
 */
void charging_enable()
{
	char temp[20]={0};
	if(Battery_CHG==1 || Input_Voltage >= (float)4.5)
	{

		 int curr_image = (battery_per <= 20) ? 20 :
				 	 	  (battery_per <= 40) ? 40 :
						  (battery_per <= 60) ? 60 :
						  (battery_per <= 80) ? 80 : 100;

		 char path[32];
		 snprintf(path, sizeof(path), "/fatfs/%d.png", curr_image);
		 if (displayPNG(&dev, path, LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
		 {
			 printf("\n LCD Image Load Failed: %s \n", path);
		 }
		lcdDrawFillRect(&dev,130,150,180,170,ST7789_COLOR_BLACK);
		if(battery_per>=5)
			sprintf(temp,"%d %%",battery_per);
		else
			sprintf(temp,"0 %%");
		displayStringBold(&dev,140,150,temp,ST7789_COLOR_WHITE,ST7789_COLOR_BLACK);
//		update_charging();
		event_flags.Device_turn=1;
		event_flags.wakeup=0;
		event_flags.bootup_event=0;
		if(event_flags.Fatal_error==1)
		{
			displayPNG1(&dev, (char *)"/fatfs/fatal_s.png", LCD_HEIGHT, LCD_WIDTH,282,10);
			displayStringBold_15(&dev,120,195,"Device Error!",ST7789_COLOR_WHITE,ST7789_COLOR_BLACK);
			displayStringBold_15(&dev,20,215,"Please Contact Support to Return Device",ST7789_COLOR_WHITE,ST7789_COLOR_BLACK);
		}
	}
	if(battery_per <=15 && Battery_CHG==0)
	{
		if(displayPNG(&dev, (char *)"/fatfs/unplugged.png", LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
		{
			printf("\n LCD Image Test Failed \n");
		}
		sprintf(temp,"%d %%",battery_per);
		event_flags.Device_turn=1;
		event_flags.wakeup=0;
		event_flags.unplugged_screen = 1;
	}
}
/**
 * @brief This will splash when device boot in two sequence screen in LCD
 *
 * @return void
 */
void bootscreen()
{
	if(displayPNG(&dev, (char *)"/fatfs/splash_1.png", LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
			{
				printf("\n LCD Image Test Failed \n");
			}
}
/**
 * @brief This will display remove cartridge screen in LCD when cartridge inserted during booting sequence
 *
 * @return void
 */
void remove_cartridge()
{
	lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
	displayPNG1(&dev, (char *)"/fatfs/logo.png",LCD_HEIGHT, LCD_WIDTH,130,5);
	displayPNG1(&dev, (char *)"/fatfs/battery.png",LCD_HEIGHT, LCD_WIDTH,10,5);
	//		displayTimeBattery(&dev);
	updatetimeon_Display();
	if( displayPNG1(&dev, (char *)"/fatfs/cartridge_remove.png", LCD_HEIGHT, LCD_WIDTH,114,73)!= ESP_OK)
	{
		printf("\n LCD Image Test Failed \n");
	}
	displayStringBold(&dev,90,138 ,"Remove Cartridge & ",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	displayStringBold(&dev,110,158 ,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

}
/**
 * @brief This will display shutdown screen when cartridge is not remove
 *
 * @return void
 */
void shutdown_screen_appear_cartridge()
{
	lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
	displayPNG1(&dev, (char *)"/fatfs/shutdown.png",LCD_HEIGHT, LCD_WIDTH,128,38);
	displayStringBold(&dev,59,120,"Please Remove Cartridge",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	displayStringRegular(&dev,80,160,"Click OK to Power Off",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT, LCD_WIDTH,135,194);
	Count_clear=1;
}
/**
 * @brief This will display shutdown screen no user activity
 *
 * @return void
 */
void shutdown_screen_appear()
{
	lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
	displayPNG1(&dev, (char *)"/fatfs/shutdown.png", LCD_HEIGHT, LCD_WIDTH,128,40);
	displayStringBold(&dev,118,115,"Power Off",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	displayStringBold(&dev,106,135,"Are You Sure?",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	displayStringRegular(&dev,104,163,"Click OK to Turn Off",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	displayPNG1(&dev, (char *)"/fatfs/ok_s.png", LCD_HEIGHT, LCD_WIDTH,138,194);
	Count_clear=1;
}
/**
 * @brief This will display power on self test fail
 *
 * @return void
 */
void selftest_fail()
{
	if(displayPNG(&dev, (char *)"/fatfs/selftestfail.png", LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
	{
		printf("\n LCD Image Test Failed \n");
	}
}
/**
 * @brief Run time error
 *
 * @return void
 */
void runtime_error()
{
	if(displayPNG(&dev, (char *)"/fatfs/U_Error.png", LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
	{
		printf("\n LCD Image Test Failed \n");
	}
}
/**
 * @brief This will display Fatal error
 *
 * @return void
 */
void fatal_errror()
{
	if(displayPNG(&dev, (char *)"/fatfs/fatal_error.png", LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
	{
		printf("\n LCD Image Test Failed \n");
	}
}
/**
 * @brief This will display splash screen
 *
 * @return void
 */
void splashScreen()
{
	char temp[20]={0};

	if(Battery_CHG==1 || battery_per < 15 || Input_Voltage >= (float)4.7)
	{
		charging_enable();
	}
	else
	{
		if(displayPNG(&dev, (char *)"/fatfs/splash_1.png", LCD_HEIGHT, LCD_WIDTH) != ESP_OK)
		{
			printf("\n LCD Image Test Failed \n");
		}
		event_flags.bootup_event=1;
	}
//	gpio_set_level(LEDC_OUTPUT_IO_BUZZ,0);
	Backlit_init();
	set_brightness(event_flags.brightness_level);
//	gpio_set_level(LEDC_OUTPUT_IO_BUZZ,0);
//	update_charging();
}
/**
 * @brief This will clean the Struct status data d
 *
 * @return void
 */
void clean_struct()
{
	Event_data.ACK         = 0;
	Event_data.pending     = 0;
	Event_data.NAK         = 0;
	Event_data.RTC         = 0;
	Event_data.Status_data = 0;
	Event_data.blister_1   = 0;
	Event_data.blister_2   = 0;
	Event_data.valve       = 0;
	Event_data.cartridge   = 0;
	last_response_cmd      = 0;
}
/**
 * @brief This will clean display before going to shutdown
 *
 * @return void
 */
void cleardisplay()
{
	lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_BLACK);
}
void clearmaindisplay()
{
	lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_BLACK);
}
/**
 * @brief This will display progress bar for firmware update
 *
 * @return void
 */
void firmware_progress(uint8_t no)
{
	switch(no)
	{
		case 1:
			displayPNG1(&dev, (char *)"/fatfs/progress-1.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"10 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 2:
			displayPNG1(&dev, (char *)"/fatfs/progress-3.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"20 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 3:
			displayPNG1(&dev, (char *)"/fatfs/progress-5.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"30 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 4:
			displayPNG1(&dev, (char *)"/fatfs/progress-7.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"40 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 5:
			displayPNG1(&dev, (char *)"/fatfs/progress-9.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"50 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 6:
			displayPNG1(&dev, (char *)"/fatfs/progress-11.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"60 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 7:
			displayPNG1(&dev, (char *)"/fatfs/progress-12.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"70 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 8:
			displayPNG1(&dev, (char *)"/fatfs/progress-13.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"80 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 9:
			displayPNG1(&dev, (char *)"/fatfs/progress-15.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"90 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		case 10:
			displayPNG1(&dev, (char *)"/fatfs/progress-16.png", 320,240,27,170);
			lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
			displayStringBold(&dev,140,192,"100 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			break;
		default:
			break;

	}
}
/**
 * @brief update time on display
 *
 * @return void
 */
void updatetimeon_Display()
{
	displayTimeBattery(&dev);
	if(Battery_CHG || Input_Voltage >= (float)4.8)
	{
			if(battery_per<=20)
				displayPNG1(&dev, (char *)"/fatfs/red.png", LCD_HEIGHT, LCD_WIDTH,14,9);
			else if(battery_per<=40)
				displayPNG1(&dev, (char *)"/fatfs/orange.png", LCD_HEIGHT, LCD_WIDTH,15,9);
			else if(battery_per<60)
				displayPNG1(&dev, (char *)"/fatfs/green.png", LCD_HEIGHT, LCD_WIDTH,17,9);
			else if(battery_per<80)
				displayPNG1(&dev, (char *)"/fatfs/green.png", LCD_HEIGHT, LCD_WIDTH,20,9);
			else if(battery_per<99)
				displayPNG1(&dev, (char *)"/fatfs/green.png", LCD_HEIGHT, LCD_WIDTH,20,9);
			else
				displayPNG1(&dev, (char *)"/fatfs/green.png", LCD_HEIGHT, LCD_WIDTH,20,9);

	}

}

void updatetemperature_Display()
{
//	displayTemperature(&dev);

}
/**
 * @brief  This will update First row in Setting
 *
 * @param  mode   decide the row is selectecd or deselected
 *
 * @param  icon   Menu Icon  Sound,brightness, etc
 *
 * @param name  Menu name Sound,brightness etc
 *
 * @param modename On/Off High/Med/Low etc
 *
 * @param icon_mode On/off High/med/low
 *
 * @return void
 */
void updateRow_1(uint8_t mode,char *icon,char *name,char *modename,char *icon_mode)
{
	char *png_path = NULL;
	int text_x = 217;
	int img_x = 245;
	int img_y = 72;
	uint16_t bg_color = (mode == 1) ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE;
	uint16_t text_color = (mode == 1) ? ST7789_COLOR_WHITE : ST7789_COLOR_BLACK;
	lcdDrawFillRect(&dev, 0, 68, 290, 104, bg_color);
    displayStringBold(&dev, 57, 76, name, text_color, bg_color);
    if (strstr(modename, "Hig")) {
    	png_path = (mode == 1) ? "/fatfs/high_s.png" : "/fatfs/high.png";
    	text_x = 196;
    	img_x = (mode == 1) ? 236 : 237;
    	img_y = (mode == 1) ? 74 : 77;
    } else if (strstr(modename, "Me")) {
    	png_path = (mode == 1) ? "/fatfs/med_s.png" : "/fatfs/med.png";
    	text_x = 196;
    	img_x = (mode == 1) ? 236 : 237;
    	img_y = (mode == 1) ? 74 : 77;
    } else if (strstr(modename, "Lo")) {
    	png_path = (mode == 1) ? "/fatfs/low_s.png" : "/fatfs/low.png";
    	text_x = 196;
    	img_x = (mode == 1) ? 236 : 237;
    	img_y = (mode == 1) ? 74 : 77;
    } else if (strstr(modename, "On")) {
    	png_path = (mode == 1) ? "/fatfs/on_s.png" : "/fatfs/on.png";
    } else if (strstr(modename, "Off")) {
    	png_path = (mode == 1) ? "/fatfs/off_s.png" : "/fatfs/off.png";
    } else {
    	// Custom icon if provided
    	if (icon_mode != NULL) {
    		png_path = NULL;
    	}
    }
    // Display modename text
    displayStringBold(&dev, text_x, 76, modename, text_color, bg_color);
    // Display mode icon
    if (png_path != NULL) {
    	displayPNG1(&dev, png_path, LCD_HEIGHT, LCD_WIDTH, img_x, img_y);
    }
    // Display icon on the left
    displayPNG1(&dev, icon, LCD_HEIGHT, LCD_WIDTH, 10, 73);
//	if(mode==1)
//	{
//		printf("1\n");
//		lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_CELEBLUE);
//		printf("2\n");
//		displayStringBold(&dev,57,76,name,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
//		if (strstr(modename,"Hig") ||strstr(modename,"Me") || strstr(modename,"Lo") )
//		{
//			displayStringBold(&dev,196,76,modename,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
////			displayStringBold(&dev, icon_mode, LCD_WIDTH, LCD_HEIGHT,236,74);
//			if(strstr(modename,"Hig"))
//				displayPNG1(&dev,"/fatfs/high_s.png",LCD_HEIGHT,  LCD_WIDTH,236,74);
//			else if(strstr(modename,"Me"))
//				displayPNG1(&dev,"/fatfs/med_s.png",LCD_HEIGHT,  LCD_WIDTH,236,74);
//			else if(strstr(modename,"Lo"))
//				displayPNG1(&dev,"/fatfs/low_s.png",LCD_HEIGHT,  LCD_WIDTH,236,74);
//		}
//		else if(strstr(modename,"On") ||strstr(modename,"Off"))
//		{
//			displayStringBold(&dev,217,76,modename,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
//			if(strstr(modename,"On"))
//				displayPNG1(&dev,"/fatfs/on_s.png",LCD_HEIGHT,  LCD_WIDTH,245,72);
//			else
//				displayPNG1(&dev,"/fatfs/off_s.png",LCD_HEIGHT,  LCD_WIDTH,245,72);
//		}
//		else
//		{
//			displayStringBold(&dev,217,76,modename,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
//
//		}
//		printf("3\n");
//	}
//	else
//	{
//		lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
//		displayStringBold(&dev,57,76,name,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//		if (strstr(modename,"Hig") ||strstr(modename,"Me") || strstr(modename,"Lo") )
//		{
//			displayStringBold(&dev,196,76,modename,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			if(strstr(modename,"Hig"))
//				displayPNG1(&dev,"/fatfs/high.png",LCD_HEIGHT,  LCD_WIDTH,237,77);
//			else if(strstr(modename,"Me"))
//				displayPNG1(&dev,"/fatfs/med.png",LCD_HEIGHT,  LCD_WIDTH,237,77);
//			else if(strstr(modename,"Lo"))
//				displayPNG1(&dev,"/fatfs/low.png",LCD_HEIGHT,  LCD_WIDTH,237,77);
//		}
//		else if(strstr(modename,"On") ||strstr(modename,"Off"))
//		{
//			displayStringBold(&dev,217,76,modename,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			if(strstr(modename,"On"))
//				displayPNG1(&dev,"/fatfs/on.png",LCD_HEIGHT,  LCD_WIDTH,245,72);
//			else
//				displayPNG1(&dev,"/fatfs/off.png",LCD_HEIGHT,  LCD_WIDTH,245,72);
//		}
//		else
//		{
//			displayStringBold(&dev,217,76,modename,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, icon_mode,LCD_HEIGHT,  LCD_WIDTH,245,72);
//		}
//	}
//	displayPNG1(&dev, icon,LCD_HEIGHT,  LCD_WIDTH,10,73);
}
/**
 * @brief  This will update second row in Setting
 *
 * @param  mode   decide the row is selectecd or deselected
 *
 * @param  icon   Menu Icon  Sound,brightness, etc
 *
 * @parma  name  Menu name Sound,brightness etc
 *
 * @param modename On/Off High/Med/Low etc
 *
 * @param icon_mode On/off High/med/low
 *
 * @return void
 */
void updateRow_2(uint8_t mode,char *icon,char *name,char *modename,char *icon_mode)
{
    uint16_t bg_color   = (mode == 1) ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE;
    uint16_t text_color = (mode == 1) ? ST7789_COLOR_WHITE    : ST7789_COLOR_BLACK;

    // Base Y positions
    int row_y_start = 108;
    int row_y_end   = 144;
    int name_y      = 115;
    int modename_y  = 115;
    int icon_y      = 113;
    int modetext_x  = 215;
    int modeicon_x  = 245;
    int modeicon_y  = 110;

    // Adjustments for special modes
    int modeicon_x_alt = (mode == 1) ? 236 : 237;
    int modeicon_y_alt = (mode == 1) ? 114 : 117;
    int modetext_x_alt = (mode == 1) ? 196 : 198;

    // Background fill
    lcdDrawFillRect(&dev, 0, row_y_start, 290, row_y_end, bg_color);

    // Draw name
    displayStringBold(&dev, 57, name_y, name, text_color, bg_color);

    // Handle mode-dependent icon + label
    if (strstr(modename, "Hig") || strstr(modename, "Me") || strstr(modename, "Lo")) {
        displayStringBold(&dev, modetext_x_alt, modename_y, modename, text_color, bg_color);

        if (strstr(modename, "Hig")) {
            displayPNG1(&dev, mode == 1 ? "/fatfs/high_s.png" : "/fatfs/high.png", LCD_HEIGHT, LCD_WIDTH, modeicon_x_alt, modeicon_y_alt);
        } else if (strstr(modename, "Me")) {
            displayPNG1(&dev, mode == 1 ? "/fatfs/med_s.png"  : "/fatfs/med.png",  LCD_HEIGHT, LCD_WIDTH, modeicon_x_alt, modeicon_y_alt);
        } else if (strstr(modename, "Lo")) {
            displayPNG1(&dev, mode == 1 ? "/fatfs/low_s.png"  : "/fatfs/low.png",  LCD_HEIGHT, LCD_WIDTH, modeicon_x_alt, modeicon_y_alt);
        }

    } else if (strstr(modename, "On") || strstr(modename, "Off")) {
        // Slight y-offset if mistakenly used previous Row1's y values
        displayStringBold(&dev, 215, 115, modename, text_color, bg_color);

        if (strstr(modename, "On")) {
            displayPNG1(&dev, mode == 1 ? "/fatfs/on_s.png" : "/fatfs/on.png", LCD_HEIGHT, LCD_WIDTH, 245, 110);
        } else {
            displayPNG1(&dev, mode == 1 ? "/fatfs/off_s.png" : "/fatfs/off.png", LCD_HEIGHT, LCD_WIDTH, 245, 110);
        }

    } else {
        // Custom mode name and icon
        displayStringBold(&dev, modetext_x, modename_y, modename, text_color, bg_color);
//        if(icon_mode!=NULL)
//        	displayPNG1(&dev, icon_mode, LCD_HEIGHT, LCD_WIDTH, modeicon_x, modeicon_y);
    }

    // Always draw the row icon on the left
    displayPNG1(&dev, icon, LCD_HEIGHT, LCD_WIDTH, 10, icon_y);
}
/**
 * @brief  This will update Third row in Setting
 *
 * @param  mode   decide the row is selectecd or deselected
 *
 * @param  icon   Menu Icon  Sound,brightness, etc
 *
 * @parma  name  Menu name Sound,brightness etc
 *
 * @param modename On/Off High/Med/Low etc
 *
 * @param icon_mode On/off High/med/low
 *
 * @return void
 */
void updateRow_3(uint8_t mode,char *icon,char *name,char *modename,char *icon_mode)
{
	uint16_t bg_color   = (mode == 1) ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE;
	uint16_t text_color = (mode == 1) ? ST7789_COLOR_WHITE    : ST7789_COLOR_BLACK;

	// Draw background
	lcdDrawFillRect(&dev, 0, 148, 290, 184, bg_color);

	// Draw name and mode name
	displayStringBold(&dev, 57, 155, name, text_color, bg_color);
	displayStringBold(&dev, 215, 155, modename, text_color, bg_color);

	// Adjust icon X position depending on name
	int icon_x = (strstr(name, "Power") != NULL) ? 8 : 10;

	// Draw icon
	displayPNG1(&dev, icon, LCD_HEIGHT, LCD_WIDTH, icon_x, 153);

//	if(mode==1)
//	{
//		lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_CELEBLUE);
//		displayStringBold(&dev,57,155,name,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
//		displayStringBold(&dev,215,155,modename,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
//	}
//	else
//	{
//		lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_WHITE);
//		displayStringBold(&dev,57,155,name,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//		displayStringBold(&dev,215,155,modename,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//	}
//	if(strstr(name,"Power"))
//		displayPNG1(&dev, icon,LCD_HEIGHT,  LCD_WIDTH,8,153);
//	else
//		displayPNG1(&dev, icon,LCD_HEIGHT,  LCD_WIDTH,10,153);
}
/**
 * @brief  This will open datetime menu to set time in detail
 *
 *
 * @return void
 */

/**
 * @brief  This will open software menu in detail
 *
 *
 * @return void
 */
void firmware_update()
{
	lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
	displayStringBold(&dev,90,33,"Firmware Update",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	lcdDrawFillRect(&dev,0,65,290,67,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_CELEBLUE);
	displayPNG1(&dev,"/fatfs/support_s.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
	displayStringBold(&dev,57,76, "Check for Update",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
	lcdDrawFillRect(&dev,0,105,290,107,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
	displayPNG1(&dev,"/fatfs/restore.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
	displayStringBold(&dev,57,115,"Restore Factory Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	lcdDrawFillRect(&dev,0,144,290,146,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_WHITE);
	lcdDrawFillRect(&dev,0,183,290,185,ST7789_COLOR_LGRAY);
	displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
	displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
	displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
	displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
}

/**
 * @brief  This will open support menu in detail
 *
 *
 * @return void
 */

/**
 * @brief  This will update First row of FileVault
 *
 * @param  mode Row is selected or not.
 *
 * @param  id  test id
 *
 * @param  Result  test result Detected,notdetected,incomplete,invalid
 *
 * @return void
 */

void UpdateRow1(uint8_t mode ,uint16_t id,uint8_t result)
{
	char label[50]={0};
	char id_search[20]={0};
	char result_abs[20]={0};
	sprintf(label, "Test #%05d", id);
	sprintf(id_search, "ID%d", id);
	uint8_t actual_result = 3;  // Default to INCOMPLETE

	char *entry = strstr(Log_track, id_search);
	if (entry) {
		char *res_str = strstr(entry, ",") + 1;
		strncpy(result_abs,res_str,strstr(res_str,",")-res_str);
		printf("result=%s\n",result_abs);
		if (strlen(result_abs)<=2)
		{
			actual_result = atoi(res_str);
			if (actual_result > 3) actual_result = 3;
		}
		else
		{
			if(strstr(result_abs,"|"))
			{
//				sprintf(temp,"%c",result_abs[0]);
				actual_result = atoi(result_abs);
				printf("actual = %d\n",actual_result);
			}
			else
				actual_result=4;
		}
	}
	// Determine colors and icons based on mode
	uint16_t bg_color = (mode == 1) ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE;
	uint16_t text_color = (mode == 1) ? ST7789_COLOR_WHITE : ST7789_COLOR_BLACK;
	char **icon_array = (mode == 1) ? result_select : result_deselect;

	lcdDrawFillRect(&dev, 0, 68, 290, 104, bg_color);
	displayStringBold(&dev, 45, 76, label, text_color, bg_color);
	if(actual_result<4)
		displayStringBold(&dev, 165, 76, result_name[actual_result], text_color, bg_color);
	else
	{
		sprintf(label,"ABS: %s",result_abs);
		displayStringBold(&dev, 165, 76, label, text_color, bg_color);
	}
	displayPNG1(&dev, icon_array[actual_result], LCD_HEIGHT, LCD_WIDTH, 5, 72 + (mode == 1 ? 1 : 0));
}
/**
 * @brief  This will update Second row of FileVault
 *
 * @brief  mode Row is selected or not.
 *
 * @brief  id  test id
 *
 * @brief  Result  test result Detected,notdetected,incomplete,invalid
 *
 * @return void
 */
void UpdateRow2(uint8_t mode ,uint16_t id,uint8_t result)
{
	char label[50];
	char id_search[20];
	char result_abs[20]={0};
	sprintf(label, "Test #%05d", id);
	sprintf(id_search, "ID%d", id);

	uint8_t actual_result = 3;  // Default to INCOMPLETE

	char *entry = strstr(Log_track, id_search);
	if (entry) {
		char *res_str = strstr(entry, ",") + 1;
		strncpy(result_abs,res_str,strstr(res_str,",")-res_str);
		printf("result=%s\n",result_abs);
		if (strlen(result_abs)<=2)
		{
			actual_result = atoi(res_str);
			if (actual_result > 3) actual_result = 3;
		}
		else
		{
			if(strstr(result_abs,"|"))
			{
				actual_result = atoi(result_abs);
			}
			else
				actual_result=4;
		}
	}
	// Visual parameters based on mode
	uint16_t bg_color = (mode == 1) ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE;
	uint16_t text_color = (mode == 1) ? ST7789_COLOR_WHITE : ST7789_COLOR_BLACK;
	char **icon_array = (mode == 1) ? result_select : result_deselect;

	// Draw row 2 (y = 108 to 144)
	lcdDrawFillRect(&dev, 0, 108, 290, 144, bg_color);
	displayStringBold(&dev, 45, 115, label, text_color, bg_color);
	if(actual_result<4)
		displayStringBold(&dev, 165, 115, result_name[actual_result], text_color, bg_color);
	else
	{
		sprintf(label,"ABS: %s",result_abs);
		displayStringBold(&dev, 165, 115, label, text_color, bg_color);
	}
	displayPNG1(&dev, icon_array[actual_result], LCD_HEIGHT, LCD_WIDTH, 5, 110 + (mode == 1 ? 2 : 0));
}
/**
 * @brief  This will update third row of FileVault
 *
 * @param  mode Row is selected or not.
 *
 * @param  id  test id
 *
 * @param  Result  test result Detected,notdetected,incomplete,invalid
 *
 * @return void
 */
void UpdateRow3(uint8_t mode ,uint16_t id,uint8_t result)
{
	char label[50];
	char id_search[20];
	char result_abs[20]={0};
	sprintf(label, "Test #%05d", id);
	sprintf(id_search, "ID%d", id);
	uint8_t actual_result = 3;  // Default to INCOMPLETE

	char *entry = strstr(Log_track, id_search);
	if (entry) {
		char *res_str = strstr(entry, ",") + 1;
		strncpy(result_abs,res_str,strstr(res_str,",")-res_str);
		printf("result=%s\n",result_abs);
		if (strlen(result_abs)<=2)
		{
			actual_result = atoi(res_str);
			if (actual_result > 3) actual_result = 3;
		}
		else
		{
			if(strstr(result_abs,"|"))
			{
				actual_result = atoi(result_abs);
			}
			else
				actual_result=4;
		}
	}
		// Visual parameters based on mode
	uint16_t bg_color = (mode == 1) ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE;
	uint16_t text_color = (mode == 1) ? ST7789_COLOR_WHITE : ST7789_COLOR_BLACK;
	char **icon_array = (mode == 1) ? result_select : result_deselect;

	// Draw row 2 (y = 108 to 144)
	lcdDrawFillRect(&dev, 0, 148, 290, 184, bg_color);
	displayStringBold(&dev, 45, 155, label, text_color, bg_color);
	if(actual_result<4)
		displayStringBold(&dev, 165, 155, result_name[actual_result], text_color, bg_color);
	else
	{
		sprintf(label,"ABS: %s",result_abs);
		displayStringBold(&dev, 165, 155, label, text_color, bg_color);
	}
	displayPNG1(&dev, icon_array[actual_result], LCD_HEIGHT, LCD_WIDTH, 5, 150 + (mode == 1 ? 2 : 0));
}


/**
 * @brief  This will update Main Screen according user select option
 *		   To select Runtest UP button
 *		   To select Setting RIGHT button
 *		   To select Filevault Left button
 *
 * @return void
 */
void lcdMainScreen()
{
	static bool shutdown_ok=0,home_ok=0;
	static uint8_t tab_select=0;
	static uint8_t shutdown_screen=0,battery_msg=0;
	if(machine->executeOnce)
	{
		if(event_flags.machine_currentstate==2)
		{
			Output_BatteryVoltage();
		}
		battery_msg=0;
		event_flags.machine_currentstate=1;
		event_flags.shutdown_count=0;
		shutdown_screen=0;
		lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/logo.png",LCD_HEIGHT,  LCD_WIDTH,130,5);
		displayPNG1(&dev, (char *)"/fatfs/battery.png",LCD_HEIGHT,  LCD_WIDTH,10,5);
		updatetimeon_Display();
		updatetemperature_Display();
		displayPNG1(&dev, (char *)"/fatfs/test_select.png",LCD_HEIGHT,  LCD_WIDTH,85,28);
//		if(device_temp>=(float)15 && device_temp<=(float)30)
		if(battery_per > 20)
		{
			displayStringRegular(&dev,50,160,"Use Arrows and Select OK Button",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
		}
		else
		{
			battery_msg=1;
			displayStringRegular(&dev,70,146,"Please Charge to Over 20%",ST7789_COLOR_RED,ST7789_COLOR_WHITE);
		}
		displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,180,185);
		displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
		tab_select=1;
		if(event_flags.sound_enable==0)
			displayPNG1(&dev,"/fatfs/mute.png",LCD_HEIGHT,  LCD_WIDTH,80,5);
		event_flags.Longpress_shutdown=0;
//		log_track_read();
		button_flags.cap_int=0;button_flags.right_int=0;button_flags.left_int=0;
//		motor_full();
//		set_led();
	}
	if(battery_per<=20)
	{
		if(battery_msg==0)
		{
			battery_msg=1;
			lcdDrawFillRect(&dev,50,145,320,180,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,70,146,"Please Charge to Over 20%",ST7789_COLOR_RED,ST7789_COLOR_WHITE);
		}
	}
	else
	{
		if(battery_msg==1)
		{
			battery_msg=0;
			lcdDrawFillRect(&dev,50,145,320,180,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,50,160,"Use Arrows and Select OK Button",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
		}
	}
	if(button_flags.down_int)
	{
		button_flags.down_int=0;
	}
	if(button_flags.up_int==1)
	{
		button_flags.up_int=0;
		if(shutdown_screen)
		{
			return;
		}
		else if(tab_select==2)
		{
			tab_select=1;
			lcdDrawFillRect(&dev,180,185,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/test_select.png",LCD_HEIGHT,  LCD_WIDTH,85,28);
			displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,180,185);
		}
		else if (tab_select==3)
		{
			tab_select=1;
			lcdDrawFillRect(&dev,0,185,180,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/test_select.png",LCD_HEIGHT,  LCD_WIDTH,85,28);
			displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
		}
	}
	if(button_flags.right_int==1)
	{
		if(shutdown_screen)
		{
			home_ok=1;
			shutdown_ok=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			button_flags.right_int=0;
			return;
		}
		if(tab_select==1)
		{
			lcdDrawFillRect(&dev,180,185,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/test.png",LCD_HEIGHT,  LCD_WIDTH,85,28);
			displayPNG1(&dev, (char *)"/fatfs/setting_s.png",LCD_HEIGHT,  LCD_WIDTH,190,185);
		}
		if (tab_select==3)
		{
			lcdDrawFillRect(&dev,0,185,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
			displayPNG1(&dev, (char *)"/fatfs/setting_s.png",LCD_HEIGHT,  LCD_WIDTH,190,185);
		}
		button_flags.right_int=0;
		tab_select=2;
	}
	if(button_flags.left_int==1)
	{
		if(shutdown_screen)
		{
				home_ok=0;
				shutdown_ok=1;
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				button_flags.left_int=0;
				return;
		}
		if(tab_select==2)
		{
			lcdDrawFillRect(&dev,0,185,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,180,185);
			displayPNG1(&dev, (char *)"/fatfs/filevault_s.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
			tab_select=3;
		}
		if(tab_select==1)
		{
			lcdDrawFillRect(&dev,0,185,180,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/test.png",LCD_HEIGHT,  LCD_WIDTH,85,28);
			displayPNG1(&dev, (char *)"/fatfs/filevault_s.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
			tab_select=3;
		}
		button_flags.left_int=0;
	}
	if(button_flags.cap_int == 1)
	{
		button_flags.cap_int=0;
		if(shutdown_screen==1)
		{
			if(home_ok)
			{
				lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/test_select.png",LCD_HEIGHT,  LCD_WIDTH,85,28);
				if(battery_per > 20)
				{
					displayStringRegular(&dev,50,160,"Use Arrows and Select OK Button",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
				}
				else
				{
					battery_msg=1;
					displayStringRegular(&dev,70,146,"Please Charge to Over 20%",ST7789_COLOR_RED,ST7789_COLOR_WHITE);
				}
				displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,180,185);
				displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
				tab_select=1;
				shutdown_ok =0;
				event_flags.shutdown_count=0;
			}
			if(shutdown_ok)
			{
				lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
				event_flags.shutdown_count=350;
			}
			home_ok=0;
			shutdown_ok=0;
			shutdown_screen=0;
			button_flags.cap_int=0;
			Count_clear=0;
			return;
		}
		if(tab_select==1)
		{
			if(battery_per >20)
			{
				uint16_t remain_size = 0;
				uint16_t last_id=0;
				uint8_t payload[3]={0};
				remain_size = get_fs_size();
				payload[0]= remain_size & 0xff;
				payload[1]= (remain_size >>8) & 0xff;
				payload[2]= 0x01;
				if(event_flags.tempfileopen==0)
				{
					open_templog();
				}
				devicetemp_log(3,payload,3);
				printf("%d kb\n",remain_size);
				clean_onetime();
				if(remain_size < 2048)
				{
					lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/memory_full.png",LCD_HEIGHT,  LCD_WIDTH,120,30);
					displayStringBold(&dev,75,138 ,"Optimizing Memory!",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayStringRegular(&dev,24,158,"System resources are being optimized",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayStringRegular(&dev,120,178,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					last_id = nvs_get_last_remove_id();
					clearlog(last_id);
				}
				vTaskDelay(50/portTICK_PERIOD_MS);
				cartridge_present();
				vTaskDelay(1200/portTICK_PERIOD_MS);
				transitionToState(machine,stateRuntest);
				tab_select=0;
			}
			else
			{
			tab_select=1;
			}
//			transitionToState(machine,stateRuntest);
//			tab_select=0;
			button_flags.cap_int=0;
			return;
		}
		else if(tab_select==2)
		{
			transitionToState(machine,stateSetting);
			tab_select=0;
			button_flags.cap_int=0;
			return;
		}
		else if(tab_select==3)
		{
			transitionToState(machine,stateFilevault);
			tab_select=0;
			button_flags.cap_int=0;
				return;
		}
	}
	if(event_flags.shutdown_count==240 ||event_flags.Longpress_shutdown)
	{
		if(event_flags.Longpress_shutdown)
		{
//			printf("long_press is detected..\n");
			event_flags.Longpress_shutdown=0;
		}
		if(shutdown_screen==0)
		{
			event_flags.shutdown_count=241;
			shutdown_screen_appear();
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			shutdown_screen=1;
			shutdown_ok=1;
			vTaskDelay(500/portTICK_PERIOD_MS);
			button_flags.cap_int=0;
		}
	}
}


/**
 * @brief  This will update Runtest according user select option and stm32 command response
 *
 *
 * @return void
 */
void lcdRunTest()
{
	static stm32state_t status;
	static uint16_t testid=0;
	static bool wait_for_ok=0,cancel=0,shutdown_screen=0,home_ok=0,shutdown_ok;
	if(machine->executeOnce)
	{
		lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
		status = IDLE;
		event_flags.machine_currentstate=2;
		last_status = IDLE;

		if(Event_data.ACK==1 && Event_data.cartridge == 1)
		{

			waiting_for_cartridge=1;
			cartridge_timeout=0;
			run_test_log=0;
			shutdown_screen=0;
			cancel=0;
//			printf("cartridge_present..\n");
			if( displayPNG1(&dev, (char *)"/fatfs/cartridge_remove.png",LCD_HEIGHT,  LCD_WIDTH,114,73)!= ESP_OK)
			{
				printf("\n LCD Image Test Failed \n");
			}
			displayStringBold(&dev,90,138 ,"Remove Cartridge & ",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringBold(&dev,110,158 ,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			event_flags.cartridge_remove=1;
			status = CARTRIDGE_PRESENT_CHECK;
			run_test_log=0;
			shutdown_screen=0;
			printf("cartridge_present.. %d %d %d\n",waiting_for_cartridge,cartridge_timeout,shutdown_screen);
		}
		else
		{
			run_test_log=0;
			shutdown_screen=0;
			cancel=0;
			event_flags.commmand_timeouton=0;
			printf("cartridge_not_present..\n");
			displayPNG1(&dev, (char *)"/fatfs/instruction.png", LCD_HEIGHT, LCD_WIDTH,0,30);
			displayPNG1(&dev, (char *)"/fatfs/ok_g.png", LCD_HEIGHT, LCD_WIDTH,135,194);
			close_templog();
			append_devicelog();
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png", LCD_HEIGHT, LCD_WIDTH,135,194);
			displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			waiting_for_cartridge=1;
			cartridge_timeout=0;

//			button_flags.cap_int=0;
		}
		wait_for_ok=1;
//		vTaskDelay(1000/portTICK_PERIOD_MS);
//		read_config_file();
	}
	if(status == IDLE)
	{
		if(button_flags.cap_int)
		{
			if(shutdown_screen)
			{
				if(home_ok)
				{
					home_ok=0;
					transitionToState(machine,statemainscreen);
					return;
				}
				if(shutdown_ok)
				{
					shutdown_ok=0;
//					transitionToState(machine,statemainscreen);
//					lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
					event_flags.shutdown_count=350;
					return;
				}
				wait_for_ok=0;
				cancel=0;
				shutdown_screen=0;
				button_flags.cap_int=0;
				Count_clear=0;
				return;
			}
			if(wait_for_ok)
			{
				if(cancel)
				{
					wait_for_ok=0;
					cancel=0;
					transitionToState(machine,statemainscreen);
					return;
				}
				else
				{
					testid = nvs_get_store_testid();
					testid += 1;
					nvs_store_testid(testid);
					status = MOTOR_CALIBRATION;
					wait_for_ok=0;
					button_flags.cap_int=0;
					waiting_for_cartridge=0;
					cartridge_timeout=0;
				}
			}
		}
		if(button_flags.right_int)
		{
			if(shutdown_screen)
			{
				home_ok=1;
				shutdown_ok=0;
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
				displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				button_flags.right_int=0;
				return;
			}
			if(wait_for_ok)
			{
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				button_flags.right_int=0;
				displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
				displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
				cancel=0;
			}
		}
		if(button_flags.left_int)
		{
			if(shutdown_screen)
			{
				home_ok=0;
				shutdown_ok=1;
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				button_flags.left_int=0;
				return;
			}
			if(wait_for_ok)
			{
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				button_flags.left_int=0;
				displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
				displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
				cancel=1;
			}
		}
		if(cartridge_timeout>=240 && shutdown_screen==0)
		{
			shutdown_screen_appear();
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			shutdown_screen=1;
			shutdown_ok=1;
		}
		if(cartridge_timeout>=300 && shutdown_screen)
		{
			waiting_for_cartridge=0;
			cartridge_timeout=0;
			shutdown_screen=0;
			lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
			event_flags.shutdown_count=350;
			return;
		}
	}
	if(update_battery)
	{
		updatetimeon_Display();
		update_battery=0;
	}
switch(status){

	case MOTOR_CALIBRATION:
		status = motor_calibration(testid);
		break;
	case CARTRIDGE_WAIT:
		status = wait_for_cartridge(testid);
		break;
	case CARTRIDGE_LOCK:
		status = cartridge_locking(testid);
		break;
	case CARTRIDGE_PRESENT_CHECK:
		status = CartridgePresentCheck(testid);
		break;
	case CARTRIDGE_MISALIGN:
		status = cartridge_misalign(testid);
		break;
	case SAMPLE_MIX_1:
		status = Sample_mixing_1(testid);
		break;
	case OPTICAL_CHARACTERIZATION:
		status = optical_characterize(testid);
		break;
	case SAMPLE_MIX_2:
		status = sample_mixing_2(testid);
		break;
	case SAMPLE_LOADING:
		status = Sample_loading(testid);
		break;
//	case DATA_COLLECTION:
//		status = data_collection(testid);
//		break;
	case CARTRIDGE_RELEASE:
		status = cartridge_release_state(testid);
		break;
	case FINAL_RESULT:
		status = Final_result(testid);
		break;
	default:
		break;
}
}

/**
 * @brief  This will update sound brightness,software update support information of the device
 * @param row_count
 * @param row_selected
 * @return void
 */
void setting_home(uint8_t row_count,int8_t row_selected)
{
	lcdDrawFillRect(&dev,0,21,320,240,ST7789_COLOR_WHITE);
	lcdDrawFillRect(&dev,0,65,290,67,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,105,290,107,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,183,290,185,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,144,290,146,ST7789_COLOR_LGRAY);
	if(row_selected==1)
	{
		updateRow_1(0,setting_menu_deselect[row_count-1],setting_menu_name[row_count-1],setting_state[row_count-1],"");
		updateRow_2(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
		updateRow_3(0,setting_menu_deselect[row_count+1],setting_menu_name[row_count+1],setting_state[row_count-1],"");

	}
	else if(row_selected==2)
	{
		updateRow_1(0,setting_menu_deselect[row_count-2],setting_menu_name[row_count-2],setting_state[row_count-2],"");
		updateRow_2(0,setting_menu_deselect[row_count-1],setting_menu_name[row_count-1],setting_state[row_count-1],"");
		updateRow_3(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
	}
	else
	{
		updateRow_1(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
		updateRow_2(0,setting_menu_deselect[row_count+1],setting_menu_name[row_count+1],setting_state[row_count+1],"");
		updateRow_3(0,setting_menu_deselect[row_count+2],setting_menu_name[row_count+2],setting_state[row_count+2],"");
	}
	displayStringBold(&dev,132,35,"Settings",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	displayStringRegular(&dev,16,203,"Use Arrows & Press OK",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
	displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
	displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
	displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
}

/**
 * @brief  This will display date and time in setting screen
 * @param execute_once
 * @return void
 */
uint8_t dateTime(bool execute_once)
{
	bool plus=0;
	static int8_t date_col=0;
	static bool cancel_time=0,setting_set=0,date_error=0;
	char temp[50]={0};
	if(execute_once)
	{
		cancel_time=0;setting_set=0;date_error=0;
		date_col=0;
		char temp[10]= {0};
		struct timeval tv;
		struct tm now={0};
		int64_t secs=0;
		gettimeofday(&tv,NULL);
		secs=tv.tv_sec;
		gmtime_r(&secs, &now);
		displaytime.year	= now.tm_year;
		/* Guard against an absurd year (e.g. from a previous bad SET_TIME).
		 * tm_year 120 = 2020, 135 = 2035.  Outside this window the stored
		 * year is almost certainly garbage, so fall back to 2025. */
		if(displaytime.year < 120 || displaytime.year > 135)
			displaytime.year = 125; /* 2025 */
		displaytime.month	= now.tm_mon+1;
		displaytime.mday	= now.tm_mday;
		/* Guard against a garbage day-of-month (e.g. 0 or >31). */
		if(displaytime.mday < 1 || displaytime.mday > 31)
			displaytime.mday = 1;
		displaytime.hours 	= now.tm_hour;
		displaytime.minutes = now.tm_min;
		printf("month =%d \n",displaytime.month);
		lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
		displayStringBold(&dev,120,32,"Date & Time",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

		displayPNG1(&dev, (char *)"/fatfs/hour.png",LCD_HEIGHT,  LCD_WIDTH,73,60);
		if(now.tm_hour>12)
		{
			displaytime.hours=now.tm_hour-12;
		}
		if(now.tm_hour==0)
		{
			displaytime.hours = 12;
		}
		sprintf(temp,"%02d",displaytime.hours);
		displayStringBold_15(&dev,85,72,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
		sprintf(temp,"%02d",now.tm_min);
		displayStringBold_15(&dev,143,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
		if(now.tm_hour >=12)
		{
			sprintf(temp,"pm");
			displaytime.amPM=1;
		}
		else
		{
			sprintf(temp,"am");
			displaytime.amPM=0;
		}
		displayStringBold_15(&dev,204,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/common_1.png", LCD_HEIGHT,  LCD_WIDTH,28,108);
		sprintf(temp,"%02d",now.tm_mday);
		displayStringBold_15(&dev,39,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
		sprintf(temp,"%s",month[displaytime.month]);
		displayStringBold_15(&dev,month_x[displaytime.month],121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
		sprintf(temp,"%d",now.tm_year+1900);
		displayStringBold_15(&dev,228,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/bottom.png", LCD_HEIGHT,  LCD_WIDTH,0,180);
		displayPNG1(&dev, (char *)"/fatfs/cancel.png", LCD_HEIGHT,  LCD_WIDTH,1,192);
		displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,254,197);
		displayStringRegular(&dev,40,157,"Use Arrows to Adjust Date & Time",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	}
	if(button_flags.down_int || button_flags.up_int)
	{
		if(button_flags.down_int)
			plus=0;
		else
			plus=1;
		button_flags.down_int=0;button_flags.up_int=0;

		switch(date_col)
		{
		case 0:
			if(plus)
			{
				if(displaytime.hours<12)
					displaytime.hours++;
				else if(displaytime.hours == 12)
					displaytime.hours = 1;
			}
			else
			{
				if(displaytime.hours>1)
					displaytime.hours--;
				else if(displaytime.hours==1)
					displaytime.hours=12;
			}
			sprintf(temp,"%02d",displaytime.hours);
			lcdDrawFillRect(&dev,85,72,108,87,ST7789_COLOR_CELEBLUE);
			displayStringBold_15(&dev,85,72,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
			break;
		case 1:
			if(plus)
			{
						if(displaytime.minutes<59)
						displaytime.minutes++;
					else if(displaytime.minutes==59)
						displaytime.minutes = 0;
					}
					else
					{
					if(displaytime.minutes>0)
						displaytime.minutes--;
					else if(displaytime.minutes == 0)
						displaytime.minutes = 59;
					}
					sprintf(temp,"%02d",displaytime.minutes);
					lcdDrawFillRect(&dev,143,72,166,87,ST7789_COLOR_CELEBLUE);
					displayStringBold_15(&dev,143,72,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					break;
				case 2:
					if(displaytime.amPM==0)
					{
						displaytime.amPM=1;
						sprintf(temp,"pm");
					}
					else
					{
						displaytime.amPM=0;
						sprintf(temp,"am");
					}
					lcdDrawFillRect(&dev,204,72,225,92,ST7789_COLOR_CELEBLUE);
					displayStringBold_15(&dev,204,72,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					break;
				case 3:
					if(plus)
					{
						if(displaytime.mday<31)
							displaytime.mday++;
						else if(displaytime.mday ==31)
							displaytime.mday=1;
					}
					else
					{
					if(displaytime.mday>1)
						displaytime.mday--;
					else if(displaytime.mday==1)
						displaytime.mday = 31;
					}
					sprintf(temp,"%02d",displaytime.mday);
					lcdDrawFillRect(&dev,36,121,59,136,ST7789_COLOR_CELEBLUE);
					displayStringBold_15(&dev,36,121,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
						break;
				case 4:
					if(plus)
					{
						if(displaytime.month<12)
						displaytime.month++;
					else if(displaytime.month==12)
						displaytime.month =1;
					}
					else
					{
					if(displaytime.month>1)
						displaytime.month--;
					else if (displaytime.month==1)
						displaytime.month =12;
					}
					sprintf(temp,"%s",month[displaytime.month]);
					lcdDrawFillRect(&dev,95,121,180,141,ST7789_COLOR_CELEBLUE);
					displayStringBold_15(&dev,month_x[displaytime.month],121,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					break;
				case 5:
					if(plus)
						displaytime.year++;
					else
						displaytime.year--;
					lcdDrawFillRect(&dev,215,121,270,141,ST7789_COLOR_CELEBLUE);
					sprintf(temp,"%d",displaytime.year+1900);
					displayStringBold_15(&dev,228,121,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					break;
				default:
					break;
			}
		}
		else if(button_flags.right_int || button_flags.left_int)
		{
			if(cancel_time==1)
			{
				if(button_flags.right_int)
				{
					displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,192);
					date_col=-1;
					cancel_time=0;
					setting_set=0;
				}
				else
				{
					displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,254,197);
					displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,192);
					cancel_time =0 ;
					setting_set=1;
					button_flags.right_int=0;button_flags.left_int=0;
					return 1;
				}

			}
			if(setting_set==1)
			{
				if(button_flags.left_int)
				{
					displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,192);
					displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,254,197);
					cancel_time=0;
					setting_set=0;
					//				return;
					date_col=6;

				}
				else
				{
					displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,192);
					displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,254,197);
					cancel_time =1;
					setting_set=0;
					button_flags.right_int=0;button_flags.left_int=0;
					return 1;
				}

			}
			if(button_flags.right_int)

				date_col++;
			else
				date_col--;

			switch(date_col)
			{
			 case -1:
				 if(cancel_time==0 && setting_set==0)
				 {
					 displayPNG1(&dev, (char *)"/fatfs/common.png",LCD_HEIGHT,  LCD_WIDTH,73,60);
					 sprintf(temp,"%02d",displaytime.hours);
					 displayStringBold_13(&dev,85,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					 sprintf(temp,"%02d",displaytime.minutes);
					 displayStringBold_13(&dev,143,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					 if(displaytime.amPM ==1)
					 {
						 sprintf(temp,"pm");
					 }
					 else
					 {
						 sprintf(temp,"am");
					 }
					 displayStringBold_13(&dev,204,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					 displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,254,197);
					 displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,192);
					 cancel_time =1 ;
					 setting_set=0;
				 }
				 break;
			 case 0:
					displayPNG1(&dev, (char *)"/fatfs/hour.png",LCD_HEIGHT,  LCD_WIDTH,73,60);
					sprintf(temp,"%02d",displaytime.hours);
					displayStringBold_15(&dev,85,72,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					sprintf(temp,"%02d",displaytime.minutes);
					displayStringBold_15(&dev,143,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					if(displaytime.amPM ==1)
					{
						sprintf(temp,"pm");
					}
					else
					{
						sprintf(temp,"am");
					}
					displayStringBold_15(&dev,204,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
				break;
				case 1:
					displayPNG1(&dev, (char *)"/fatfs/min.png",LCD_HEIGHT,  LCD_WIDTH,73,60);
					sprintf(temp,"%02d",displaytime.hours);
					displayStringBold_15(&dev,85,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%02d",displaytime.minutes);
					displayStringBold_15(&dev,143,72,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					if(displaytime.amPM ==1)
					{
						sprintf(temp,"pm");
					}
					else
					{
						sprintf(temp,"am");
					}
					displayStringBold_15(&dev,204,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					break;
				case 2:
					displayPNG1(&dev, (char *)"/fatfs/ampm.png",LCD_HEIGHT,  LCD_WIDTH,73,60);
					sprintf(temp,"%02d",displaytime.hours);
					displayStringBold_15(&dev,85,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%02d",displaytime.minutes);
					displayStringBold_15(&dev,143,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					if(displaytime.amPM ==1)
					{
						sprintf(temp,"pm");
					}
					else
					{
						sprintf(temp,"am");
					}
					displayStringBold_15(&dev,204,72,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					if(button_flags.left_int)
					{
					displayPNG1(&dev, (char *)"/fatfs/common_1.png", LCD_HEIGHT,  LCD_WIDTH,28,108);
					sprintf(temp,"%02d",displaytime.mday);
					displayStringBold_15(&dev,39,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%s",month[displaytime.month]);
					displayStringBold_15(&dev,month_x[displaytime.month],121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%d",displaytime.year+1900);
					displayStringBold_15(&dev,228,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					}
					break;
				case 3:
					if(button_flags.right_int)
					{
					displayPNG1(&dev, (char *)"/fatfs/common.png",LCD_HEIGHT,  LCD_WIDTH,73,60);
					sprintf(temp,"%02d",displaytime.hours);
					displayStringBold_13(&dev,85,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%02d",displaytime.minutes);
					displayStringBold_13(&dev,143,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					if(displaytime.amPM ==1)
					{
						sprintf(temp,"pm");
					}
					else
					{
						sprintf(temp,"am");
					}
					displayStringBold_13(&dev,204,72,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					}
					lcdDrawFillRect(&dev,28,108,295,152,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/mday.png", LCD_HEIGHT,  LCD_WIDTH,28,108);
					sprintf(temp,"%02d",displaytime.mday);
					displayStringBold_15(&dev,36,121,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					sprintf(temp,"%s",month[displaytime.month]);
					displayStringBold_15(&dev,month_x[displaytime.month],121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%d",displaytime.year+1900);
					displayStringBold_15(&dev,220,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);

					break;
				case 4:
					displayPNG1(&dev, (char *)"/fatfs/month.png", LCD_HEIGHT,  LCD_WIDTH,28,108);
					sprintf(temp,"%02d",displaytime.mday);
					displayStringBold_15(&dev,39,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%s",month[displaytime.month]);
					displayStringBold_15(&dev,month_x[displaytime.month],121,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					sprintf(temp,"%d",displaytime.year+1900);
					displayStringBold_15(&dev,228,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					break;
				case 5:
					if(displaytime.month==2 && displaytime.mday>=30)
					{
						lcdDrawFillRect(&dev,40,155,320,175,ST7789_COLOR_WHITE);
						displayStringBold_13(&dev,50,165," Kindly input the correct month and day",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						date_col=4;
						date_error=1;
						break;
					}
					if((displaytime.month==4 ||displaytime.month==6||displaytime.month==9|| displaytime.month==11) && displaytime.mday==31)
					{
						lcdDrawFillRect(&dev,40,155,320,175,ST7789_COLOR_WHITE);
						displayStringBold_13(&dev,50,165," Kindly input the correct month and day",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						date_col=4;
						date_error =1;
						break;
					}
					if(date_error==1)
					{
						lcdDrawFillRect(&dev,40,155,320,180,ST7789_COLOR_WHITE);
						displayStringRegular(&dev,40,157,"Use Arrows to Adjust Date & Time",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					}
	//				lcdDrawFillRect(&dev,30,165,320,185,ST7789_COLOR_WHITE);
					date_error=0;
					displayPNG1(&dev, (char *)"/fatfs/year.png",320,240,28,108);
					sprintf(temp,"%02d",displaytime.mday);
					displayStringBold_15(&dev,39,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%s",month[displaytime.month]);
					displayStringBold_15(&dev,month_x[displaytime.month],121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%d",displaytime.year+1900);
					displayStringBold_15(&dev,228,121,temp,ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
					break;
				case 6:
					if(date_error==1)
					{
						date_col=5;
						return 1;
					}
					if(displaytime.month==2 && displaytime.mday==29)
					{
						if(((displaytime.year+1900) % 4) == 0)
						{

						}
						else
						{
							lcdDrawFillRect(&dev,40,155,320,175,ST7789_COLOR_WHITE);
//							displayStringRegular(&dev,40,157,"Use Arrows to Adjust Date & Time",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
							displayStringBold_13(&dev,40,160," Kindly input the correct month,day & year",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
							date_col=5;
							date_error=1;
							return 1;
						}
					}
					date_error=0;
					//				lcdDrawFillRect(&dev,28,165,320,185,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/common_1.png", LCD_HEIGHT,  LCD_WIDTH,28,108);
					sprintf(temp,"%02d",displaytime.mday);
					displayStringBold_15(&dev,36,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%s",month[displaytime.month]);
					displayStringBold_15(&dev,month_x[displaytime.month],121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					sprintf(temp,"%d",displaytime.year+1900);
					displayStringBold_15(&dev,228,121,temp,ST7789_COLOR_LGRAY,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,254,197);
					setting_set=1;
					break;
			}
			button_flags.right_int=0;button_flags.left_int=0;
		}
		else if(button_flags.cap_int)
		{
			button_flags.cap_int=0;
			if(setting_set)
			{
				if(date_error==0)
				{
					uint8_t payload[9]={0};
					stm32hdr_t header_f = {
							FLAG_BYTE,
							CMD_SET_TIME, 				// Command type
							0,                // Commands sent from ESP32 set the 'status' field to zero
							0,             // 'sequencenumber' field
							0,                //  no payload
							0,
					};
					header_f.flag=0x55;
					header_f.cmd = CMD_SET_TIME;
					header_f.sequencenumber=current_sequence+1;
					header_f.length=8;
					payload[0]=0;
					payload[1]=displaytime.month;
					payload[2]=displaytime.mday;
					/* Clamp year offset to valid range (20–35 = 2020–2035) before
					 * sending to STM32, so a UI navigation accident can never
					 * corrupt the RTC with a value the parser cannot round-trip. */
					{
						int8_t year_offset = (int8_t)(displaytime.year - 100);
						if(year_offset < 20) year_offset = 25; /* floor at 2020, default 2025 */
						if(year_offset > 35) year_offset = 25; /* cap at 2035, default 2025 */
						payload[3] = (uint8_t)year_offset;
					}
					if(displaytime.amPM==0)
					{
						if(displaytime.hours ==12)
						{
							displaytime.hours=0;
						}
					}
					else
					{
						if(displaytime.hours==12)
						{
							displaytime.hours=12;
						}
						else
						{
							displaytime.hours=displaytime.hours+12;
						}
					}
					payload[4]=displaytime.hours;
					payload[5]=displaytime.minutes;
					payload[6]=0;
					payload[7]=0;
					send_command(&header_f,payload,8);
					vTaskDelay(200/portTICK_PERIOD_MS);
					/* Request the time back from the STM32 so we can confirm
					 * what was actually stored, then wait for the response
					 * before updating the UI (max 2 s). */
					event_flags.get_time_received = 0;
					stm32_get_time();
					for(int _t = 0; _t < 40 && !event_flags.get_time_received; _t++)
						vTaskDelay(50/portTICK_PERIOD_MS);
					if(Event_data.RTC == 1 && Event_data.Status_data==5)
					{
						event_flags.RTC_Invalid=0;
						event_flags.commmand_timeouton=0;
					}
				}
				/* parse_date_time() has already updated hr/mn and the system
				 * clock from the GET_TIME response; get_time_esp32() re-reads
				 * the clock and refreshes the top-bar display. */
				get_time_esp32();
				settingMainlist(1);
				cancel_time=0;
				return 0;
			}
			if(cancel_time)
			{
				settingMainlist(1);
				cancel_time=0;
				return 0;
			}
		}
return 1;
}

/* ------------------------------------------------------------------
 * firmwareSourceMenu
 * Sub-menu presented when the user taps "Firmware Version" -> OK from the
 * About Xaliva Device screen, before the existing Check-for-Update /
 * Restore-Factory-Version screen. Same layout/macro pattern as
 * timeUpdateMenu() (Time & Date screen), with the separator widths and
 * arrow positions matching firmware_update() (290px rows, up@295,60,
 * down@292,152) from the start this time.
 *
 * Returns: 0=active, 1=Update From Device chosen, 2=Update Via Bluetooth
 *          chosen, 3=Settings, 4=Home
 * ------------------------------------------------------------------ */
static uint8_t firmwareSourceMenu(uint8_t execute_once)
{
    static uint8_t sel      = 0;  /* 0=From Device, 1=Via Bluetooth */
    static uint8_t nav_mode = 0;  /* 0=row, 1=Settings btn, 2=Home btn */

#define _FSM_ROW1_SEL() do { \
    lcdDrawFillRect(&dev, 0, 68, 290, 104, ST7789_COLOR_CELEBLUE); \
    displayPNG1(&dev, "/fatfs/support_s.png", LCD_HEIGHT, LCD_WIDTH, 10, 73); \
    displayStringBold(&dev, 57, 76, "Update From Device", ST7789_COLOR_WHITE, ST7789_COLOR_CELEBLUE); \
} while(0)

#define _FSM_ROW1_UNSEL() do { \
    lcdDrawFillRect(&dev, 0, 68, 290, 104, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/support.png", LCD_HEIGHT, LCD_WIDTH, 10, 73); \
    displayStringBold(&dev, 57, 76, "Update From Device", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
} while(0)

#define _FSM_ROW2_SEL() do { \
    lcdDrawFillRect(&dev, 0, 108, 290, 144, ST7789_COLOR_CELEBLUE); \
    displayPNG1(&dev, "/fatfs/update_bt_s.png", LCD_HEIGHT, LCD_WIDTH, 10, 113); \
    displayStringBold(&dev, 57, 115, "Update Via Bluetooth", ST7789_COLOR_WHITE, ST7789_COLOR_CELEBLUE); \
} while(0)

#define _FSM_ROW2_UNSEL() do { \
    lcdDrawFillRect(&dev, 0, 108, 290, 144, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/update_bt.png", LCD_HEIGHT, LCD_WIDTH, 10, 113); \
    displayStringBold(&dev, 57, 115, "Update Via Bluetooth", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
} while(0)

#define _FSM_DRAW_ARROWS() do { \
    displayPNG1(&dev, (sel == 0) ? "/fatfs/up.png" : "/fatfs/up_s.png", LCD_HEIGHT, LCD_WIDTH, 295, 60); \
    displayPNG1(&dev, "/fatfs/down_s.png", LCD_HEIGHT, LCD_WIDTH, 292, 152); \
} while(0)

#define _FSM_RESTORE_SEL_ROW() do { if (sel == 0) { _FSM_ROW1_SEL(); _FSM_ROW2_UNSEL(); } \
                                    else           { _FSM_ROW1_UNSEL(); _FSM_ROW2_SEL(); } \
                                    _FSM_DRAW_ARROWS(); } while(0)

#define _FSM_BOTH_ROWS_UNSEL() do { _FSM_ROW1_UNSEL(); _FSM_ROW2_UNSEL(); _FSM_DRAW_ARROWS(); } while(0)

#define _FSM_BTN_NONE() do { \
    lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/setting.png",  LCD_HEIGHT, LCD_WIDTH,  14, 190); \
    displayPNG1(&dev, "/fatfs/home_us.png",  LCD_HEIGHT, LCD_WIDTH, 200, 190); \
} while(0)

    if (execute_once)
    {
        sel      = 0;
        nav_mode = 0;

        lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE);
        displayStringBold(&dev, 90, 33, "Firmware Update", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
        lcdDrawFillRect(&dev, 0, 65, 290, 67, ST7789_COLOR_LGRAY);

        _FSM_ROW1_SEL();
        lcdDrawFillRect(&dev, 0, 105, 290, 107, ST7789_COLOR_LGRAY);
        _FSM_ROW2_UNSEL();
        _FSM_DRAW_ARROWS();
        _FSM_BTN_NONE();

        button_flags.up_int    = 0;
        button_flags.down_int  = 0;
        button_flags.cap_int   = 0;
        button_flags.left_int  = 0;
        button_flags.right_int = 0;
        return 0;
    }

    /* ---- Settings button highlighted ---- */
    if (nav_mode == 1)
    {
        if (button_flags.cap_int) { button_flags.cap_int = 0; return 3; }
        if (button_flags.up_int || button_flags.down_int ||
            button_flags.left_int || button_flags.right_int)
        {
            button_flags.up_int = button_flags.down_int = 0;
            button_flags.left_int = button_flags.right_int = 0;
            nav_mode = 0;
            _FSM_RESTORE_SEL_ROW();
            _FSM_BTN_NONE();
        }
        return 0;
    }

    /* ---- Home button highlighted ---- */
    if (nav_mode == 2)
    {
        if (button_flags.cap_int) { button_flags.cap_int = 0; return 4; }
        if (button_flags.up_int || button_flags.down_int ||
            button_flags.left_int || button_flags.right_int)
        {
            button_flags.up_int = button_flags.down_int = 0;
            button_flags.left_int = button_flags.right_int = 0;
            nav_mode = 0;
            _FSM_RESTORE_SEL_ROW();
            _FSM_BTN_NONE();
        }
        return 0;
    }

    /* ---- Row navigation mode ---- */
    if (button_flags.up_int || button_flags.down_int)
    {
        button_flags.up_int = button_flags.down_int = 0;
        sel = sel ? 0 : 1;
        _FSM_RESTORE_SEL_ROW();
        return 0;
    }

    if (button_flags.left_int)
    {
        button_flags.left_int = 0;
        nav_mode = 1;
        _FSM_BOTH_ROWS_UNSEL();
        lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE);
        displayPNG1(&dev, "/fatfs/setting_s.png", LCD_HEIGHT, LCD_WIDTH,  14, 190);
        displayPNG1(&dev, "/fatfs/home_us.png",   LCD_HEIGHT, LCD_WIDTH, 200, 190);
        return 0;
    }

    if (button_flags.right_int)
    {
        button_flags.right_int = 0;
        nav_mode = 2;
        _FSM_BOTH_ROWS_UNSEL();
        lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE);
        displayPNG1(&dev, "/fatfs/setting.png", LCD_HEIGHT, LCD_WIDTH,  14, 190);
        displayPNG1(&dev, "/fatfs/home.png",    LCD_HEIGHT, LCD_WIDTH, 200, 190);
        return 0;
    }

    if (button_flags.cap_int)
    {
        button_flags.cap_int = 0;
        return (sel == 0) ? 1 : 2;
    }

#undef _FSM_ROW1_SEL
#undef _FSM_ROW1_UNSEL
#undef _FSM_ROW2_SEL
#undef _FSM_ROW2_UNSEL
#undef _FSM_DRAW_ARROWS
#undef _FSM_RESTORE_SEL_ROW
#undef _FSM_BOTH_ROWS_UNSEL
#undef _FSM_BTN_NONE
    return 0;
}

/* Read a PNG's IHDR (size, bit depth, colour type, interlace). */
static bool png_read_info(const char *path, uint32_t *w, uint32_t *h,
                          uint8_t *depth, uint8_t *ctype, uint8_t *interlace)
{
    uint8_t b[29];
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        return false;
    size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    if (n < sizeof(b) || memcmp(b + 1, "PNG", 3) != 0)
        return false;
    *w = ((uint32_t)b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
    *h = ((uint32_t)b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23];
    *depth = b[24]; *ctype = b[25]; *interlace = b[28];
    return true;
}

/* Draw a PNG horizontally centred on the 320-px display, with its bottom edge
 * at bottom_y (top edge clamped below the status bar). Size comes from the
 * PNG header, so artwork can change size without touching the layout. */
static bool png_draw_hcenter(const char *path, uint16_t bottom_y)
{
    uint32_t w = 0, h = 0; uint8_t d = 0, c = 0, i = 0;
    if (!png_read_info(path, &w, &h, &d, &c, &i) || w == 0 || w > 320 || h > 215)
        return displayPNG1(&dev, (char *)path, LCD_HEIGHT, LCD_WIDTH, 124, 40) == ESP_OK;
    uint16_t x = (uint16_t)((320 - w) / 2);
    uint16_t y = (bottom_y > h + 28) ? (uint16_t)(bottom_y - h) : 28;
    return displayPNG1(&dev, (char *)path, LCD_HEIGHT, LCD_WIDTH, x, y) == ESP_OK;
}

/* ------------------------------------------------------------------
 * firmwareBLE
 * Handles the BLE firmware-OTA UI flow:
 *
 *   State 0 - "Please Pair" screen. Advertising, waits for a connection.
 *             30s timeout -> back to source menu. Left button -> cancel.
 *
 *   State 1 - Connected. Polls ble_ota_get_phase()/get_target()/
 *             get_percent() and updates the screen accordingly: receiving
 *             progress, verifying, flashing (STM32 leg only -- the STM32
 *             UART relay itself doesn't report fine-grained progress),
 *             success, or error. STM32 is always sent first; once that
 *             leg succeeds the phone sends the ESP32 image next, and once
 *             *that* succeeds the device restarts itself (ble_ota.c calls
 *             esp_restart() directly) -- there is deliberately no "both
 *             done" screen here, just a brief "Restarting..." message
 *             before the reboot happens.
 *             120s overall timeout -> back to source menu.
 *
 * Returns: 0=active, 2=timeout/error/done, 3=cancelled
 * ------------------------------------------------------------------ */
static uint8_t firmwareBLE(uint8_t execute_once)
{
    static uint8_t  ble_state    = 0;
    static int64_t  t0_sec       = 0;
    static int64_t  t_progress_sec = 0; /* last time phase/percent/target actually changed */
    static ble_ota_phase_t  last_phase   = BLE_OTA_PHASE_IDLE;
    static ble_ota_target_t last_target  = BLE_OTA_TARGET_NONE;
    static uint8_t           last_percent = 0xFF; /* force first redraw */
    static bool              log_screen   = false; /* "Sending Test Logs" screen is up (BLE log transfer) */
    static uint8_t           last_log_pct = 0xFF;
    static bool              log_seen     = false; /* a log transfer has run in this session */
    static bool              log_img_ok   = false; /* transferring.png drawn */
    static uint16_t          log_cur_shown = 0xFFFF, log_tot_shown = 0xFFFF; /* "File X of N" on screen */

#define _FBLE_DRAW_PAIR_SCREEN() do { \
    lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/bt_pair.png", LCD_HEIGHT, LCD_WIDTH, 66, 65); \
    displayStringBold(&dev, 63, 162, "Please Pair Xaliva Device", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
    displayStringBold(&dev, 69, 182, "with Your Smart Phone",     ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
} while(0)

#define _FBLE_DRAW_UPDATING_HEADER(_title) do { \
    lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/fw_download.png", LCD_HEIGHT, LCD_WIDTH, 125, 45); \
    displayStringBoldCentered(&dev, 130, _title, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
    displayStringRegular(&dev, 90, 150, "Please Wait...", ST7789_COLOR_GRAY, ST7789_COLOR_WHITE); \
} while(0)

/* Shown as soon as the phone connects, and again between per-target checks.
 * Covers the phone-side download + hash handshake, which can take a few
 * seconds before the first CHECK verdict arrives. */
#define _FBLE_DRAW_CHECKING_SCREEN() do { \
    lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE); \
    png_draw_hcenter("/fatfs/ble_connected.png", 122); \
    displayStringBold(&dev, 78, 130, "Bluetooth Connected", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
    displayStringRegular(&dev, 78, 155, fwble_logs_only ? "Waiting for transfer..." : "Checking for updates...", \
                         ST7789_COLOR_GRAY, ST7789_COLOR_WHITE); \
} while(0)

/* Same layout as the from-device "Firmware is Up to Date" screen. */
#define _FBLE_DRAW_UPTODATE(_msg) do { \
    lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/fw_uptodate.png", LCD_HEIGHT, LCD_WIDTH, 124, 40); \
    displayStringBoldCentered(&dev, 130, _msg, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
} while(0)

    if (execute_once)
    {
        debug_dump_open_fds("firmwareBLE_entry");
        ble_state    = 0;
        t0_sec       = esp_timer_get_time() / 1000000LL;
        last_phase   = BLE_OTA_PHASE_IDLE;
        last_target  = BLE_OTA_TARGET_NONE;
        last_percent = 0xFF;
        log_screen   = false;
        log_seen     = false;
        log_cur_shown = 0xFFFF; log_tot_shown = 0xFFFF;
        last_log_pct = 0xFF;
        _FBLE_DRAW_PAIR_SCREEN();
        button_flags.left_int = 0;
        button_flags.cap_int  = 0;
        ble_ota_start_adv_mode(fwble_logs_only ? BLE_OTA_MODE_LOGS : BLE_OTA_MODE_UPDATE);
        return 0;
    }

    /* Guaranteed scheduler yield every call. The main loop calls this
     * function back-to-back with no delay of its own whenever there's
     * nothing new to draw (BLE_OTA_PHASE_RECEIVING can sit unchanged for
     * several seconds between percent-tick notifications on a large image)
     * -- without an explicit yield here that spins the "main" task at full
     * speed long enough to starve the idle task and trip the task watchdog
     * (confirmed via real-world testing: panic backtrace landed inside
     * UpdateandCheck()/gpio_get_level(), called right after this function
     * in the same main-loop iteration -- not because either of those is
     * slow, but because nothing in the loop was yielding during a long
     * static stretch). 1 tick is imperceptible for button/BLE responsiveness
     * but guarantees idle gets scheduled regularly.
     *
     * NOTE: this project's CONFIG_FREERTOS_HZ is 100 (10ms/tick), so
     * pdMS_TO_TICKS(1) == (1*100)/1000 == 0 via integer truncation --
     * vTaskDelay(pdMS_TO_TICKS(1)) is silently vTaskDelay(0), which only
     * yields to an equal/higher-priority ready task and does NOT guarantee
     * the (lower-priority) idle task ever gets scheduled. Use a literal
     * tick count instead so this is a real, non-zero block. */
    vTaskDelay(1);

    /* ---- State 2: File transfer finished -- result screen ---- */
    if (ble_state == 2)
    {
        if (button_flags.cap_int || button_flags.left_int ||
            (esp_timer_get_time() / 1000000LL - t0_sec) >= 30)
        {
            button_flags.cap_int = 0;
            button_flags.left_int = 0;
            ble_ota_abort();
            ble_ota_stop_adv();
            return 2;
        }
        return 0;
    }

    /* ---- State 0: waiting for connection ---- */
    if (ble_state == 0)
    {
        if (button_flags.left_int)
        {
            button_flags.left_int = 0;
            ble_ota_stop_adv();
            return 3;
        }

        if (ble_ota_is_connected())
        {
            ble_state      = 1;
            t0_sec         = esp_timer_get_time() / 1000000LL;
            t_progress_sec = t0_sec;
            last_phase     = BLE_OTA_PHASE_IDLE;
            last_target    = BLE_OTA_TARGET_NONE;
            last_percent   = 0xFF;
            log_screen     = false;
            last_log_pct   = 0xFF;
            _FBLE_DRAW_CHECKING_SCREEN();
            return 0;
        }

        if ((esp_timer_get_time() / 1000000LL - t0_sec) >= 30)
        {
            ble_ota_stop_adv();
            return 2;
        }
        return 0;
    }

    /* ---- State 1: connected, receiving / flashing ---- */
    if (ble_state == 1)
    {
        if (button_flags.left_int)
        {
            button_flags.left_int = 0;
            ble_ota_abort();
            ble_ota_stop_adv();
            return 3;
        }

        if (!ble_ota_is_connected())
        {
            /* File Vault > Transfer: the phone finished its download and
             * disconnected. Show a short confirmation, then back to the
             * File Vault. (A drop before any transfer ran falls through to
             * the pairing screen below so the user can just retry.) */
            if (fwble_logs_only && log_seen)
            {
                uint16_t tot = 0, cur = 0, done = 0;
                char msg[40];
                ble_logxfer_get_stats(&tot, &cur, &done);
                lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE);
                if (tot == 0)
                {
                    png_draw_hcenter("/fatfs/transfer_success.png", 122);
                    displayStringBoldCentered(&dev, 130, "No test logs to send", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                }
                else if (done >= tot)
                {
                    png_draw_hcenter("/fatfs/transfer_success.png", 122);
                    snprintf(msg, sizeof(msg), "%u of %u files sent", (unsigned)done, (unsigned)tot);
                    displayStringBoldCentered(&dev, 130, msg, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                }
                else
                {
                    png_draw_hcenter("/fatfs/transfer_fail.png", 122);
                    snprintf(msg, sizeof(msg), "%u of %u files were sent", (unsigned)done, (unsigned)tot);
                    displayStringBoldCentered(&dev, 130, msg, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                }
                displayStringRegular(&dev, 100, 160, "Click OK to Return", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                displayPNG1(&dev, "/fatfs/ok_s.png", LCD_HEIGHT, LCD_WIDTH, 138, 194);
                button_flags.cap_int = 0;
                ble_state = 2;
                t0_sec = esp_timer_get_time() / 1000000LL;
                return 0;
            }
            /* Session ended with the last verdict being "up to date": the
             * phone found nothing (left) to send and disconnected cleanly.
             * Hold the message so it can be read, then back to the menu. */
            if (last_phase == BLE_OTA_PHASE_UP_TO_DATE)
            {
                vTaskDelay(pdMS_TO_TICKS(2500));
                ble_ota_abort();
                ble_ota_stop_adv();
                return 2;
            }
            /* Unexpected drop mid-transfer -- ble_ota.c already aborted the
             * session internally. Give the phone a moment in case it's
             * about to reconnect, then fall back to the pairing screen. */
            vTaskDelay(pdMS_TO_TICKS(300));
            if (!ble_ota_is_connected())
            {
                ble_state = 0;
                t0_sec    = esp_timer_get_time() / 1000000LL;
                _FBLE_DRAW_PAIR_SCREEN();
                return 0;
            }
        }

        ble_ota_phase_t  phase   = ble_ota_get_phase();
        ble_ota_target_t target  = ble_ota_get_target();
        uint8_t          percent = ble_ota_get_percent();

        /* Test-log transfer to the phone (ble_logxfer.c) shares this BLE
         * session. The OTA phase stays IDLE while it runs, so show our own
         * "Sending Test Logs" screen with a progress bar, and treat the
         * transfer as liveness so the stall/overall timeouts below don't
         * cut a long multi-file download short (the transfer has its own
         * ACK timeout). Only when no OTA step is in flight. */
        if (phase == BLE_OTA_PHASE_IDLE && ble_logxfer_is_active())
        {
            int64_t log_now = esp_timer_get_time() / 1000000LL;
            t_progress_sec = log_now;
            t0_sec         = log_now;

            if (!log_screen)
            {
                lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE);
                log_img_ok = png_draw_hcenter("/fatfs/transferring.png", 122);
                displayStringBoldCentered(&dev, 130, "Sending Test Logs", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                displayStringRegular(&dev, 90, 150, "Please Wait...", ST7789_COLOR_GRAY, ST7789_COLOR_WHITE);
                log_screen    = true;
                log_seen      = true;
                last_log_pct  = 0xFF;
                log_cur_shown = 0xFFFF;
            }

            /* The log worker is reading /fatfs at the same time, so fopen() of
             * the icon can lose the FATFS lock; keep retrying until it draws. */
            if (!log_img_ok)
                log_img_ok = png_draw_hcenter("/fatfs/transferring.png", 122);

            /* "File X of N" -- and a fresh (empty) bar whenever X changes. */
            uint16_t ltot = 0, lcur = 0;
            ble_logxfer_get_stats(&ltot, &lcur, NULL);
            if (ltot > 0 && (lcur != log_cur_shown || ltot != log_tot_shown))
            {
                char fl[32];
                snprintf(fl, sizeof(fl), "File %u of %u", (unsigned)(lcur ? lcur : 1), (unsigned)ltot);
                lcdDrawFillRect(&dev, 0, 148, 320, 168, ST7789_COLOR_WHITE);
                displayStringRegularCenteredAt(&dev, 160, 150, fl, ST7789_COLOR_GRAY, ST7789_COLOR_WHITE);
                lcdDrawFillRect(&dev, 0, 168, 320, 222, ST7789_COLOR_WHITE);
                log_cur_shown = lcur;
                log_tot_shown = ltot;
                last_log_pct  = 0xFF;
            }
            uint8_t lp = ble_logxfer_get_percent();
            if (lp != last_log_pct && (last_log_pct == 0xFF || (lp / 10) != (last_log_pct / 10) || lp == 100))
            {
                firmware_progress(lp / 10);
                lcdDrawFillRect(&dev, 0, 190, 320, 220, ST7789_COLOR_WHITE);
                char lpct[8];
                snprintf(lpct, sizeof(lpct), "%u %%", lp);
                displayStringBold(&dev, 140, 192, lpct, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                last_log_pct = lp;
            }
            return 0;
        }
        /* (Logs-only mode: between files / after the last one the progress
         * screen simply stays up; the "Bluetooth Connected" screen is shown
         * once, when the phone connects.) */

        /* Track forward progress separately from wall-clock-since-connect --
         * see the stall-timeout comment below for why. */
        if (phase != last_phase || target != last_target || percent != last_percent)
            t_progress_sec = esp_timer_get_time() / 1000000LL;

        if (phase == BLE_OTA_PHASE_ERROR)
        {
            if (last_phase != BLE_OTA_PHASE_ERROR)
            {
                char *msg;
                switch (ble_ota_get_error())
                {
                case BLE_OTA_ERR_HASH_MISMATCH:        msg = "Update Failed: File Corrupted";      break;
                case BLE_OTA_ERR_STM32_VERIFY_TIMEOUT:  msg = "Core Firmware Not Responding";       break;
                case BLE_OTA_ERR_STM32_FLASH_FAILED:    msg = "Core Firmware Flash Error";          break;
                case BLE_OTA_ERR_ESP32_OTA_FAILED:      msg = "UI Firmware Flash Error";            break;
                default:                                 msg = "Update Failed";                      break;
                }
                lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE);
                displayPNG1(&dev, "/fatfs/fw_fail.png", LCD_HEIGHT, LCD_WIDTH, 124, 40);
                displayStringBoldCentered(&dev, 130, msg, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                displayStringRegular(&dev, 100, 160, "Click OK to Return", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                displayPNG1(&dev, "/fatfs/ok_s.png", LCD_HEIGHT, LCD_WIDTH, 138, 194);
                last_phase = BLE_OTA_PHASE_ERROR;
            }
            if (button_flags.cap_int)
            {
                button_flags.cap_int = 0;
                ble_ota_abort();
                ble_ota_stop_adv();
                return 2;
            }
            return 0;
        }

        if (phase == BLE_OTA_PHASE_CHECKING)
        {
            if (last_phase != BLE_OTA_PHASE_CHECKING || target != last_target)
            {
                /* Redraw between per-target checks (e.g. Core verdict shown,
                 * UI check starting) -- but the connect transition already
                 * drew this exact screen, so skip the very first one. */
                if (last_phase != BLE_OTA_PHASE_IDLE)
                    _FBLE_DRAW_CHECKING_SCREEN();
                last_phase  = phase;
                last_target = target;
            }
        }
        else if (phase == BLE_OTA_PHASE_UP_TO_DATE)
        {
            if (last_phase != BLE_OTA_PHASE_UP_TO_DATE || target != last_target)
            {
                _FBLE_DRAW_UPTODATE((target == BLE_OTA_TARGET_ESP32)
                                        ? "UI Firmware is Up To Date"
                                        : "Core Firmware is Up To Date");
                last_phase  = phase;
                last_target = target;
            }
        }
        else if (phase == BLE_OTA_PHASE_UPDATE_NEEDED)
        {
            /* Nothing to draw -- the phone follows up with START for this
             * target and the RECEIVING branch draws the progress screen. */
            last_phase  = phase;
            last_target = target;
        }
        else if (phase == BLE_OTA_PHASE_RECEIVING)
        {
            if (target != last_target || (percent / 10) != (last_percent / 10) || last_phase != BLE_OTA_PHASE_RECEIVING)
            {
                if (target != last_target || last_phase != BLE_OTA_PHASE_RECEIVING)
                {
                    _FBLE_DRAW_UPDATING_HEADER((target == BLE_OTA_TARGET_ESP32)
                                                    ? "Updating UI Firmware"
                                                    : "Updating Core Firmware");
                }
                firmware_progress(percent / 10);
                lcdDrawFillRect(&dev, 0, 190, 320, 220, ST7789_COLOR_WHITE);
                char pct[8];
                snprintf(pct, sizeof(pct), "%u %%", percent);
                displayStringBold(&dev, 140, 192, pct, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                last_target = target;
            }
            last_phase   = phase;
            last_percent = percent;
        }
        else if (phase == BLE_OTA_PHASE_VERIFYING)
        {
            if (last_phase != BLE_OTA_PHASE_VERIFYING)
            {
                _FBLE_DRAW_UPDATING_HEADER("Verifying Firmware");
                last_phase = phase;
            }
        }
        else if (phase == BLE_OTA_PHASE_FLASHING)
        {
            if (last_phase != BLE_OTA_PHASE_FLASHING)
            {
                _FBLE_DRAW_UPDATING_HEADER("Flashing Core Firmware");
                last_phase = phase;
            }
        }
        else if (phase == BLE_OTA_PHASE_SUCCESS)
        {
            if (last_phase != BLE_OTA_PHASE_SUCCESS || target != last_target)
            {
                if (target == BLE_OTA_TARGET_ESP32)
                    _FBLE_DRAW_UPDATING_HEADER("Firmware Updated - Restarting");
                else
                    _FBLE_DRAW_UPDATING_HEADER("Core Firmware Updated...");
                last_phase  = phase;
                last_target = target;
            }
            /* ESP32-target success is followed by the device restarting
             * itself from ble_ota.c -- nothing further to do here. */
        }

        /* Stall timeout, not a fixed session-length cap: abort only after
         * 90s with no forward progress (phase/target/percent unchanged),
         * plus a generous 600s absolute backstop. The old check aborted
         * 120s after connect *no matter what*, which killed legitimate
         * transfers mid-flight once BLE backpressure/resend churn pushed a
         * full STM32+ESP32 session past two minutes -- confirmed via
         * testing: the ESP32 leg was actively writing successfully
         * (write #0-7 all OK) when this fired, calling ble_ota_abort() +
         * ble_ota_stop_adv() and producing a silent "local host
         * terminated" BLE disconnect (reason 534) with no reboot -- easily
         * mistaken for the device crashing when it was actually this UI
         * timeout cutting a still-healthy transfer short. */
        int64_t now_sec = esp_timer_get_time() / 1000000LL;
        if ((now_sec - t_progress_sec) >= 90 || (now_sec - t0_sec) >= 600)
        {
            ble_ota_abort();
            ble_ota_stop_adv();
            return 2;
        }
        return 0;
    }

#undef _FBLE_DRAW_PAIR_SCREEN
#undef _FBLE_DRAW_UPDATING_HEADER
#undef _FBLE_DRAW_CHECKING_SCREEN
#undef _FBLE_DRAW_UPTODATE
    return 0;
}

/*
 * @brief this will update software main screen
 * @return None
 */
void updateSoftwareMainscreen()
{
	lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
	displayStringBold(&dev,88,33,"About Xaliva Device",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

	lcdDrawFillRect(&dev,0,65,290,67,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_CELEBLUE);
	displayPNG1(&dev,"/fatfs/hwv_s.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
	displayStringBold(&dev,57,76, "Hardware Version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);

	lcdDrawFillRect(&dev,0,105,290,107,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
	displayPNG1(&dev,"/fatfs/fwv.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
	displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

	lcdDrawFillRect(&dev,0,144,290,146,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_WHITE);
	displayPNG1(&dev,"/fatfs/sws.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
	displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

	lcdDrawFillRect(&dev,0,183,290,185,ST7789_COLOR_LGRAY);
	displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
	displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
	displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
	displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
}

/*
 * @brief Update firmware and restore the firmware
 * @return state
 */
uint8_t updateSoftware(bool execute_once)
{
	static bool setting_set=0,ok_set=0,home_set=0,firmwareUpdatescreen=0,main_screen=0,firmware_btn=0,firmware_cancel=0;
	static bool firmware_mismatch=0,firmware_match,firmware_upload=0,firmware_update_complete=0,firmware_restore=0,firmware_fail=0;
	static uint8_t fw_screen_active=0,firmware_col=0,firmware_update_col=0;
	/* 0=not shown, 1=source-choice menu active, 2=BLE OTA flow active.
	 * Checked before anything else below so either nested screen fully
	 * short-circuits the rest of this (already large) function -- none of
	 * the existing firmwareUpdatescreen/firmware_col logic needs to know
	 * about these two new screens at all. */
	static uint8_t fw_source_screen=0;
	if(execute_once)
	{
		execute_once=0;
		updateSoftwareMainscreen();
		main_screen=1;
		setting_set=0;ok_set=0;home_set=0;firmwareUpdatescreen=0;fw_screen_active=0;firmware_cancel=0;firmware_btn=0;
		firmware_mismatch=0;firmware_match=0;firmware_upload=0;firmware_update_complete=0;firmware_restore=0;
		fw_screen_active=0;firmware_col=0;firmware_update_col=0;
		fw_source_screen=0;

		return 2;
	}

	if(fw_source_screen==1)
	{
		uint8_t r = firmwareSourceMenu(0);
		if(r==1)        /* Update From Device -- hand off to the existing, unmodified flow */
		{
			fw_source_screen=0;
			firmware_update_timeout=0;
			firmware_mismatch=0;
			firmware_restore=0;
			firmware_upload=0;
			firmware_cancel=0;
			firmware_update_complete=0;
			firmwareUpdatescreen=1;
			firmware_update();
			setting_set=0;
			firmware_update_col=0;
			fw_screen_active=0;
			return 2;
		}
		else if(r==2)   /* Update Via Bluetooth */
		{
			fw_source_screen=2;
			fwble_logs_only = false;   /* Firmware Update flow: OTA service */
			firmwareBLE(1);
			return 2;
		}
		else if(r==3)   /* Settings -- same pattern used elsewhere in this function */
		{
			settingMainlist(1);
			return 0;
		}
		else if(r==4)   /* Home */
		{
			transitionToState(machine,statemainscreen);
			button_flags.cap_int=0;
			return 0;
		}
		return 2;
	}
	if(fw_source_screen==2)
	{
		uint8_t r = firmwareBLE(0);
		if(r==2 || r==3)   /* done/error/timeout, or cancelled -- back to the choice menu */
		{
			fw_source_screen=1;
			firmwareSourceMenu(1);
		}
		return 2;
	}

	if(button_flags.down_int)
	{
		button_flags.down_int=0;
		if(setting_set==1 || ok_set==1 || home_set==1 || fw_screen_active==1)
		{
			button_flags.down_int=0;
			return 2;
		}
		if(main_screen)
		{
			if(firmware_col < 2)
				firmware_col++;
			else
				return 2;
			if(firmware_col==1)
			{
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/hwv.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Hardware version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/fwv_s.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
			}
			else if(firmware_col==2)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/fwv.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/sws_s.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
				displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
			}
			displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
		}
		else if(firmwareUpdatescreen)
		{
			if(firmware_update_col==0)
			{
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/support.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Check for Update",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/restore_s.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Restore Factory Version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
				displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
				firmware_update_col=1;
			}
			else if(firmware_update_col ==1)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/restore.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Restore Factory Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/setting_b_s.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
				setting_set=1;
				firmware_update_col=2;
				displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
			}
		}
		return 2;
	}
	if(button_flags.up_int)
	{
		button_flags.up_int=0;
		if(main_screen)
		{
			if((home_set|| setting_set))
			{
				lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/sws_s.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
				displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				home_set=0;
				setting_set=0;
				firmware_col=2;
				return 2;
			}
			if(firmware_col > 0)
				firmware_col--;
			else
				return 2;
			if(firmware_col==0)
			{
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/hwv_s.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Hardware version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/fwv.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
			}
			else if(firmware_col==1)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/fwv_s.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/sws.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
				displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
			}
		}
		if(firmwareUpdatescreen)
		{
			if(firmware_update_col ==2)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/restore_s.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Restore Factory Version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				if(setting_set==1)
					displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
				if(home_set==1)
					displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
				setting_set=0;home_set=0;
				firmware_update_col=1;
			}
			else if(firmware_update_col ==1)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/restore.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Restore Factory Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/support_s.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Check for Update",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				firmware_update_col=0;
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
			}
		}

	}
	if(firmware_match || firmware_update_complete)
	{
		if(firmware_update_timeout && cartridge_timeout>=60 && firmware_match)
		{
			firmware_restore=0;
			firmware_match=0;
			firmware_update_timeout=0;
			firmwareUpdatescreen=1;
			firmware_update();
			setting_set=0;
			firmware_btn=0;
			firmware_update_col=0;
			firmware_update_complete=0;
			return 2;
		}
		if(firmware_update_timeout && cartridge_timeout>=60 && firmware_update_complete)
		{
			firmware_update_timeout=0;
			firmware_mismatch=0;
			firmware_restore=0;
			firmware_btn=0;
			firmware_upload=0;
			firmware_cancel=0;
			firmware_update_col=0;
			firmware_update_complete=0;
			firmwareUpdatescreen=0;
			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
			displayStringBold(&dev,88,32,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/firmware_s.png", 320,240,134,61);
			displayStringBold(&dev,70,122,"UI:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,95,122,FW_NAME,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringBold(&dev,80,145,"Core:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,130,145,event_flags.st_fw_version ,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			fw_screen_active=2;
			firmware_col=1;
			main_screen=0;
			displayPNG1(&dev, (char *)"/fatfs/bottom.png",LCD_HEIGHT,  LCD_WIDTH,0,175);
			displayPNG1(&dev, (char *)"/fatfs/update_firmware.png",LCD_HEIGHT,  LCD_WIDTH,10,187);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,245,194);
			home_set=1;
		}
	}
	if(button_flags.right_int)
	{
		button_flags.right_int=0;
		if(firmware_restore)
		{
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			firmware_cancel=0;
			firmware_upload=1;
			return 2;
		}
		if(firmware_mismatch)
		{
			lcdDrawFillRect(&dev,0,159,320,180,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,60,160,"Click OK to Update Firmware",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			displayPNG1(&dev, (char *)"/fatfs/update_firmware_s.png",LCD_HEIGHT,  LCD_WIDTH,190,195);
			firmware_upload=1;
			firmware_cancel=0;
			return 2;
		}
		if(fw_screen_active > 0)
		{
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,245,194);
			if(fw_screen_active==2)
			{
				displayPNG1(&dev, (char *)"/fatfs/update_firmware.png",LCD_HEIGHT,  LCD_WIDTH,10,187);
				firmware_btn=0;
			}
			else
			{
				displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
			}
			home_set=1;
			setting_set=0;
			return 2;
		}
		else
		{
			if(firmwareUpdatescreen==1)
			{
				if(firmware_update_col==0)
				{
					lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
					displayPNG1(&dev,"/fatfs/support.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
					displayStringBold(&dev,57,76, "Check for Update",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				}
				if(firmware_update_col==1)
				{
					lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
					displayPNG1(&dev,"/fatfs/restore.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
					displayStringBold(&dev,57,115,"Restore Factory Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				}
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
				home_set=1;
				setting_set=0;
				firmware_update_col=2;
				return 2;
			}
		}
		if(home_set==0 && setting_set==0)
		{
			if(firmware_col==2 )
			{
				lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/sws.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
				displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			}
			else if(firmware_col==1)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/fwv.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			}
			else if(firmware_col==0)
			{
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/hwv.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Hardware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			}
		}
		displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
		displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
		home_set=1;
		setting_set=0;
	}
	if(button_flags.left_int)
	{
		button_flags.left_int=0;
		if(firmware_mismatch)
		{
			lcdDrawFillRect(&dev,0,160,320,180,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,100,160,"Click OK to Cancel",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			displayPNG1(&dev, (char *)"/fatfs/update_firmware.png",LCD_HEIGHT,  LCD_WIDTH,190,184);
			firmware_cancel=1;
			firmware_upload=0;
			return 2;
		}
		if(firmware_restore)
		{
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			firmware_cancel=1;
			firmware_upload=0;
			return 2;
		}
		if(firmwareUpdatescreen ==1)
		{
			if(firmware_update_col==0)
			{
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/support.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Check for Update",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

			}
			if(firmware_update_col==1)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/restore.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Restore Factory Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

			}
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			displayPNG1(&dev, (char *)"/fatfs/setting_b_s.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
			home_set=0;
			setting_set=1;
			firmware_update_col=2;
		}
		else
		{
			if(fw_screen_active>0)
			{
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,240,194);
				if(fw_screen_active==2)
				{
					displayPNG1(&dev, (char *)"/fatfs/update_firmware_s.png",LCD_HEIGHT,  LCD_WIDTH,10,194);
					firmware_btn=1;
					home_set=0;
				}
				else
				{
					displayPNG1(&dev, (char *)"/fatfs/setting_s.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
					home_set=0;
					setting_set=1;
				}
				return 2;
			}
			else
			{

				if(firmware_col==2 )
				{
					lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_WHITE);
					displayPNG1(&dev,"/fatfs/sws.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
					displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				}
				else if(firmware_col==1)
				{
					lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
					displayPNG1(&dev,"/fatfs/fwv.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
					displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				}
				else if(firmware_col==0)
				{
					lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
					displayPNG1(&dev,"/fatfs/hwv.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
					displayStringBold(&dev,57,76, "Hardware version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				}
				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				displayPNG1(&dev, (char *)"/fatfs/setting_s.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
				home_set=0;
				setting_set=1;
			}
		}
	}
	if(button_flags.cap_int)
	{
		button_flags.cap_int=0;
		if(firmware_fail)
		{
			eraseFlash();
			firmware_update_timeout=0;
			firmware_mismatch=0;
			firmware_restore=0;
			firmware_btn=0;
			firmware_upload=0;
			firmware_cancel=0;
			firmware_update_col=0;
			firmware_update_complete=0;
			firmwareUpdatescreen=0;
			event_flags.shutdown_count=350;
			event_flags.commmand_timeouton=0;
			lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
			return 0;
		}
		if(firmwareUpdatescreen)
		{
			switch(firmware_update_col)
			{
			case 0:
				/*
				 * rebooting the stm32 go bootmode get sha1 from stm32
				 */
				//				lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
				displayStringRegular(&dev,70,153,"Checking for Update",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				esp32_calculate_sha1();
				stm32_bootloadermode();
				clean_struct();
//				stm32_getversion();
//				while(1)
//				{
//					if(Event_data.ACK==1)
//					{
//						event_flags.commmand_timeouton=0;
//						break;
//					}
//					event_flags.commmand_timeouton=0;
//				}
//				vTaskDelay(1000/portTICK_PERIOD_MS);

				uint8_t ret=0,retry=0;;
				ret = STM32_Verify_update(0);
				if(ret==2)
				{
					return 0;
				}
				if(ret==1)
				{
					lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/fw_uptodate.png",LCD_HEIGHT,  LCD_WIDTH,124,40);
					displayStringBold(&dev,70,130,"Firmware is Up to Date",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayStringRegular(&dev,10,160,"New Firmware is Not available at this Time",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
					firmware_match=1;
					firmware_update_timeout=1;
					cartridge_timeout=0;
					firmwareUpdatescreen =0;
					stm32_appmode();
					return 2;
				}
				else if(ret==0)
				{
					lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/fw_download.png",LCD_HEIGHT,  LCD_WIDTH,124,40);
					displayStringBold(&dev,65,130,"New Firmware Available",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayStringRegular(&dev,60,160,"Click OK to Update Firmware",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/update_firmware_s.png",LCD_HEIGHT,  LCD_WIDTH,190,195);
					displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
					firmwareUpdatescreen =0;
					firmware_mismatch=1;
					firmware_upload=1;
					return 2;
				}
				button_flags.cap_int=0;
				break;
			case 1:
				esp32_calculate_sha1();
				stm32_bootloadermode();
				//ret1 = STM32_Verify_update(1);
				firmware_restore=1;
				firmware_upload=1;
				firmware_cancel=0;
				firmwareUpdatescreen =0;
				lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
				displayStringBold(&dev,70,70,"Restore Factory Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayStringBold(&dev,110,125,"Are You Sure?",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
				displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
				return 2;
			default:
				break;
			}
			if(firmware_update_col>=2)
			{
				firmwareUpdatescreen=0;
				if(home_set)
				{
					transitionToState(machine,statemainscreen);
					button_flags.cap_int=0;
					return 0;
				}
				else
				{
					//						return;
				}
			}
		}
		if(firmware_match)
		{
			firmware_restore=0;
			firmware_match=0;
			firmware_update_timeout=0;
			cartridge_timeout=0;
			firmwareUpdatescreen=1;
			firmware_update();
			setting_set=0;
			firmware_btn=0;
			firmware_update_col=0;
			firmware_update_complete=0;
			return 2;
		}
		if(firmware_mismatch || firmware_restore)
		{
			if(firmware_upload)
			{
				static uint8_t retry=0;
				uint8_t v_ret=0;
				lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/fw_download.png",LCD_HEIGHT,  LCD_WIDTH,125,45);
				displayStringBold(&dev,80,130,"Firmware is Updating",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/progress-0.png", 320,240,27,170);
				lcdDrawFillRect(&dev,0,190,320,220,ST7789_COLOR_WHITE);
				displayStringBold(&dev,140,192,"0 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				if(firmware_restore)
				{
					uint8_t ret=0;
					ret = STM32_Verify_update(1);
					if(ret==2)
					{
						return 0;
					}
					if(ret==1)
					{
						lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
						displayPNG1(&dev, (char *)"/fatfs/fw_uptodate.png",LCD_HEIGHT,  LCD_WIDTH,124,40);
						displayStringBold(&dev,20,130,"Factory Version Already Installed!",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
						firmware_match=1;
						firmware_update_timeout=1;
						cartridge_timeout=0;
						stm32_appmode();
						return 2;
					}
					else
					{

						STM32_restore_fw();
						vTaskDelay(500/portTICK_PERIOD_MS);
						v_ret=STM32_Verify_update(1);
					}
				}
				else
				{

					STM32_update_fw();
					vTaskDelay(500/portTICK_PERIOD_MS);
					v_ret=STM32_Verify_update(0);
				}
				if(v_ret==1)
				{
					firmware_mismatch=0;
					firmware_restore=0;
					firmware_btn=0;
					firmware_upload=0;
					firmware_cancel=0;
					esp32_calculate_sha1();
					printf("Success..\n");
					stm32_appmode();
					vTaskDelay(5000/portTICK_PERIOD_MS);
					vTaskDelay(300/portTICK_PERIOD_MS);
					stm32_getversion();
					vTaskDelay(700/portTICK_PERIOD_MS);
					event_flags.commmand_timeouton=0;
					store_stm32_version(&local_version[0]);
					button_flags.cap_int=0;button_flags.left_int=0;button_flags.right_int=0;button_flags.down_int=0;button_flags.up_int=0;
					lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/fw_uptodate.png",LCD_HEIGHT,  LCD_WIDTH,124,40);
					displayStringBold(&dev,125,130,"Success!",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayStringBold(&dev,85,150,"Firmware is Updated",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
					displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
					firmware_update_complete=1;
					firmware_update_timeout=1;
					cartridge_timeout=0;
					event_flags.shutdown_count=0;
					return 2;
				}
				else
				{

					if(retry==0|| retry==1)
					{
						printf("Fail..\n");
						stm32_bootloadermode();
						vTaskDelay(1000/portTICK_PERIOD_MS);
						lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
						displayPNG1(&dev, (char *)"/fatfs/fw_fail.png",LCD_HEIGHT,  LCD_WIDTH,124,40);
						displayStringBold(&dev,38,130,"Firmware Update Unsuccessful",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						if(retry==0)
							displayStringRegular(&dev,100,160,"Click OK to Retry",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						else
							displayStringRegular(&dev,50,160,"Click OK to Power Off Device",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
						retry++;
					}
					if(retry==2)
					{
//						runtime_error();
						nvs_set_stm32_software_update_fail();
						firmware_fail=1;
					}
					return 2;

				}
			}
			if(firmware_cancel==1)
			{
				stm32_appmode();
//				vTaskDelay(500/portTICK_PERIOD_MS);
				firmware_mismatch=0;
				firmwareUpdatescreen=1;
				firmware_update();
				setting_set=0;
				firmware_restore=0;
				firmware_btn=0;
				firmware_upload=0;
				firmware_cancel=0;
				firmware_update_col=0;
			}
			return 2;
		}
		if(firmware_update_complete==1)
		{
			firmware_update_timeout=0;
			firmware_mismatch=0;
			firmware_restore=0;
			firmware_btn=0;
			firmware_upload=0;
			firmware_cancel=0;
			firmware_update_col=0;
			firmware_update_complete=0;
			firmwareUpdatescreen=0;
			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
			displayStringBold(&dev,88,32,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/firmware_s.png", 320,240,134,61);
			displayStringBold(&dev,70,122,"UI:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,95,122,FW_NAME,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringBold(&dev,80,145,"Core:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,130,145,event_flags.st_fw_version ,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			fw_screen_active=2;
			main_screen=0;
			firmware_col=1;
			displayPNG1(&dev, (char *)"/fatfs/bottom.png",LCD_HEIGHT,  LCD_WIDTH,0,175);
			displayPNG1(&dev, (char *)"/fatfs/update_firmware.png",LCD_HEIGHT,  LCD_WIDTH,10,187);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,245,194);
			home_set=1;
			return 2;
		}
		if(home_set && fw_screen_active > 0)
		{
			main_screen=1;
			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
			displayStringBold(&dev,88,33,"About Xaliva Device",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			lcdDrawFillRect(&dev,0,65,290,67,ST7789_COLOR_LGRAY);
			if(firmware_col==0)
			{
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/hwv_s.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Hardware version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
				displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
			}
			else
			{
				lcdDrawFillRect(&dev,0,68,290,104,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/hwv.png",LCD_HEIGHT,  LCD_WIDTH,10,73);
				displayStringBold(&dev,57,76, "Hardware version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			}
			lcdDrawFillRect(&dev,0,105,290,107,ST7789_COLOR_LGRAY);
			if(firmware_col==1)
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/fwv_s.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
				displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
			}
			else
			{
				lcdDrawFillRect(&dev,0,108,290,144,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/fwv.png",LCD_HEIGHT,  LCD_WIDTH,10,113);
				displayStringBold(&dev,57,115,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			}
			lcdDrawFillRect(&dev,0,144,290,146,ST7789_COLOR_LGRAY);
			if(firmware_col==2)
			{
				lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev,"/fatfs/sws_s.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
				displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_WHITE,ST7789_COLOR_CELEBLUE);
				displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
				displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
			}
			else
			{
				lcdDrawFillRect(&dev,0,148,290,184,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/sws.png",LCD_HEIGHT,  LCD_WIDTH,10,153);
				displayStringBold(&dev,57,155,"System Memory",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			}
			lcdDrawFillRect(&dev,0,183,290,185,ST7789_COLOR_LGRAY);
			displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,190);
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			home_set=0;
			fw_screen_active=0;
			return 2;
		}
		if(home_set && fw_screen_active==0)
		{
			Count_clear=0;
			transitionToState(machine,statemainscreen);
			button_flags.cap_int=0;
			return 0;
		}
		if(setting_set)
		{
			settingMainlist(1);
			return 0;
		}
		if(firmware_btn)
		{
			/* Show the "Update From Device" / "Update Via Bluetooth" choice
			 * first instead of jumping straight to the Check-for-Update
			 * screen -- see the fw_source_screen==1 handling near the top
			 * of this function for what each choice does. */
			firmware_update_timeout=0;
			firmware_mismatch=0;
			firmware_restore=0;
			firmware_upload=0;
			firmware_cancel=0;
			firmware_update_complete=0;
			firmware_btn=0;
			fw_screen_active=0;
			fw_source_screen=1;
			firmwareSourceMenu(1);
			return 2;
		}
		if(firmware_col==0)
		{
			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
			displayStringBold(&dev,88,32,"Hardware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/hardware.png", 320,240,134,61);
			displayStringBold(&dev,126,122,"UI:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,150,122,event_flags.hw_version,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringBold(&dev,115,145,"Core:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,160,145,event_flags.st_hw_version,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			fw_screen_active=1;
			main_screen=0;
			displayPNG1(&dev, (char *)"/fatfs/bottom.png",LCD_HEIGHT,  LCD_WIDTH,0,175);
			displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,192);
		}
		else if(firmware_col==1)
		{
			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
			displayStringBold(&dev,88,32,"Firmware Version",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/firmware_s.png", 320,240,134,61);
			displayStringBold(&dev,70,122,"UI:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,95,122,FW_NAME,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringBold(&dev,80,145,"Core:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,130,145,event_flags.st_fw_version ,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			fw_screen_active=2;
			main_screen=0;
			displayPNG1(&dev, (char *)"/fatfs/bottom.png",LCD_HEIGHT,  LCD_WIDTH,0,175);
			displayPNG1(&dev, (char *)"/fatfs/update_firmware.png",LCD_HEIGHT,  LCD_WIDTH,10,187);
		}
		else if(firmware_col==2)
		{
			char tempbuf[50]={0};
			float available_space=0;
			available_space = get_fs_size();
			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
			displayStringBold(&dev,100,32,"System Memory",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/sys_mem.png", 320,240,134,77);
			sprintf(tempbuf,"Available: %0.1f of 12.0 MB",available_space/1024);
			displayStringBold(&dev,70,149,tempbuf,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			fw_screen_active=3;
			main_screen=0;
			displayPNG1(&dev, (char *)"/fatfs/bottom.png",LCD_HEIGHT,  LCD_WIDTH,0,175);
			displayPNG1(&dev, (char *)"/fatfs/setting.png",LCD_HEIGHT,  LCD_WIDTH,10,192);
		}
		displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,245,194);
		home_set=1;
	}
	return 2;
}

/* Debugging Mode list rows: 0 = Enable Pass-Through Mode, 1 = Transfer Test
 * Results. sel = highlighted row, or -1 for none (focus is on the bottom bar). */
static void dbg_draw_rows(int8_t sel)
{
	/* Row 0 */
	lcdDrawFillRect(&dev,0,65,290,67,ST7789_COLOR_LGRAY);
	lcdDrawFillRect(&dev,0,68,290,104,sel==0 ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE);
	displayPNG1(&dev,sel==0 ? "/fatfs/passmode_s.png" : "/fatfs/passmode.png",LCD_HEIGHT,LCD_WIDTH,10,73);
	displayStringBold(&dev,56,76,"Enable Pass-Through Mode",
			sel==0 ? ST7789_COLOR_WHITE : ST7789_COLOR_BLACK, sel==0 ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE);
	lcdDrawFillRect(&dev,0,105,290,107,ST7789_COLOR_LGRAY);
	/* Row 1 (38 px below row 0) */
	lcdDrawFillRect(&dev,0,108,290,142,sel==1 ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE);
	displayPNG1(&dev,sel==1 ? "/fatfs/transfer_s.png" : "/fatfs/transfer.png",LCD_HEIGHT,LCD_WIDTH,10,111);
	displayStringBold(&dev,56,114,"Transfer Test Results",
			sel==1 ? ST7789_COLOR_WHITE : ST7789_COLOR_BLACK, sel==1 ? ST7789_COLOR_CELEBLUE : ST7789_COLOR_WHITE);
	lcdDrawFillRect(&dev,0,143,290,145,ST7789_COLOR_LGRAY);
}

/* Full Debugging Mode screen; bottom bar unselected. */
static void dbg_draw_screen(int8_t sel)
{
	lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
	displayStringBold(&dev,100,33,"Debugging Mode",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	dbg_draw_rows(sel);
	displayPNG1(&dev, (char *)"/fatfs/setting_b.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
	displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
	displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
	displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
}

/*
 * @brief Display support information and enable pass through mode
 * @return state
 */
uint8_t updateSupport(bool execute_once)
{
	static bool pass_mode_sel=0,debug_mode_sel=0,home_set=0,setting_set=0;
	static int8_t dbg_row=0;          /* highlighted Debugging Mode row */
	static bool xfer_screen=0;        /* BLE transfer (waiting/progress) screen active */
	if(execute_once)
	{
		xfer_screen=0;
		dbg_row=0;
		lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
		displayStringBold(&dev,95,33,"Contact Support",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/support_m.png",LCD_HEIGHT,  LCD_WIDTH,136,60);
		displayStringBold(&dev,80,130,"support@ricovr.com",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringBold(&dev,85,150,"+1(347)-247-2307",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/setting_b_s.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
		displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
		pass_mode_sel=0;debug_mode_sel=0;home_set=0;
		setting_set=1;
	}

	/* Debugging Mode > Transfer Test Results: BLE wait/progress screens are
	 * owned by firmwareBLE(); on exit (cancel, timeout, finished) go back to
	 * the Debugging Mode list. */
	if(xfer_screen)
	{
		if(firmwareBLE(0))
		{
			xfer_screen=0;
			fwble_logs_only=false;
			button_flags.cap_int=0;button_flags.left_int=0;button_flags.right_int=0;
			button_flags.up_int=0;button_flags.down_int=0;
			dbg_draw_screen(1);
			dbg_row=1;
			home_set=0;setting_set=0;
		}
		return 3;
	}

	if(button_flags.down_int)
	{
		button_flags.down_int=0;
		if(debug_mode_sel && dbg_row==0 && home_set==0 && setting_set==0)
		{
			/* Pass-Through row -> Transfer row */
			dbg_row=1;
			dbg_draw_rows(1);
			return 3;
		}
		if(pass_mode_sel || debug_mode_sel)
		{

			if(pass_mode_sel)
			{
				lcdDrawFillRect(&dev,130,57,200,130,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/support_m.png",LCD_HEIGHT,  LCD_WIDTH,136,62);
			}
			if(debug_mode_sel)
			{
				dbg_draw_rows(-1);
			}
			if(home_set==0 && setting_set==0)
			{
				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				displayPNG1(&dev, (char *)"/fatfs/setting_b_s.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
			}
			home_set=0;
			setting_set=1;
			pass_mode_sel=0;
		}
		return 3;
	}
	if(button_flags.up_int)
	{
		button_flags.up_int=0;
		if(pass_mode_sel == 0 && pass_mode_enable==1 && debug_mode_sel==0)
		{
			displayPNG1(&dev, (char *)"/fatfs/support_m_s.png",LCD_HEIGHT,  LCD_WIDTH,130,57);
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			displayPNG1(&dev, (char *)"/fatfs/setting_b.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
			home_set=0;
			setting_set=0;
			pass_mode_sel=1;
			return 3;
		}
			if(debug_mode_sel==1 && pass_mode_enable==1)
			{
				if(home_set==0 && setting_set==0)
				{
					/* A list row is highlighted: Transfer -> Pass-Through */
					if(dbg_row==1)
					{
						dbg_row=0;
						dbg_draw_rows(0);
					}
					return 3;
				}
				/* From the bottom bar: back to the last row (Transfer) */
				dbg_row=1;
				dbg_draw_rows(1);
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
				displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				displayPNG1(&dev, (char *)"/fatfs/setting_b.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
				home_set=0;
				setting_set=0;
				return 3;
			}
	}
	if(button_flags.right_int)
	{
		button_flags.right_int=0;
		lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
		if(pass_mode_sel)
		{
			lcdDrawFillRect(&dev,130,57,200,130,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/support_m.png",LCD_HEIGHT,  LCD_WIDTH,136,62);
			pass_mode_sel=0;
		}
		if(debug_mode_sel)
			{
				dbg_draw_rows(-1);
			}
		displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
		displayPNG1(&dev, (char *)"/fatfs/setting_b.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
		home_set=1;
		setting_set=0;
	}
	if(button_flags.left_int)
	{
		button_flags.left_int=0;
		lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
		if(pass_mode_sel)
			displayPNG1(&dev, (char *)"/fatfs/support_m.png",LCD_HEIGHT,  LCD_WIDTH,136,62);
		if(debug_mode_sel)
			{
				dbg_draw_rows(-1);
			}
		displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
		displayPNG1(&dev, (char *)"/fatfs/setting_b_s.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
		home_set=0;
		setting_set=1;
	}
	if(button_flags.cap_int)
	{
		button_flags.cap_int=0;
		if(pass_mode_sel )
		{
			//			if(Battery_CHG==1)
			{
				dbg_draw_screen(0);
				dbg_row=0;
				pass_mode_sel=0;
				debug_mode_sel=1;
			}
			return 3;
		}
			if(debug_mode_sel==1 && home_set==0 && setting_set==0 && dbg_row==1)
			{
				/* Transfer Test Results: wait for the phone over BLE */
				fwble_logs_only=true;
				xfer_screen=1;
				firmwareBLE(1);
				return 3;
			}
		if(debug_mode_sel==1 && home_set==0 && setting_set==0)
		{
			if(Battery_CHG==1)
			{
				lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
				displayPNG1(&dev,"/fatfs/passmode_on.png",LCD_HEIGHT,  LCD_WIDTH,132,44);
				displayStringBold(&dev,100,120,"Pass-Through",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayStringBold(&dev,100,142,"Mode Enabled",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayStringRegular(&dev,10,165,"Click Ok to Disable & Power Off Device",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
				debug_mode_sel=0;
				Bypass_mode=1;
				switch_to_uart_raw_mode();
			}
			return 3;
		}
		if(home_set)
		{
			home_set=0;
			Count_clear=0;
			transitionToState(machine,statemainscreen);
			button_flags.cap_int=0;
			return 0;
		}
		if(setting_set)
		{
			setting_set=0;
			settingMainlist(1);
			return 0;
		}
	}
	return 3;
}

/*
 * @brief Display all settting menu and  update sound,brightness and power off
 * @return state
 */
uint8_t settingMainlist(uint8_t execute_once)
{
	static int8_t row_count=0,row_select=0;
	static bool home_set=0,shutdown_screen=0,shutdown_ok=0,shutdown_menu=0;
	int8_t ret=0;

	if(execute_once)
	{
		if(execute_once==2)
		{
			row_count=0;row_select=0;
			home_set=0;
			shutdown_screen=0;
			shutdown_ok=0;
		}
		if(event_flags.RTC_Invalid)
		{
			displayPNG1(&dev, (char *)"/fatfs/logo.png",LCD_HEIGHT,  LCD_WIDTH,130,5);
			displayPNG1(&dev, (char *)"/fatfs/battery.png",LCD_HEIGHT,  LCD_WIDTH,10,5);
			updatetimeon_Display();
			row_count=2;row_select=2;
			dateTime(1);
			ret=1;
			event_flags.RTC_Invalid=0;
			return ret;
		}
		setting_home(row_count,row_select);
		execute_once=0;
		return ret;
	}
	if(button_flags.left_int)
	{
		if(shutdown_screen)
		{

			button_flags.left_int=0;
			home_set=0;
			shutdown_ok=1;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			return 0;
		}
		button_flags.left_int=0;
		return ret;
	}
	if(button_flags.right_int)
	{
		if(shutdown_screen)
		{
			button_flags.right_int=0;
			home_set=1;
			shutdown_ok=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			return 0;

		}
		button_flags.right_int=0;
		if(row_select==1)
		{
			updateRow_2(0,setting_menu_deselect[row_count],setting_menu_name[row_count],setting_state[row_count],"");
		}
		else if(row_select==2)
		{
			updateRow_3(0,setting_menu_deselect[row_count],setting_menu_name[row_count],setting_state[row_count],"");
		}
		else
		{
			updateRow_1(0,setting_menu_deselect[row_count],setting_menu_name[row_count],setting_state[row_count],"");
		}
		lcdDrawFillRect(&dev,200,190,320,240,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/home.png", LCD_WIDTH, LCD_HEIGHT,200,190);
		home_set=1;
		return ret;
	}
	if(button_flags.down_int || button_flags.up_int )
	{
		if(shutdown_screen)
		{
			button_flags.down_int=0;
			button_flags.up_int=0;
			return 0;
		}
		if(button_flags.down_int)
		{

			if(home_set)
			{
				button_flags.down_int=0;
				return ret;
			}
			if(row_count <= 5)
				row_count++;
			else
			{
				button_flags.down_int=0;
				return ret;
			}
			if(row_select<2)
				row_select++;
		}
		if(button_flags.up_int)
		{
			if(home_set)
			{
				button_flags.up_int=0;
				home_set=0;
				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
				if(row_select==1)
				{
					updateRow_2(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
				}
				else if(row_select==2)
				{
					updateRow_3(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
				}
				else
				{
					updateRow_1(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
				}
				return ret;
			}
			if(row_count>0)
				row_count--;
			else
			{
				/* Wrap: top (Sound) → bottom (Power Off) */
				row_count=5;
				row_select=2;
				button_flags.up_int=0;
				updateRow_1(0,setting_menu_deselect[3],setting_menu_name[3],setting_state[3],"");
				updateRow_2(0,setting_menu_deselect[4],setting_menu_name[4],setting_state[4],"");
				updateRow_3(1,setting_menu_select[5],setting_menu_name[5],setting_state[5],"");
				displayPNG1(&dev,(char *)"/fatfs/up_s.png",LCD_HEIGHT,LCD_WIDTH,292,60);
				displayPNG1(&dev,(char *)"/fatfs/down.png",LCD_HEIGHT,LCD_WIDTH,295,152);
				return ret;
			}
			if(row_select>0)
				row_select--;
		}
		if(row_select==0)
		{
			updateRow_1(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
			printf("row_count = %d row_select=%d \n",row_count,row_select);
			updateRow_2(0,setting_menu_deselect[row_count+1],setting_menu_name[row_count+1],setting_state[row_count+1],"");
			updateRow_3(0,setting_menu_deselect[row_count+2],setting_menu_name[row_count+2],setting_state[row_count+2],"");
		}
		else if(row_select==1 && button_flags.up_int)
		{
			updateRow_2(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
			updateRow_3(0,setting_menu_deselect[row_count+1],setting_menu_name[row_count+1],setting_state[row_count+1],"");
		}
		else if(row_select==1 &&  button_flags.down_int)
		{
			updateRow_1(0,setting_menu_deselect[row_count-1],setting_menu_name[row_count-1],setting_state[row_count-1],"");
			updateRow_2(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
		}
		else if(row_select==2 && row_count<=5)
		{
			updateRow_1(0,setting_menu_deselect[row_count-2],setting_menu_name[row_count-2],setting_state[row_count-2],"");
			updateRow_2(0,setting_menu_deselect[row_count-1],setting_menu_name[row_count-1],setting_state[row_count-1],"");
			updateRow_3(1,setting_menu_select[row_count],setting_menu_name[row_count],setting_state[row_count],"");
		}
		if(row_count==5)
		{
			displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,295,152);
		}
		else if(row_count==0)
		{
			displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,60);
			displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
		}
		else if(row_count==6)
		{
			/* Wrap: bottom (Power Off) → top (Sound) */
			row_count=0;
			row_select=0;
			updateRow_1(1,setting_menu_select[0],setting_menu_name[0],setting_state[0],"");
			updateRow_2(0,setting_menu_deselect[1],setting_menu_name[1],setting_state[1],"");
			updateRow_3(0,setting_menu_deselect[2],setting_menu_name[2],setting_state[2],"");
			displayPNG1(&dev,(char *)"/fatfs/up.png",LCD_HEIGHT,LCD_WIDTH,295,60);
			displayPNG1(&dev,(char *)"/fatfs/down_s.png",LCD_HEIGHT,LCD_WIDTH,292,152);
		}
		else if(row_count>=1)
		{
			displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,292,60);
			displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,152);
		}
		button_flags.down_int=0;
		button_flags.up_int=0;
		return ret;
	}
	if(button_flags.cap_int)
	{
		button_flags.cap_int=0;
		if(home_set)
		{
			uint8_t temp_payload[10]={0};
			memcpy(temp_payload,&log_bootupstatus,sizeof(logging_status));
			uint8_t payload[3]={0};
			payload[0]=temp_payload[0];
			payload[1]=temp_payload[1];
			payload[2]=0x01;
			devicetemp_log(5,payload,3);
			Count_clear=0;
			transitionToState(machine,statemainscreen);
			button_flags.cap_int=0;
			return 0;
		}
		if(shutdown_ok)
		{
//			uint8_t temp_payload[10]={0};
//			memcpy(temp_payload,&log_bootupstatus,sizeof(logging_status));
//			uint8_t payload[3]={0};
//			payload[0]=temp_payload[0];
//			payload[1]=temp_payload[1];
//			payload[2]=0x01;
//			devicetemp_log(5,payload,3);
			if(shutdown_menu)
			{
				event_flags.shutdown_count=370;
			}
			else
			{
				event_flags.shutdown_count=350;
			}
			lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
			home_set=0;
			shutdown_ok=0;
			shutdown_screen=0;
			shutdown_menu=0;
			return 0;
		}
		switch(row_count)
		{
		case 0:
			if(strstr(setting_state[0],"On"))
			{
				strcpy(setting_state[0],"Off");
				nvs_set_sound_setting(0);
				updateRow_1(1,"/fatfs/sound_s.png","Sound",setting_state[0],"/fatfs/off_s.png");
				displayPNG1(&dev,"/fatfs/mute.png",LCD_HEIGHT,  LCD_WIDTH,80,5);
				ledc_set_duty(LEDC_MODE, LEDC_CHANNEL1, 0);
				ledc_update_duty(LEDC_MODE, LEDC_CHANNEL1);
			}
			else
			{
				strcpy(setting_state[0],"On");
				nvs_set_sound_setting(1);
				updateRow_1(1,"/fatfs/sound_s.png","Sound",setting_state[0],"/fatfs/on_s.png");
				lcdDrawFillRect(&dev,80,0,110,20,ST7789_COLOR_WHITE);
			}
			break;
		case 1:
			if(strstr(setting_state[1],"High"))
			{
				strcpy(setting_state[1],"Med");
				set_brightness(2);
				nvs_set_brightness_setting(1);
				if(row_select==0)
					updateRow_1(1,"/fatfs/brightness_s.png","Brightness",setting_state[1],"/fatfs/med_s.png");
				else
					updateRow_2(1,"/fatfs/brightness_s.png","Brightness",setting_state[1],"/fatfs/med_s.png");
			}
			else if(strstr(setting_state[1],"Med"))
			{
				strcpy(setting_state[1],"Low");
				nvs_set_brightness_setting(0);
				set_brightness(1);
				if(row_select==0)
					updateRow_1(1,"/fatfs/brightness_s.png","Brightness",setting_state[1],"/fatfs/low_s.png");
				else
					updateRow_2(1,"/fatfs/brightness_s.png","Brightness",setting_state[1],"/fatfs/low_s.png");
			}
			else
			{
				strcpy(setting_state[1],"High");
				nvs_set_brightness_setting(2);
				set_brightness(3);
				if(row_select==0)
					updateRow_1(1,"/fatfs/brightness_s.png","Brightness",setting_state[1],"/fatfs/high_s.png");
				else
					updateRow_2(1,"/fatfs/brightness_s.png","Brightness",setting_state[1],"/fatfs/high_s.png");
			}
			break;
		case 2:
			timeUpdateMenu(1);
			ret=4;
			break;
		case 3:
			updateSoftware(1);
			ret=2;
			break;
		case 4:
			updateSupport(1);
			ret=3;
			break;
		case 5:
			shutdown_screen_appear();
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			event_flags.shutdown_count=241;
			shutdown_screen=1;
			shutdown_ok=1;
			shutdown_menu=1;
			break;
		default:
			printf("out of range");
		}
}
	return ret;
}

/* ------------------------------------------------------------------
 * timeUpdateMenu
 * Sub-menu presented when the user taps "Date & Time" in Settings.
 *
 * Navigation:
 *   Up/Down    – switch highlighted row (Manual ↔ Bluetooth)
 *   Left       – highlight Settings button
 *   Right      – highlight Home button
 *   OK (cap)   – confirm highlighted row OR highlighted bottom button
 *   Any button while a bottom button is highlighted → deselects it
 *
 * Returns: 0=active, 1=Manual chosen, 2=BT chosen, 3=Settings, 4=Home
 * ------------------------------------------------------------------ */
static uint8_t timeUpdateMenu(uint8_t execute_once)
{
    static uint8_t sel      = 0;  /* 0=Manual, 1=Bluetooth */
    static uint8_t nav_mode = 0;  /* 0=row, 1=Settings btn, 2=Home btn */

    /*
     * Layout matches existing settingMainlist rows exactly (320x240):
     *   Title/separator : y=25..68  (title@y=32, separator@y=64..68)
     *   Row 1           : y=68..104 (36px)  icon@(10,73) text@(57,76)
     *   Gap             : y=104..108
     *   Row 2           : y=108..144 (36px) icon@(10,113) text@(57,115)
     *   Gap (white)     : y=144..190
     *   Bottom bar      : y=190..240  setting@(14,190)  home@(200,190)
     *
     *   Row width       : x=0..290  (x=290..320 reserved for scroll arrows)
     *   Up arrow PNG    : up.png/up_s.png at (295, 60)   (matches firmware_update())
     *   Down arrow PNG  : down_s.png      at (292, 152)  (matches firmware_update())
     */

#define _ROW1_SEL() do { \
    lcdDrawFillRect(&dev, 0, 68, 290, 104, ST7789_COLOR_CELEBLUE); \
    displayPNG1(&dev, "/fatfs/support_s.png", LCD_HEIGHT, LCD_WIDTH, 10, 73); \
    displayStringBold(&dev, 57, 76, "Update Manually", ST7789_COLOR_WHITE, ST7789_COLOR_CELEBLUE); \
} while(0)

#define _ROW1_UNSEL() do { \
    lcdDrawFillRect(&dev, 0, 68, 290, 104, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/support.png", LCD_HEIGHT, LCD_WIDTH, 10, 73); \
    displayStringBold(&dev, 57, 76, "Update Manually", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
} while(0)

#define _ROW2_SEL() do { \
    lcdDrawFillRect(&dev, 0, 108, 290, 144, ST7789_COLOR_CELEBLUE); \
    displayPNG1(&dev, "/fatfs/update_bt_s.png", LCD_HEIGHT, LCD_WIDTH, 10, 113); \
    displayStringBold(&dev, 57, 115, "Update Via Bluetooth", ST7789_COLOR_WHITE, ST7789_COLOR_CELEBLUE); \
} while(0)

#define _ROW2_UNSEL() do { \
    lcdDrawFillRect(&dev, 0, 108, 290, 144, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/update_bt.png", LCD_HEIGHT, LCD_WIDTH, 10, 113); \
    displayStringBold(&dev, 57, 115, "Update Via Bluetooth", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
} while(0)

/* Same icon-swap behaviour as firmware_update(): top row selected shows the
 * active up arrow with a suppressed down arrow; bottom row selected shows
 * both suppressed (there's nothing below row 2 to scroll to). Positions
 * match firmware_update() too — down.png sits 3px left of up.png because
 * of how the two glyphs are drawn. */
#define _DRAW_ARROWS() do { \
    displayPNG1(&dev, (sel == 0) ? "/fatfs/up.png" : "/fatfs/up_s.png", LCD_HEIGHT, LCD_WIDTH, 295, 60); \
    displayPNG1(&dev, "/fatfs/down_s.png", LCD_HEIGHT, LCD_WIDTH, 292, 152); \
} while(0)

#define _RESTORE_SEL_ROW() do { if (sel == 0) { _ROW1_SEL(); _ROW2_UNSEL(); } \
                                else           { _ROW1_UNSEL(); _ROW2_SEL(); } \
                                _DRAW_ARROWS(); } while(0)

#define _BOTH_ROWS_UNSEL() do { _ROW1_UNSEL(); _ROW2_UNSEL(); _DRAW_ARROWS(); } while(0)

#define _BTN_NONE() do { \
    lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/setting.png",  LCD_HEIGHT, LCD_WIDTH,  14, 190); \
    displayPNG1(&dev, "/fatfs/home_us.png",  LCD_HEIGHT, LCD_WIDTH, 200, 190); \
} while(0)

    /* ---------------------------------------------------------------- */
    if (execute_once)
    {
        sel      = 0;
        nav_mode = 0;

        lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE);
        displayStringBold(&dev, 110, 32, "Time & Date", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
        lcdDrawFillRect(&dev, 0, 64, 290, 68, ST7789_COLOR_LGRAY);

        _ROW1_SEL();
        lcdDrawFillRect(&dev, 0, 104, 290, 108, ST7789_COLOR_LGRAY);
        _ROW2_UNSEL();
        _DRAW_ARROWS();
        _BTN_NONE();

        button_flags.up_int    = 0;
        button_flags.down_int  = 0;
        button_flags.cap_int   = 0;
        button_flags.left_int  = 0;
        button_flags.right_int = 0;
        return 0;
    }

    /* ---- Settings button highlighted ---- */
    if (nav_mode == 1)
    {
        if (button_flags.cap_int) { button_flags.cap_int = 0; return 3; }
        if (button_flags.up_int || button_flags.down_int ||
            button_flags.left_int || button_flags.right_int)
        {
            button_flags.up_int = button_flags.down_int = 0;
            button_flags.left_int = button_flags.right_int = 0;
            nav_mode = 0;
            _RESTORE_SEL_ROW();
            _BTN_NONE();
        }
        return 0;
    }

    /* ---- Home button highlighted ---- */
    if (nav_mode == 2)
    {
        if (button_flags.cap_int) { button_flags.cap_int = 0; return 4; }
        if (button_flags.up_int || button_flags.down_int ||
            button_flags.left_int || button_flags.right_int)
        {
            button_flags.up_int = button_flags.down_int = 0;
            button_flags.left_int = button_flags.right_int = 0;
            nav_mode = 0;
            _RESTORE_SEL_ROW();
            _BTN_NONE();
        }
        return 0;
    }

    /* ---- Row navigation mode ---- */
    if (button_flags.up_int || button_flags.down_int)
    {
        button_flags.up_int = button_flags.down_int = 0;
        sel = sel ? 0 : 1;
        _RESTORE_SEL_ROW();
        return 0;
    }

    if (button_flags.left_int)
    {
        button_flags.left_int = 0;
        nav_mode = 1;
        _BOTH_ROWS_UNSEL();   /* deselect row — only one thing blue at a time */
        lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE);
        displayPNG1(&dev, "/fatfs/setting_s.png", LCD_HEIGHT, LCD_WIDTH,  14, 190);
        displayPNG1(&dev, "/fatfs/home_us.png",   LCD_HEIGHT, LCD_WIDTH, 200, 190);
        return 0;
    }

    if (button_flags.right_int)
    {
        button_flags.right_int = 0;
        nav_mode = 2;
        _BOTH_ROWS_UNSEL();   /* deselect row — only one thing blue at a time */
        lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE);
        displayPNG1(&dev, "/fatfs/setting.png", LCD_HEIGHT, LCD_WIDTH,  14, 190);
        displayPNG1(&dev, "/fatfs/home.png",    LCD_HEIGHT, LCD_WIDTH, 200, 190);
        return 0;
    }

    if (button_flags.cap_int)
    {
        button_flags.cap_int = 0;
        return (sel == 0) ? 1 : 2;
    }

#undef _ROW1_SEL
#undef _ROW1_UNSEL
#undef _ROW2_SEL
#undef _ROW2_UNSEL
#undef _DRAW_ARROWS
#undef _RESTORE_SEL_ROW
#undef _BOTH_ROWS_UNSEL
#undef _BTN_NONE
    return 0;
}

/* ------------------------------------------------------------------
 * dateTimeBLE
 * Handles the BLE time-sync UI flow:
 *
 *   State 0 – "Please Pair" screen
 *             Advertising. Waits for a BLE connection.
 *             30-second timeout → back to time source menu.
 *             Left button       → cancel.
 *             On connect        → draw "Updating" screen, go to state 1.
 *
 *   State 1 – "Updating Date and Time / Please Wait..." screen
 *             Connected. Waits for time write from nRF Connect / Android.
 *             60-second timeout → back to settings menu.
 *             On disconnect     → redraw "Please Pair", back to state 0.
 *             On ble_time_received → finish, back to settings menu.
 *
 * Returns: 0=active, 1=time set OK, 2=timeout/back, 3=cancelled
 * ------------------------------------------------------------------ */
static uint8_t dateTimeBLE(uint8_t execute_once)
{
    static uint8_t  ble_state = 0;
    static int64_t  t0_sec    = 0;

#define _DRAW_PAIR_SCREEN() do { \
    lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/bt_pair.png", LCD_HEIGHT, LCD_WIDTH, 66, 65); \
    displayStringBold(&dev, 63, 162, "Please Pair Xaliva Device", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
    displayStringBold(&dev, 69, 182, "with Your Smart Phone",     ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
} while(0)

#define _DRAW_UPDATING_SCREEN() do { \
    lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE); \
    displayPNG1(&dev, "/fatfs/cal_update.png", LCD_HEIGHT, LCD_WIDTH, 120, 55); \
    displayStringBold(&dev,   60, 155, "Updating Date and Time", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE); \
    displayStringRegular(&dev, 110, 178, "Please Wait...",        ST7789_COLOR_GRAY,  ST7789_COLOR_WHITE); \
} while(0)

    /* Helper: apply received BLE time payload to STM32 + ESP32 */
    #define _APPLY_BLE_TIME() \
    do { \
        uint8_t _pl[8] = {0}; \
        if (ble_time_sync_get_payload(_pl)) { \
            stm32hdr_t _hdr = { \
                .flag           = FLAG_BYTE, \
                .cmd            = CMD_SET_TIME, \
                .status         = 0, \
                .sequencenumber = (uint16_t)(current_sequence + 1), \
                .length         = 8, \
            }; \
            send_command(&_hdr, _pl, 8); \
            printf("BLE: CMD_SET_TIME sent from UI task\n"); \
            vTaskDelay(pdMS_TO_TICKS(200)); \
            stm32_get_time(); \
            event_flags.get_time_received = 0; \
            for (int _i = 0; _i < 200; _i++) { \
                if (event_flags.get_time_received) break; \
                vTaskDelay(pdMS_TO_TICKS(10)); \
            } \
            printf("BLE: get_time_received = %d\n", event_flags.get_time_received); \
        } \
        get_time_esp32(); \
    } while(0)

    if (execute_once)
    {
        /* Bracketing this screen's fd usage the same way firmwareBLE() (BLE
         * OTA) already does -- see debug_dump_open_fds()'s own comment and
         * ble_do_init()/ble_do_deinit() in ble_time_sync.c for why: chasing
         * whether repeated "Update via Bluetooth" cycles leak a file
         * descriptor that later makes displayPNG1()'s fopen() calls fail. */
        debug_dump_open_fds("dateTimeBLE_entry");
        ble_state = 0;
        t0_sec    = esp_timer_get_time() / 1000000LL;
        _DRAW_PAIR_SCREEN();
        button_flags.left_int         = 0;
        button_flags.cap_int          = 0;
        event_flags.ble_time_received = 0;
        ble_time_sync_start_adv();
        return 0;
    }

    /* ── State 0: waiting for connection ──────────────────────────────── */
    if (ble_state == 0)
    {
        /* Cancel */
        if (button_flags.left_int)
        {
            button_flags.left_int = 0;
            ble_time_sync_stop_adv();
            return 3;
        }

        /* Write arrived before UI polled state 1 (fast device / slow LCD) */
        if (event_flags.ble_time_received)
        {
            printf("BLE: time received in state 0\n");
            event_flags.ble_time_received = 0;
            _APPLY_BLE_TIME();
            ble_time_sync_stop_adv();
            debug_dump_open_fds("dateTimeBLE_after_apply_state0");
            return 1;
        }

        /* Connected → switch to "Updating" screen */
        if (ble_time_sync_is_connected())
        {
            ble_state = 1;
            t0_sec    = esp_timer_get_time() / 1000000LL;
            _DRAW_UPDATING_SCREEN();
            return 0;
        }

        /* 30-second timeout */
        if ((esp_timer_get_time() / 1000000LL - t0_sec) >= 30)
        {
            ble_time_sync_stop_adv();
            return 2;
        }

        return 0;
    }

    /* ── State 1: connected, waiting for time write ───────────────────── */
    if (ble_state == 1)
    {
        /* Time written successfully (still connected) */
        if (event_flags.ble_time_received)
        {
            event_flags.ble_time_received = 0;
            _APPLY_BLE_TIME();
            ble_time_sync_stop_adv();
            debug_dump_open_fds("dateTimeBLE_after_apply_state1_connected");
            return 1;
        }

        /* Disconnected — Android disconnects after write.
         * Wait briefly in case the callback just set ble_time_received. */
        if (!ble_time_sync_is_connected())
        {
            vTaskDelay(pdMS_TO_TICKS(300));
            if (event_flags.ble_time_received)
            {
                event_flags.ble_time_received = 0;
                _APPLY_BLE_TIME();
                ble_time_sync_stop_adv();
                debug_dump_open_fds("dateTimeBLE_after_apply_state1_disconnected");
                return 1;
            }
            ble_state = 0;
            t0_sec    = esp_timer_get_time() / 1000000LL;
            _DRAW_PAIR_SCREEN();
            return 0;
        }

        /* 60-second timeout → back to settings */
        if ((esp_timer_get_time() / 1000000LL - t0_sec) >= 60)
        {
            ble_time_sync_stop_adv();
            return 2;
        }

        return 0;
    }

#undef _DRAW_PAIR_SCREEN
#undef _DRAW_UPDATING_SCREEN
    return 0;
}

/*
 * @brief intialize the settting menu and run the selected button
 * @return state
 */
void lcdSetting()
{
	static uint8_t status=0;;
	static bool shutdown_screen=0,shutdown_ok=0,home_set=0;
	if(machine->executeOnce)
	{
		nvs_get_sound_setting(setting_state[0]);
		nvs_get_brightness_setting(setting_state[1]);
		event_flags.machine_currentstate=3;
		button_flags.down_int=0;button_flags.right_int=0;button_flags.left_int=0;button_flags.cap_int=0;button_flags.up_int=0;
		event_flags.Longpress_shutdown=0;
		status=settingMainlist(2);
		store_stm32_version(&local_version[0]);
		shutdown_screen=0;shutdown_ok=0;home_set=0;
		uint8_t temp_payload[10]={0};
		memcpy(temp_payload,&log_bootupstatus,sizeof(logging_status));
		if(event_flags.tempfileopen==0)
		{
			open_templog();
		}
		uint8_t payload[3]={0};
		payload[0]=temp_payload[0];
		payload[1]=temp_payload[1];
		payload[2]=0x00;
		devicetemp_log(5,payload,3);
	}
	if(shutdown_screen)
	{
		if(button_flags.right_int)
		{
			button_flags.right_int=0;
			home_set=1;
			shutdown_ok=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			return;

		}
		if(button_flags.left_int)
		{
			button_flags.left_int=0;
			home_set=0;
			shutdown_ok=1;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			return;
		}
		if(button_flags.cap_int)
		{
			button_flags.cap_int=0;
			if(shutdown_ok)
			{
//				uint8_t temp_payload[10]={0};
//				memcpy(temp_payload,&log_bootupstatus,sizeof(logging_status));
//				uint8_t payload[3]={0};
//				payload[0]=temp_payload[0];
//				payload[1]=temp_payload[1];
//				payload[2]=0x00;
//				devicetemp_log(5,payload,3);
				lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
				event_flags.shutdown_count=350;
				home_set=0;
				shutdown_ok=0;
				shutdown_screen=0;
				return;
			}
			if(home_set)
			{
				uint8_t temp_payload[10]={0};
				memcpy(temp_payload,&log_bootupstatus,sizeof(logging_status));
				uint8_t payload[3]={0};
				payload[0]=temp_payload[0];
				payload[1]=temp_payload[1];
				payload[2]=0x01;
				devicetemp_log(5,payload,3);
				home_set=0;
				shutdown_ok=0;
				shutdown_screen=0;
				Count_clear=0;
				transitionToState(machine,statemainscreen);
				button_flags.cap_int=0;
			}
		}
	}
	else
	{
		switch(status)
		{
			case 0:
				status = settingMainlist(0);
				break;
			case 1:
				status = dateTime(0);
				break;
			case 2:
				status = updateSoftware(0);
				break;
			case 3:
				status = updateSupport(0);
				break;
			case 4:
			{
				uint8_t r = timeUpdateMenu(0);
				if      (r == 1) { dateTime(1);        status = 1; } /* Manual */
				else if (r == 2) { dateTimeBLE(1);     status = 5; } /* BT     */
				else if (r == 3) { settingMainlist(1); status = 0; } /* Back   */
				else if (r == 4) { transitionToState(machine, statemainscreen); }
				break;
			}
			case 5:
			{
				uint8_t r = dateTimeBLE(0);
				if      (r == 1)           { settingMainlist(1); status = 0; } /* Done  */
				else if (r == 2 || r == 3) { timeUpdateMenu(1);  status = 4; } /* Back  */
				break;
			}
			default:
				break;
		}
	}
	if(event_flags.shutdown_count==240 ||event_flags.Longpress_shutdown)
	{
		if(event_flags.Longpress_shutdown)
		{
			//			printf("long_press is detected..\n");
			event_flags.Longpress_shutdown=0;
		}
		if(shutdown_screen==0)
		{
			event_flags.shutdown_count=241;
			shutdown_screen_appear();
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			shutdown_screen=1;
			shutdown_ok=1;
			vTaskDelay(500/portTICK_PERIOD_MS);
			button_flags.cap_int=0;
		}
	}
}
/**
 * @brief  This will update runtest log on display and transfer log functionality .

 * @return void
 */
void lcdFilevault()
{
	static bool home_select=0,log_screen=0,file_vault=0,shutdown_screen=0,shutdown_ok=0;
	static uint16_t id_no=0,select_id_no=0,testcount_1=0;
	static uint8_t row_no=0;
	static int8_t row_select=0;
	if(machine->executeOnce)
	{
		uint8_t payload[3]={0};
		if(event_flags.tempfileopen==0)
		{
			open_templog();
		}
		devicetemp_log(6,payload,1);
		file_vault_dashboard_screen=0;
		printf("Entered file vault screen , testcount : %05d\n",testcount);
		button_flags.down_int=0;button_flags.right_int=0;button_flags.left_int=0;button_flags.cap_int=0;button_flags.up_int=0;
		event_flags.machine_currentstate=4;
		shutdown_screen =0;
		shutdown_ok=0;
		lcdDrawFillRect(&dev,0,21,320,240,ST7789_COLOR_WHITE);
		lcdDrawFillRect(&dev,0,105,290,107,ST7789_COLOR_LGRAY);
		lcdDrawFillRect(&dev,0,144,290,146,ST7789_COLOR_LGRAY);
		lcdDrawFillRect(&dev,0,183,290,185,ST7789_COLOR_LGRAY);
	/**********testid one********************************/
		displayStringBold(&dev,130,32,"File Vault",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringBold_19(&dev,15,191,"Xaliva Device ID",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringRegular(&dev,19,212,device_srno,ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
		displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
		id_no=nvs_get_store_testid();
		select_id_no = id_no;
		if(testcount>=200)
			testcount_1=200;
		else
			testcount_1 = select_id_no;
		if(id_no==0)
		{

			displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
			vTaskDelay(10/portTICK_PERIOD_MS);
			id_no=nvs_get_store_testid();
			if(id_no==0)
				return;
		}
		if(testcount_1==1)
		{
			UpdateRow1(1,id_no,0);
			displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
		}
		/**********************************************/
		else if(testcount_1==2)
		{
			UpdateRow1(1,id_no,0);
			UpdateRow2(0,id_no-1,0);
			displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
		}
		/*******************************************************/
		else if(testcount_1>2)
		{
			UpdateRow1(1,id_no,0);
			UpdateRow2(0,id_no-1,0);
			UpdateRow3(0,id_no-2,0 );
			displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
		}
		store_stm32_version(&local_version[0]);
		row_no=1;
		row_select=0;
		log_screen =0;file_vault=0;
	}
	if(button_flags.right_int) 	 //changes on 04-09
	{
		button_flags.right_int=0;
		if(shutdown_screen)
		{
			home_select=1;
			shutdown_ok=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
		 	return;
		}
		if(log_screen ==0 && home_select ==0)
		{
			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
			home_select=1;
			if(id_no>0)
			{
				if(row_select==0||row_select==-1)
				{
					UpdateRow1(0,id_no,0);
				}
				else if(row_select==1)
				{
					if(testcount_1>1)
						UpdateRow2(0,id_no,0);
				}
				else if(row_select==2 || row_select==3)
				{	row_select =2;
				if(testcount_1>2)
					UpdateRow3(0,id_no,0);
				}
			}
		}
		else if(log_screen ==0 && home_select ==1)
		{
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
			home_select=0;
			if(id_no>0)
			{
				if(row_select==0||row_select==-1)
				{
					UpdateRow1(1,id_no,0);
				}
				else if(row_select==1)
				{
					if(testcount_1>1)
						UpdateRow2(1,id_no,0);
				}
				else if(row_select==2 || row_select==3)
				{	row_select =2;
				if(testcount_1>2)
					UpdateRow3(1,id_no,0);
				}
			}
		}
	}
	if(button_flags.left_int)
	{
		button_flags.left_int=0;
		if(shutdown_screen)
		{
			printf("leftint shutdown screen");
			home_select=0;
			shutdown_ok=1;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			return;
		}
		if(log_screen ==0 && home_select ==1)
		{
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
			home_select=0;
			if(id_no>0)
			{
				if(row_select==0||row_select==-1)
				{
					UpdateRow1(1,id_no,0);
				}
				else if(row_select==1)
				{
					if(testcount_1>1)
						UpdateRow2(1,id_no,0);
				}
				else if(row_select==2 || row_select==3)
				{	row_select =2;
					if(testcount_1>2)
						UpdateRow3(1,id_no,0);
				}
			}
		}
	}
	if(button_flags.down_int )
	{
		button_flags.down_int=0;
		if(shutdown_screen ||home_select )
		{
			return;
		}
		if(log_screen)
		{
			if(row_no<testcount_1)
			{
				row_no++;
			}
			else
			{
				return;
			}
			if(id_no>1)
				id_no--;
			else
				return;
			if(row_select < 2)
			{
				row_select++;
			}
			file_vault_dashboard =1;
			file_vault=0;

			select_id_no =id_no;
			button_flags.down_int=0;
			return;
		}
		if(select_id_no != id_no && (file_vault_dashboard_screen == 0))
		{
			row_no= row_no + (id_no - select_id_no);
			id_no = select_id_no;
		}
		if(testcount_1<=1)
			return;
		if(row_no==0)
		{
			row_no=1;
		}
		if(row_no<testcount_1)
		{
			row_no++;
		}
		else
		{
			return;
		}
		if(row_select>=3)
			row_select=2;
		if(row_select==-1)
			row_select=0;


		row_select++;


		if(row_select==1 || row_select==0)
		{
			row_select=1;
			id_no=id_no-1;
			UpdateRow1(0,id_no+1,0);
			UpdateRow2(1,id_no,0);
		}
		else if(row_select==2)
		{
			id_no=id_no-1;
			UpdateRow2(0,id_no+1,0);
			UpdateRow3(1,id_no,0);
		}
		else if(row_select==3)
		{

			displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
			row_select=2;
			if(row_no<=testcount_1)
			{
				id_no = id_no-1;
				UpdateRow1(0,id_no+2,0);
				UpdateRow2(0,id_no+1,0);
				UpdateRow3(1,id_no,0);
			}

		}
		select_id_no = id_no;
		if(row_no>3)
		{
			displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
		}
		if(row_no>=testcount_1)
		{
			displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
		}
	}
	if(button_flags.up_int)
	{
		button_flags.up_int=0;
		if(shutdown_screen || home_select)
		{

			return;
		}
		if(log_screen)
		{
			if(row_no>0)
			{
				row_no--;
			}
			else
			{
				return;
			}
			if(row_no == 0)
				row_no =1;
			id_no++;
			if(id_no>testcount)
			{
				id_no = testcount;
				return;
			}
			if(row_select >= 0)
			{
				row_select--;
			}
			file_vault_dashboard =1;
			file_vault=1;

			select_id_no =id_no;
			return;
		}
		if(select_id_no != id_no && (file_vault_dashboard_screen == 0))
		{
			row_no= row_no - (select_id_no -id_no);
			id_no = select_id_no;
		}
		if(testcount_1<=1)
			return;
		if(row_no>0)
		{
			row_no--;
		}
		else{
			return;
		}
		if(row_no==0)
			row_no=1;

		if(row_select>=0)
			row_select--;

		printf("row=%d row_select=%d\n",row_no,row_select);
		if(row_select==1)
		{
			id_no=id_no+1;
			select_id_no =id_no;
			if(testcount >=3)
				UpdateRow3(0,id_no-1,0);
			if(testcount >=2)
				UpdateRow2(1,id_no,1);
		}
		if(row_select==0 || row_select ==-1)
		{
			row_select=0;
			if(row_no==1 )
			{
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
				if(id_no<nvs_get_store_testid())
				{
					id_no=id_no+1;
					if(testcount >=1)
					UpdateRow1(1,id_no,0);
					if(testcount >=2)
					UpdateRow2(0,id_no-1,0);
					if(testcount >=3)
					UpdateRow3(0,id_no-2,0);
					displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
					displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
				}

			}
			else
			{
				id_no=id_no+1;
				if(testcount >=3)
				UpdateRow3(0,id_no-2,0);
				if(testcount >=2)
				UpdateRow2(0,id_no-1,0);
				if(testcount >=1)
				UpdateRow1(1,id_no,0);
			}
			select_id_no =id_no;
		}
		if(testcount_1 -row_no >=3)
		{
			displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
		}
		return;
	}
	if(button_flags.cap_int)
	{
		button_flags.cap_int=0;
		if(shutdown_ok)
		{
//			uint8_t payload[2]={0};
//			payload[0]=0x01;
//			devicetemp_log(5,payload,1);
			printf("capint shutdown screen");
			lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
			event_flags.shutdown_count=350;
			home_select=0;
			shutdown_ok=0;
			shutdown_screen=0;
			file_vault_dashboard_screen=0;
			return;
		}
		if(home_select)
		{
			home_select=0;
			shutdown_ok=0;
			shutdown_screen=0;
			transitionToState(machine,statemainscreen);
			uint8_t payload[2]={0};
			payload[0]=0x01;
			devicetemp_log(6,payload,1);
		}
		else if(file_vault==1)
		{
			file_vault_dashboard_screen=0;
			printf("check at 410 \n");
			lcdDrawFillRect(&dev,0,21,320,240,ST7789_COLOR_WHITE);
			lcdDrawFillRect(&dev,0,105,290,107,ST7789_COLOR_LGRAY);
			lcdDrawFillRect(&dev,0,144,290,146,ST7789_COLOR_LGRAY);
			lcdDrawFillRect(&dev,0,183,290,185,ST7789_COLOR_LGRAY);
			/**********testid one********************************/
			displayStringBold(&dev,130,32,"File Vault",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

			if(row_select==0||row_select==-1)
			{
				printf("check here at 401 \n");
				UpdateRow1(1,id_no,0);
				/**********************************************/
				if(testcount_1>1)
					UpdateRow2(0,id_no-1,0);
				if(testcount_1>2)
					UpdateRow3(0,id_no-2,0);
				/*******************************************************/

			}
			else if(row_select==1)
			{
				printf("check here at 402 \n");
				UpdateRow1(0,id_no+1,0);
				UpdateRow2(1,id_no,0);
				if(testcount_1>2)
					UpdateRow3(0,id_no-1,0);
			}
			else if(row_select==2)
			{
				if(id_no == testcount)
				{
				printf("check here at 503 \n");
				UpdateRow1(1,id_no,0);
				/**********************************************/
				if(testcount_1>1)
					UpdateRow2(0,id_no-1,0);
				if(testcount_1>2)
					UpdateRow3(0,id_no-2,0);
				}
				else
				{
				printf("check here at 403 \n");
				UpdateRow1(0,id_no+2,0);
				UpdateRow2(0,id_no+1,0);
				UpdateRow3(1,id_no,0);
				}
			}
			else if(row_select==3)
			{
				if(id_no == testcount)
				{
					printf("check here at 503 \n");
					UpdateRow1(1,id_no,0);
					/**********************************************/
					if(testcount_1>1)
						UpdateRow2(0,id_no-1,0);
					if(testcount_1>2)
						UpdateRow3(0,id_no-2,0);
				}
				else
				{
					printf("check here at 404 \n");
					UpdateRow1(0,id_no+2,0);
					UpdateRow2(0,id_no+1,0);
					UpdateRow3(1,id_no,0);
				}
			}
			displayStringBold_19(&dev,15,191,"Xaliva Device ID",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,19,212,device_srno,ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
			if(row_no<=2)
			{
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
			}
			else
			{
				displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
			}
			if((nvs_get_store_testid()-testcount)==id_no)
				displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
			else
				displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
			file_vault=0;

			log_screen=0;
		}
		else if(row_select>=-1 && testcount>=1)
		{
			file_vault_dashboard = 1;

		}
	}
	if(button_flags.scroll_down )
	{
		if(home_select)
		{
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
			home_select=0;
		}
		if(shutdown_screen ==0)
		{
			if(row_no + 10 < testcount_1)
			{
				if(file_vault_dashboard_screen)
				{
					id_no -=10;
					row_no+=10;
					file_vault_dashboard=1;
				}
				else
				{
					id_no -=10;
					UpdateRow1(0,id_no+2,0);
					UpdateRow2(0,id_no+1,0);
					UpdateRow3(1,id_no,0);
					row_select=2;
					row_no+=10;
					select_id_no = id_no;
					displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
					displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
				}
			}
			else
			{
				if(testcount_1>=3)
				{
					row_no = testcount_1;
					if(testcount>200)
						id_no=testcount-200 +1;
					else
						id_no = 1;
					displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
					displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
					row_select=2;
					select_id_no = id_no;
					if(file_vault_dashboard_screen)
					{
						file_vault_dashboard=1;
					}
					else
					{
						UpdateRow1(0,id_no+2,0);
						UpdateRow2(0,id_no+1,0);
						UpdateRow3(1,id_no,0);
					}
				}
			}
		}
	}
	if(button_flags.scroll_up)
	{
		if(home_select)
		{
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,210,190);
			home_select=0;
		}
		if(shutdown_screen ==0)
		{
			if((row_no - 10)> 0)
			{
				if(file_vault_dashboard_screen)
				{
					id_no +=10;
					row_no-=10;
					file_vault_dashboard=1;
				}
				else
				{
					id_no +=10;
					select_id_no = id_no;
					UpdateRow1(1,id_no,0);
					UpdateRow2(0,id_no-1,0);
					UpdateRow3(0,id_no-2,0);
					row_select=0;
					row_no-=10;
					displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
					displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
				}
			}
			else
			{
				if(testcount_1>=3)
				{
					row_no =1;
					id_no = testcount;
					displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,65);
					displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,290,150);
					select_id_no = id_no;
					row_select=0;
					if(file_vault_dashboard_screen)
					{
						file_vault_dashboard=1;
					}
					else
					{
						UpdateRow1(1,id_no,0);
						UpdateRow2(0,id_no-1,0);
						UpdateRow3(0,id_no-2,0);
					}
				}
			}
		}
	}
	if(file_vault_dashboard)
	{
		char temp[50]="";
		char id[20]="";
		char res[5]="";
		char result_abs[20]="";
		uint8_t result=0,month_1=0,hr1,min;
		float curr_res=0;
		sprintf(temp,"ID%d,",id_no);
		sprintf(id,"Test ID #%05d",id_no);
		log_screen=1;
		if(file_vault_dashboard_screen==0)
		{
			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/bottom.png", LCD_HEIGHT,  LCD_WIDTH,0,180);
			displayStringBold_19(&dev,15,191,"Xaliva Device ID",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,19,212,device_srno,ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,247,194);
		}
		if(strstr(Log_track,temp))
		{
			char *data=strstr(Log_track,temp);
			char *res1=strstr(data,",")+1;
//			strncpy(res,res1,1);
			strncpy(result_abs,res1,strstr(res1,",")-res1);
			if(strlen(result_abs)<2)
			{
				result= atoi(result_abs);
			}
			else
			{
				result=4;
				if(strstr(result_abs,"|"))
				{
					sscanf(result_abs,"%d|%f",&result,&curr_res);
					if(result==0)
						result=6;
					else if(result==1)
						result=5;

					sprintf(result_abs,"%0.5f",curr_res);
				}
				else
					result=4;
			}
			char *timedata1=strstr(res1,",")+1;
			sprintf(res,"%c%c",timedata1[3],timedata1[4]);
			month_1=atoi(res);
			sprintf(res,"%c%c",timedata1[9],timedata1[10]);
			hr1=atoi(res);
			sprintf(res,"%c%c",timedata1[12],timedata1[13]);
			min = atoi(res);
			displayPNG1(&dev, result_transfer[result], LCD_HEIGHT,  LCD_WIDTH,16,27);
			displayStringBold_19(&dev,30,71,id,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			if(hr1==12)
				sprintf(temp,"%d:%02d pm",hr1,min);
			else if(hr1>12)
				sprintf(temp,"%d:%02d pm",hr1-12,min);
			else
				sprintf(temp,"%d:%02d am",hr1,min);
			displayStringRegular(&dev,31,94,temp,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			sprintf(temp,"%s %c%c 20%c%c",month_f[month_1],timedata1[6],timedata1[7],timedata1[0],timedata1[1]);
			displayStringRegular(&dev,31,115,temp,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			if(result==3)
				displayStringBold_19(&dev,159,139,"INCOMPLETE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			else if(result==0)
				displayStringBold_19(&dev,150,139,"NON-NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			else if(result==1 )
				displayStringBold_19(&dev,172,139,"NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			else if(result==2)
				displayStringBold_19(&dev,180,139,"INVALID",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			else if(result==4)
				displayStringBold_26(&dev,168,100,result_abs,ST7789_COLOR_CELEBLUE,ST7789_COLOR_WHITE);
			else if(result>=5)
				displayStringBold(&dev,188,64,result_abs,ST7789_COLOR_CELEBLUE,ST7789_COLOR_WHITE);

			file_vault=1;
			file_vault_dashboard=0;
			if(id_no == testcount )
			{
				lcdDrawFillRect(&dev,60,180,110,180,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,55);
			}
			else
			{
				if(testcount>=2)
					displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,292,55);
			}
			if((testcount_1 -row_no)==0)
				displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,295,145);
			else
			{
				if(testcount>=2)
					displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,145);
			}
		}
		else
		{

			displayPNG1(&dev, result_transfer[3], LCD_HEIGHT,  LCD_WIDTH,16,27);
			displayStringBold_19(&dev,30,71,id,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,31,94,"00:00 am",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringRegular(&dev,31,115,"Jan 01 2000",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayStringBold_19(&dev,159,139,"INCOMPLETE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			if(id_no == testcount )
			{
				lcdDrawFillRect(&dev,60,180,110,180,ST7789_COLOR_WHITE);
				displayPNG1(&dev, (char *)"/fatfs/up.png",LCD_HEIGHT,  LCD_WIDTH,295,55);
			}
			else
			{
				if(testcount>=2)
					displayPNG1(&dev, (char *)"/fatfs/up_s.png",LCD_HEIGHT,  LCD_WIDTH,292,55);
			}
			if((testcount_1 -row_no)==0)
			displayPNG1(&dev, (char *)"/fatfs/down.png",LCD_HEIGHT,  LCD_WIDTH,295,145);
			else
			{
				if(testcount>=2)
					displayPNG1(&dev, (char *)"/fatfs/down_s.png",LCD_HEIGHT,  LCD_WIDTH,292,145);
			}

			printf("check at 411 \n");
			file_vault=1;

			file_vault_dashboard =0;
		}
		file_vault_dashboard_screen=1;
	}
	if(event_flags.shutdown_count==240 ||event_flags.Longpress_shutdown)
	{
		if(event_flags.Longpress_shutdown)
		{
			event_flags.Longpress_shutdown=0;
		}
		if(shutdown_screen==0)
		{
			event_flags.shutdown_count=241;
			shutdown_screen_appear();
			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
			shutdown_screen=1;
			shutdown_ok=1;
			vTaskDelay(500/portTICK_PERIOD_MS);
			button_flags.cap_int=0;
		}
	}
}

/**
 * @brief Timer callback count shutdown
 *
 * @return None
 */
/******************************************************************************/
static void Shutdown_counter(TimerHandle_t xTimer)
{

	uint8_t state = event_flags.machine_currentstate;
	uint32_t cnt=0;
	/* Suspend the auto-shutdown countdown while a BLE OTA transfer or
	 * time-sync session is actually connected/in-flight. A full ESP32
	 * image transfer over BLE can run well past the ~300-tick (5 min)
	 * auto-shutdown threshold; without this guard the shutdown handler
	 * in Xaliva_UI_main.c fires mid-transfer, tears down the BLE
	 * connection, and the phone sees a peer-terminated disconnect
	 * (Android status=19) right in the middle of the OTA. */
	bool ble_busy = ble_ota_is_connected() ||
	                (ble_ota_get_phase() == BLE_OTA_PHASE_RECEIVING) ||
	                (ble_ota_get_phase() == BLE_OTA_PHASE_VERIFYING) ||
	                (ble_ota_get_phase() == BLE_OTA_PHASE_FLASHING) ||
	                ble_time_sync_is_connected();
	// Condition group for shutdown counter
	if (state == 2 && waiting_for_cartridge)
	{
		cartridge_timeout++;
	}
	if ((state == 1 || state == 3 || state == 4 ||
			event_flags.cartridge_screen_active ||
			event_flags.cartridge_remove ||
			event_flags.Poweron_self_test ||
			event_flags.Fatal_error) && !ble_busy)
	{

		if(state!=2)
		{
			cnt = ++event_flags.shutdown_count;   // pre-increment once
		}
		else
		{
			cnt = cartridge_timeout;
		}
		// Check buzzer condition only if cartridge_remove is true
		if (event_flags.cartridge_remove)
		{
			// Instead of performing modulo twice:
			// original: ((cnt+1)%60==0 || cnt%60==0)
			uint32_t next = cnt + 1;

			if (((cnt % 60 == 0) || (next % 60 == 0)) && cnt!=0)
			{
				event_flags.buzz_on = 1;
			}
		}
	}

	// Cartridge timeout counter

	if(event_flags.timerstart)
	{
		char temp[5]={0};
		if((cartridge_timeout>=1 && cartridge_timeout<=60)||(cnt>=1 && cnt<=60))
		{
			lcdDrawFillRect(&dev,140, 190,185,215 , ST7789_COLOR_WHITE);
			if(state==2)
				sprintf(temp,"%02d",(60-cartridge_timeout));
			else
				sprintf(temp,"%02d",(60-cnt));
			displayStringBold(&dev, 145, 195,temp, ST7789_COLOR_L_BLUE, ST7789_COLOR_WHITE);
		}
	}
	// Firmware update timeout counter
	if (state == 3 && firmware_update_timeout)
	{
		cartridge_timeout++;
	}

	if (event_flags.commmand_timeouton)
	{
		if (--event_flags.command_timeoutvalue==0)
		{
			Command_timeout = 1;
		}
	}

}
/******************************************************************************/
/**
 * @brief This will initialize the LCD UI task
 *
 * @return void
 */
/******************************************************************************/
uint8_t Shutdown_timer_init()
{
	if(xLCDTimer == NULL)
	{
		xLCDTimer = xTimerCreate("LCD UI Timer",pdMS_TO_TICKS(SHUTDOWN_DEVICE_TIMEOUT),pdTRUE,NULL,Shutdown_counter);
		if(xLCDTimer == NULL)
		{
			printf("Failed to create timer \n");
			return ESP_FAIL;
		}
		if( xTimerStart( xLCDTimer, 0 ) != pdPASS )
		{
			printf("Failed to start timer \n");
			return ESP_FAIL;
		}
	}
	else
	{
		printf("LCD UI Timer Task already running\n");
	}
	return ESP_OK;
}
