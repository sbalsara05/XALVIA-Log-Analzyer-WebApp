/*
 * lcdModule.h
 *
 *  Created on: 09-Jun-2023
 *      Author: manav
 */

#ifndef VOLANSYS_ESP32_FW_MAIN_LCDMODULE_LCDMODULE_H_
#define VOLANSYS_ESP32_FW_MAIN_LCDMODULE_LCDMODULE_H_

#include <stdint.h>
#include "st7789.h"
#define	ST7789_COLOR_LGRAY        	0xC618
#define	ST7789_COLOR_WHITE        	0xFFFF
#define	ST7789_COLOR_RED          	0xF800
#define	ST7789_COLOR_BLACK        	0x0000
#define	ST7789_COLOR_GRAY         	0x8430
#define ST7789_COLOR_CELEBLUE	 	0x1A2f
#define ST7789_COLOR_L_BLUE			0x8538

#define BUTTON_NUM              	2
#define BUFFER_SIZE             	32
#define MIN_CNT                 	1
#define MAX_CNT                 	9
#define SHUTDOWN_DEVICE_TIMEOUT  	1000
#define LCD_STRING_LENGTH       	30
#define LCD_OFFSETX             	0
#define LCD_OFFSETY            	 	0
#define LCD_WIDTH               240
#define LCD_HEIGHT              320
void Backlit_init(void);
int8_t lcd_init(void);
void splashScreen();
void bootscreen();
void charging_enable();
void update_charging();
uint8_t Shutdown_timer_init(void);

uint8_t check_ui_images_available(void);

uint8_t displayPNG(TFT_t * dev, char * file, uint16_t width, uint16_t height);
typedef enum {
	IDLE=0,
    MOTOR_CALIBRATION,
    CARTRIDGE_WAIT,
    CARTRIDGE_LOCK,
	CARTRIDGE_PRESENT_CHECK,
	CARTRIDGE_MISALIGN,
    SAMPLE_MIX_1,
	OPTICAL_CHARACTERIZATION,
	SAMPLE_MIX_2,
	SAMPLE_LOADING,
	DATA_COLLECTION,
	CARTRIDGE_RELEASE,
	FINAL_RESULT,
} stm32state_t;
#define PACKED					__attribute__ ((__packed__))
typedef struct PACKED {
	uint8_t year;
	uint8_t month;
	uint8_t hours;
    uint8_t minutes;
    uint8_t mday;
    uint8_t amPM;                   // 0 - 24-hour format; else, AM/PM
} display_time;
typedef struct PACKED {
    bool buzz_on;
    bool wakeup;
    bool Longpress_shutdown;
    bool Device_turn;
    bool Poweron_self_test;
    bool Fatal_error;
    bool unplugged_screen;
    bool cartridge_screen_active;
    bool cartridge_remove;
    bool bootup_event;
    bool shutdown_screen_active;
    bool sound_enable;
    bool RTC_Invalid;
    bool stm32parameter;
    bool tempfileopen;
    bool commmand_timeouton;
    uint8_t command_timeoutvalue;
	uint16_t shutdown_count;
    uint8_t machine_currentstate;
    uint8_t brightness_level;
    int8_t postfail_count;
    uint16_t bootupcount;
    bool rtc_set;
    bool timerstart;
    bool get_time_received;  /* set by CMD_GET_TIME handler when a response
                                with actual payload (length >= 8) arrives */
    volatile bool ble_time_received; /* written by BLE host task, read by UI task — must be volatile */
    char hw_version[10];
    char st_hw_version[10];
    char st_fw_version[50];
}common_event_flags;
typedef struct PACKED {
 bool cap_int;
 bool up_int;
 bool down_int;
 bool right_int;
 bool left_int;
 bool scroll_up;
 bool scroll_down;
} button_event_flags;
extern TFT_t dev;
extern button_event_flags button_flags;
void set_brightness(uint8_t  );
void register_lcdDisplay(void);
void lcdMainScreen(void);
void lcdRunTest(void);
void lcdSetting(void);
void lcdFilevault(void);
void cleardisplay();
void clean_struct();
void remove_cartridge();
void shutdown_screen_appear();
void shutdown_screen_appear_cartridge();
void selftest_fail();
void runtime_error();
void fatal_errror();
void updatetimeon_Display();
void updatetemperature_Display();
void firmware_progress(uint8_t no);
uint8_t displayPNG1(TFT_t * dev, char * file, uint16_t width, uint16_t height,uint16_t _cc,uint16_t _rr);
#endif /* VOLANSYS_ESP32_FW_MAIN_LCDMODULE_LCDMODULE_H_ */
