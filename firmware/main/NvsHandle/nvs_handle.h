/*
 * nvs_handle.h
 *
 *  Created on: 18-Mar-2024
 *      Author: root
 */

#ifndef MAIN_NVSHANDLE_NVS_HANDLE_H_
#define MAIN_NVSHANDLE_NVS_HANDLE_H_
extern uint16_t testcount;
 void initialize_nvs(void);
 void nvs_get_set_bootloader_count();
 void nvs_store_testid(uint16_t );
 uint16_t nvs_get_store_testid(void);
 void nvs_set_brightness_setting(uint8_t state);
 uint8_t nvs_get_brightness_setting(char *state);
 void nvs_get_sound_setting(char *state);
 void nvs_set_sound_setting(uint8_t state);
 void nvs_store_battery(uint8_t);
 uint8_t nvs_restore_battery(void);
 void nvs_store_last_remove_id(uint16_t );
 uint16_t nvs_get_last_remove_id(void);
 void nvs_set_fatal_error();
 void nvs_get_fatal_error();
 void nvs_set_post_fail_count();
 void nvs_get_post_fail_count();
 void nvs_get_passthrough();
 void nvs_set_passthrough();
 void nvs_get_motor_error();
 void nvs_set_motor_error(uint8_t);
 void  nvs_get_overflow_bootup_counter();
 void  nvs_set_overflow_bootup_counter();
 void nvs_set_stm32parameter(uint8_t mode);
 uint8_t nvs_get_stm32parameter();
 void nvs_get_stm32_software_update_fail();
 void nvs_set_stm32_software_update_fail();
 typedef enum { NVS_FW_SAME = 0, NVS_FW_NEW = 1, NVS_FW_CHANGED = 2 } nvs_fw_cmp_t;
 #define NVS_FW_BLE_ESP32  0x01
 #define NVS_FW_BLE_STM32  0x02
 nvs_fw_cmp_t nvs_fw_name_check(const char *key, const char *name);
 void nvs_set_fw_ble(uint8_t mask);
 uint8_t nvs_take_fw_ble(void);
 void getnvsstatus();
 void register_nvs_commands(void);
#endif /* MAIN_NVSHANDLE_NVS_HANDLE_H_ */
