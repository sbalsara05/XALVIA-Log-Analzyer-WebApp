/*
 * Xaliva_UI_main.h
 *
 *  Created on: 11-Nov-2024
 *      Author: root
 */

#ifndef MAIN_XALIVA_UI_MAIN_H_
#define MAIN_XALIVA_UI_MAIN_H_

/* Standard includes */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#include <time.h>
#include <sys/time.h>

/* FreeRTOS */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

/* ESP-IDF */
#include "driver/gpio.h"
#include "driver/uart.h"
#include "driver/ledc.h"
#include "esp_chip_info.h"
#include "esp_sleep.h"
#include "esp_flash.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_console.h"
#include "esp_vfs_dev.h"
#include "esp_vfs_fat.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "nvs.h"
#include "nvs_flash.h"

/* Third-party / project modules */
#include "STM32Communication/crc32.h"
#include "STM32Communication/stm_uart_comm.h"
#include "accelModule/accelerometer.h"
#include "batteryModule/battery.h"
#include "common_config.h"
#include "NvsHandle/nvs_handle.h"
#include "lcdModule/lcdModule.h"
#include "spiFlashModule/cmd_flash.h"
#include "spiFlashModule/filesystemModule.h"
#include "StateMachine/statemachine.h"
#include "OTA/OTA_update.h"
#include "version/version.h"
#include "linenoise/linenoise.h"
#include "argtable3/argtable3.h"


/* --------------------------------------------------------------------------
 * Global variables
 * -------------------------------------------------------------------------- */
extern Status_word Event_data;
extern common_event_flags event_flags;

extern uint16_t total_time;
extern uint16_t completed_time;

extern uint8_t  final_method;
extern uint8_t  final_delay;
extern float    cutoff_value;

extern uint32_t deviceid_data;
extern char     device_srno[20];

extern uint8_t  motor_full_err;
extern uint16_t current_sequence;

extern bool     waiting_for_cartridge;
extern uint16_t cartridge_timeout;

extern volatile bool Battery_CHG;
extern volatile bool update_battery;
extern volatile bool Count_clear;

extern struct State* statemainscreen;
extern struct State        *stateRuntest;
extern struct State        *stateSetting;
extern struct State        *stateFilevault;
extern struct StateMachine *machine;

extern uint8_t mute;
extern float   device_temp;
extern uint8_t stm32_temp;

extern stm32state_t last_status;

extern bool     run_test_log;
extern int8_t   Bypass_mode;
extern bool     first_data;
extern bool     last_data;

extern uint16_t optical_value_t0;
extern uint16_t optical_value_t10;
extern uint16_t optical_value_ledoff;

extern bool     Command_timeout;

/* --------------------------------------------------------------------------
 * Function prototypes
 * -------------------------------------------------------------------------- */
void stm32_bootloadermode(void);
void stm32_appmode(void);

void store_data(uint8_t  seqno,
                uint8_t  no,
                void    *payload,
                uint16_t delay,
                uint16_t checkbyte);

void switch_to_uart_raw_mode(void);

stm32state_t motor_calibration(uint16_t testid);
stm32state_t wait_for_cartridge(uint16_t testid);
stm32state_t cartridge_locking(uint16_t testid);
stm32state_t cartridge_misalign(uint16_t testid);
stm32state_t CartridgePresentCheck(uint16_t testid);
stm32state_t Sample_mixing_1(uint16_t testid);
stm32state_t optical_characterize(uint16_t testid);
stm32state_t sample_mixing_2(uint16_t testid);
stm32state_t Sample_loading(uint16_t testid);
stm32state_t data_collection(uint16_t testid);
stm32state_t cartridge_release_state(uint16_t testid);
stm32state_t Final_result(uint16_t testid);

void runtest_progress(void);

/**
 * @brief Reset all per-test state variables to their initial values.
 *
 * Must be called when a test is aborted or an unrecoverable error occurs so
 * the next test starts from a clean state.  These variables were previously
 * declared 'static' inside their respective state functions; moving them to
 * file scope makes them externally resettable.
 */
void reset_test_state(void);


#endif /* MAIN_XALIVA_UI_MAIN_H_ */
