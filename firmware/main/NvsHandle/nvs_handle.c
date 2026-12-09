/*
 * nvs_handle.c
 *
 *  Created on: 18-Mar-2024
 *      Author: root
 *
 * @file nvs_handle.c
 * @brief Handles Non-Volatile Storage (NVS) operations for system settings and status
 */
#include <stdint.h>
#include "nvs.h"
#include "common_config.h"
#include "nvs_flash.h"
#include "nvs_handle.h"
#include <string.h>
#include "Xaliva_UI_main.h"
#include "esp_console.h"

#define NVS_NAMESPACE "storage"
logging_status log_bootupstatus={0};
extern uint8_t mute;
uint16_t testcount=0;

/**
 * @brief Open an NVS handle with given namespace and mode
 * @param ns NVS namespace
 * @param mode NVS open mode (READONLY / READWRITE)
 * @return Valid NVS handle or 0 on failure
 */
static nvs_handle_t open_nvs_handle(const char *ns, nvs_open_mode mode)
{
    nvs_handle_t handle;
    if (nvs_open(ns, mode, &handle) != ESP_OK) {
        return 0;
    }
    return handle;
}

/**
 * @brief Initialize NVS flash and restore all stored system parameters
 */
void initialize_nvs(void)
{
	char temp[10]="";
	esp_err_t err = nvs_flash_init();
	if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND)
	{
		//		ESP_ERROR_CHECK( nvs_flash_erase() );
		err = nvs_flash_init();
	}
	ESP_ERROR_CHECK(err);

//	nvs_set_fatal_error();
//	event_flags.postfail_count=-1;
//	nvs_set_motor_error(0);
//	nvs_set_post_fail_count();

	nvs_get_set_bootloader_count();
	nvs_get_sound_setting(temp);
	nvs_get_brightness_setting(temp);
	nvs_get_fatal_error();
	nvs_get_post_fail_count();
	nvs_get_store_testid();
	nvs_get_passthrough();
	nvs_get_motor_error();
	nvs_get_store_testid();
	nvs_get_overflow_bootup_counter();
	nvs_get_last_remove_id();
	nvs_get_stm32parameter();

}
/**
 * @brief Refresh critical NVS status values
 */
void getnvsstatus()
{
	nvs_get_fatal_error();
	nvs_get_post_fail_count();
	nvs_get_motor_error();
}

/**
 * @brief Get overflow boot-up counter
 */
void  nvs_get_overflow_bootup_counter()
{
	uint8_t state = 0;
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return ;

	if (nvs_get_u8(handle, "ovcount", &state) != ESP_OK) {
		state = 0;
		nvs_set_u8(handle, "ovcount", state);
		nvs_commit(handle);
	}
	log_bootupstatus.bootup_count_overflow = state;
	nvs_close(handle);
}
/**
 * @brief Set STM32 software update failure flag
 */
void nvs_set_stm32_software_update_fail()
{
	uint8_t state=1;
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return;
	nvs_set_u8(handle, "stm32_update_fail", state);
	nvs_commit(handle);
	nvs_close(handle);
}

/**
 * @brief Get STM32 software update failure status
 */
 void nvs_get_stm32_software_update_fail()
 {
	 uint8_t state = 0;
	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return ;

	 if (nvs_get_u8(handle, "stm32_update_fail", &state) != ESP_OK) {
		 state = 0;
		 nvs_set_u8(handle, "stm32_update_fail", state);
		 nvs_commit(handle);
	 }
	 if(state)
	 {
		 event_flags.Poweron_self_test=1;
	 }
	 nvs_close(handle);
 }

/**
 * @brief Increment overflow boot-up counter
 */
void nvs_set_overflow_bootup_counter()
{
	uint8_t state=log_bootupstatus.bootup_count_overflow +1;
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return;

	nvs_set_u8(handle, "ovcount", state);

	nvs_commit(handle);
	nvs_close(handle);
}

/**
 * @brief Get passthrough enable status
 */
void nvs_get_passthrough()
{
	 uint8_t state = 0;
	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return ;

	 if (nvs_get_u8(handle, "passthrough", &state) != ESP_OK) {
		 state = 0;
		 nvs_set_u8(handle, "passthrough", state);
		 nvs_commit(handle);
	 }
	 log_bootupstatus.passthrough = state;
	 nvs_close(handle);
}


/**
 * @brief Enable passthrough mode
 */
void nvs_set_passthrough()
{
	 uint8_t state = 1;

	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return;

	 nvs_set_u8(handle, "passthrough", state);

	 nvs_commit(handle);
	 nvs_close(handle);
}

/**
 * @brief Get stored motor error status
 */
void nvs_get_motor_error()
{

	 uint8_t state = 0;
	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return ;

	 if (nvs_get_u8(handle, "motorerror", &state) != ESP_OK) {
		 state = 0;
		 nvs_set_u8(handle, "motorerror", state);
		 nvs_commit(handle);
	 }
	 printf("state=%d\n",state);
	 log_bootupstatus.motor_error = state;
	 nvs_close(handle);
}

/**
 * @brief Store motor error state
 * @param state Motor error flag
 */
void nvs_set_motor_error(uint8_t state)
{

	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return;

	nvs_set_u8(handle, "motorerror", state);

	nvs_commit(handle);
	nvs_close(handle);
}

/**
 * @brief Read bootloader counter from NVS, increment it, and handle overflow
 */
 void nvs_get_set_bootloader_count()
 {
	 nvs_handle_t my_handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!my_handle) return ;
	 uint32_t count = 0;
	 esp_err_t err = nvs_get_u32(my_handle, "bootUp",&count);
	 switch (err) {
	 	 case ESP_OK:
	 		if(count >= 65536)
	 		{
	 			nvs_set_overflow_bootup_counter();
	 		}
	 		count = (count >= 65535) ? 1 : count + 1;
	 		nvs_set_u32(my_handle, "bootUp",count);

	 		break;
	 	 case ESP_ERR_NVS_NOT_FOUND:
	 		 count=1;
	 		 nvs_set_u32(my_handle, "bootUp",count);

	 		 break;
	 	 default :
	 		 printf("Error (%s) reading!\n", esp_err_to_name(err));
	 }
	 log_bootupstatus.bootupcount= count;
	 event_flags.bootupcount=count;
	 nvs_close(my_handle);
 }

 /**
  * @brief Increment and store POST failure count
  */
 void nvs_set_post_fail_count()
 {
	  int8_t state = event_flags.postfail_count + 1;

	  nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	  if (!handle) return;

	  nvs_set_u8(handle, "post_fail", state);
	  printf("set_count=%d\n",state);
	  nvs_commit(handle);
	  nvs_close(handle);
 }

 /**
  * @brief Retrieve POST failure count and update fatal error state
  */
 void nvs_get_post_fail_count()
 {
	 uint8_t count = 0;
	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return ;

	 if (nvs_get_u8(handle, "post_fail", &count) != ESP_OK) {
		 count = 0;
		 nvs_set_u8(handle, "post_fail", count);
		 nvs_commit(handle);
	 }
	 printf("post_fail_count =%d\n",count);
	 log_bootupstatus.postfail_count = count;
	 event_flags.postfail_count = count;
	 if(event_flags.postfail_count>=5)
		 event_flags.Fatal_error=1;

	 nvs_close(handle);
//	 return count;
 }

 /**
  * @brief Store fatal error flag in NVS
  */
 void nvs_set_fatal_error()
 {
	 uint8_t state=1;
	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return;

	 /* Key must match nvs_get_fatal_error() — use lowercase "fatal_error" */
	 nvs_set_u8(handle, "fatal_error", state);
	 nvs_commit(handle);
	 nvs_close(handle);
 }

 /**
  * @brief Retrieve fatal error flag from NVS
  */
 void nvs_get_fatal_error()
 {
	 uint8_t state = 0;
	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return ;

	 if (nvs_get_u8(handle, "fatal_error", &state) != ESP_OK) {
		 state = 0;
		 nvs_set_u8(handle, "fatal_error", state);
		 nvs_commit(handle);
	 }
	 log_bootupstatus.fatal_error = state;
	 event_flags.Fatal_error=state;
	 nvs_close(handle);
 }

 /**
  * @brief Store test ID and increment test counter
  * @param testid Test identifier to store
  */
void nvs_store_testid(uint16_t testid)
{
	 nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	 if (!handle) return;

	 testcount++;
	 nvs_set_u16(handle, "Testid", testid);
//	 testcount=287;
	 nvs_set_u16(handle, "Testcount", testcount);
	 nvs_commit(handle);
	 nvs_close(handle);
}

/**
 * @brief Retrieve last stored test ID and test count
 * @return Last stored test ID
 */
uint16_t nvs_get_store_testid()
{
	uint16_t id = 0;
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READONLY);
	if (!handle) return 0;

	nvs_get_u16(handle, "Testid", &id);
	nvs_get_u16(handle, "Testcount", &testcount);
	printf("testcount = %d\n",testcount);

	nvs_close(handle);
	log_bootupstatus.last_testid=id;
	return id;
}

/**
 * @brief Store sound enable/disable setting
 * @param state 1 = sound ON, 0 = sound OFF
 */
void nvs_set_sound_setting(uint8_t state)
{
	if(state ==0)
	{ // mute=1;
		event_flags.sound_enable=0;
		log_bootupstatus.sound=1;
	}
	else { // mute=0;
		event_flags.sound_enable=1;
		log_bootupstatus.sound=0;
	}
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return;

	nvs_set_u8(handle, "sound", state);
	nvs_commit(handle);
	nvs_close(handle);
}

/**
 * @brief Retrieve sound setting from NVS
 * @param state Output string ("On" / "Off")
 */
void nvs_get_sound_setting(char *state)
{
	uint8_t sound=0;
	nvs_handle_t my_handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!my_handle) return;

	esp_err_t err = nvs_get_u8(my_handle, "sound",&sound);
	switch (err) {
		case ESP_OK:
//			printf("Done\n");
			break;
		case ESP_ERR_NVS_NOT_FOUND:
			nvs_set_sound_setting(1);
			sound=1;
			break;
		default :
			printf("Error (%s) reading!\n", esp_err_to_name(err));
	}
	if(sound==1)
	{
		strcpy(state,"On");
		event_flags.sound_enable=1;
		log_bootupstatus.sound=0;
	}
	else
	{
		strcpy(state,"Off");
		event_flags.sound_enable=0;
//		mute=1;
		log_bootupstatus.sound=1;
	}

	nvs_close(my_handle);
}

/**
 * @brief Store brightness level
 * @param state Brightness level (0–2)
 */
void nvs_set_brightness_setting(uint8_t state)
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);
	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
//		printf("Done\n");
	}
	err = nvs_set_u8(my_handle, "Brightness",state);
	if(err!=ESP_OK)
	{
		printf("flash write error..\n");
	}
	nvs_commit(my_handle);
	event_flags.brightness_level= state+1;
	log_bootupstatus.brightness=2-state;
	nvs_close(my_handle);
}

/**
 * @brief Retrieve brightness setting
 * @param state Output string ("High", "Med", "Low")
 * @return Brightness value
 */
uint8_t nvs_get_brightness_setting(char *state)
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	uint8_t brightness=0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);
	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
//				printf("Done\n");
	}
	err = nvs_get_u8(my_handle, "Brightness",&brightness);
	switch (err) {
		case ESP_OK:
			//				printf("Done\n");
			break;
		case ESP_ERR_NVS_NOT_FOUND:
			nvs_set_brightness_setting(2);
			brightness=2;
			break;
		default :
			printf("Error (%s) reading!\n", esp_err_to_name(err));
	}
	if(brightness==2)
	{
		log_bootupstatus.brightness=0;
		strcpy(state,"High");
	}
	else if(brightness==1)
	{
		log_bootupstatus.brightness=1;
		strcpy(state,"Med");
	}
	else
	{
		log_bootupstatus.brightness=2;
		strcpy(state,"Low");
	}
	event_flags.brightness_level=brightness+1;
	nvs_close(my_handle);
	return brightness ;
}

/**
 * @brief Store last measured battery percentage
 * @param battery Battery percentage
 *
 * Only writes to NVS when the value has changed to avoid unnecessary
 * flash wear (NVS has ~100k write cycles per sector).
 */
void nvs_store_battery(uint8_t battery)
{
	 static uint8_t last_stored_battery = 0xFF; /* sentinel: force first write */
	 if (battery == last_stored_battery) return;

	 nvs_handle_t my_handle;
	 esp_err_t err =0;
	 err = nvs_open("storage", NVS_READWRITE, &my_handle);
	 if (err != ESP_OK) {
		 printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
		 return;
	 }
	 err = nvs_set_u8(my_handle, "Battery",battery);
	 if(err!=ESP_OK)
	 {
		 printf("flash write error..\n");
	 }
	 else
	 {
		 nvs_commit(my_handle);
		 last_stored_battery = battery;
	 }
	 nvs_close(my_handle);
}

/**
 * @brief Restore last stored battery percentage
 * @return Battery percentage
 */
uint8_t nvs_restore_battery(void)
{
	uint8_t battery_temp=0;
	nvs_handle_t my_handle;
	esp_err_t err =0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);
		if (err != ESP_OK) {
			printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
		 } else {
			 //		 printf("Done\n");
		 }
		 err = nvs_get_u8(my_handle, "Battery",&battery_temp);
		 if(err!=ESP_OK)
		 {
			 printf("flash write error..\n");
		 }
		 nvs_close(my_handle);

		 return battery_temp;

}

/**
 * @brief Compare a firmware name against the one last recorded in NVS and
 *        record the new one when it differs.
 * @param key  NVS key (max 15 chars): "fw_esp" / "fw_stm"
 * @param name Running firmware name (ASCII)
 * @return NVS_FW_SAME (unchanged), NVS_FW_NEW (nothing recorded before) or
 *         NVS_FW_CHANGED (different from the recorded one). The new name is
 *         stored for NEW and CHANGED, and NVS is written only in those cases.
 */
nvs_fw_cmp_t nvs_fw_name_check(const char *key, const char *name)
{
	char stored[64] = {0};
	size_t len = sizeof(stored);
	nvs_fw_cmp_t res = NVS_FW_NEW;
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return NVS_FW_SAME;	/* can't tell: log nothing */

	if (nvs_get_str(handle, key, stored, &len) == ESP_OK)
	{
		res = (strncmp(stored, name, sizeof(stored) - 1) == 0) ? NVS_FW_SAME : NVS_FW_CHANGED;
	}
	if (res != NVS_FW_SAME)
	{
		char tmp[64] = {0};
		strncpy(tmp, name, sizeof(tmp) - 1);
		nvs_set_str(handle, key, tmp);
		nvs_commit(handle);
	}
	nvs_close(handle);
	return res;
}

/**
 * @brief Remember that a firmware update was delivered over BLE
 * @param mask NVS_FW_BLE_ESP32 and/or NVS_FW_BLE_STM32 (OR-ed into the flag)
 */
void nvs_set_fw_ble(uint8_t mask)
{
	uint8_t cur = 0;
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return;
	nvs_get_u8(handle, "fw_ble", &cur);
	cur |= mask;
	nvs_set_u8(handle, "fw_ble", cur);
	nvs_commit(handle);
	nvs_close(handle);
}

/**
 * @brief Read and clear the "updated via BLE" flag
 * @return Mask of NVS_FW_BLE_* bits that were set
 */
uint8_t nvs_take_fw_ble(void)
{
	uint8_t cur = 0;
	nvs_handle_t handle = open_nvs_handle(NVS_NAMESPACE, NVS_READWRITE);
	if (!handle) return 0;
	if (nvs_get_u8(handle, "fw_ble", &cur) == ESP_OK && cur != 0)
	{
		nvs_set_u8(handle, "fw_ble", 0);
		nvs_commit(handle);
	}
	else
	{
		cur = 0;
	}
	nvs_close(handle);
	return cur;
}

/**
 * @brief Store the last removed test ID in NVS
 * @param id Test ID to be stored
 */
void nvs_store_last_remove_id(uint16_t id)
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);
	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
		//		 printf("Done\n");
	}
	err = nvs_set_u16(my_handle, "Removeid",id);
	if(err!=ESP_OK)
	{
			printf("flash write error..\n");
	}
	nvs_commit(my_handle);
	nvs_close(my_handle);
}

/**
 * @brief Retrieve the last removed test ID from NVS
 * @return Last removed test ID
 */
uint16_t nvs_get_last_remove_id()
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	uint16_t id=0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);

	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
		//		 printf("Done\n");
	}
	 err = nvs_get_u16(my_handle, "Removeid",&id);
	 switch (err) {
	 case ESP_OK:
		 //			printf("Done\n");
		 break;
	 case ESP_ERR_NVS_NOT_FOUND:
		 id=0;
		 nvs_set_u16(my_handle, "Removeid",id);
		 break;
	 default :
		 printf("Error (%s) reading!\n", esp_err_to_name(err));
	 }
	 log_bootupstatus.last_remove_testid=id;
	nvs_close(my_handle);
	return id;
}

/**
 * @brief Get passthrough operating mode from NVS
 * @return Passthrough mode value
 */
uint8_t nvs_get_passthrough_mode()
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	uint8_t id=0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);

	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
		//		 printf("Done\n");
	}
	 err = nvs_get_u8(my_handle, "Passmode",&id);
	 switch (err) {
	 case ESP_OK:
		 //			printf("Done\n");
		 break;
	 case ESP_ERR_NVS_NOT_FOUND:
		 id=0;
		 nvs_set_u8(my_handle, "Passmode",id);
		 break;
	 default :
		 printf("Error (%s) reading!\n", esp_err_to_name(err));
	 }
	nvs_close(my_handle);
	return id;
}

/**
 * @brief Set passthrough operating mode
 * @param mode Passthrough mode value
 */
void nvs_set_passthrough_mode(uint8_t mode)
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);
	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
		//		 printf("Done\n");
	}
	err = nvs_set_u8(my_handle, "Passmode",mode);
	if(err!=ESP_OK)
	{
		printf("flash write error..\n");
	}
	nvs_commit(my_handle);
	nvs_close(my_handle);
}

/**
 * @brief Retrieve STM32 parameter value from NVS
 * @return STM32 parameter value
 */
uint8_t nvs_get_stm32parameter()
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	uint8_t id=0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);
	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
		//		 printf("Done\n");
	}
	err = nvs_get_u8(my_handle, "stm32parameter",&id);
	switch (err) {
	case ESP_OK:
		//			printf("Done\n");
		break;
	case ESP_ERR_NVS_NOT_FOUND:
		id=0;
		nvs_set_u8(my_handle, "stm32parameter",id);
		break;
	default :
		printf("Error (%s) reading!\n", esp_err_to_name(err));
	}
	log_bootupstatus.STM32_parameter=id;
	event_flags.stm32parameter=id;
	nvs_close(my_handle);
	return id;
}

/**
 * @brief Store STM32 parameter value to NVS
 * @param mode STM32 parameter value
 */
void nvs_set_stm32parameter(uint8_t mode)
{
	nvs_handle_t my_handle;
	esp_err_t err =0;
	err = nvs_open("storage", NVS_READWRITE, &my_handle);
	if (err != ESP_OK) {
		printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
	} else {
		//		 printf("Done\n");
	}
	err = nvs_set_u8(my_handle, "stm32parameter",mode);
	if(err!=ESP_OK)
	{
		printf("flash write error..\n");
	}
	nvs_commit(my_handle);
	nvs_close(my_handle);
}

/**
 * @brief Console command handler: erase the whole "storage" NVS partition
 *        (bootup/POST/motor-error counters and latched flags, sound/
 *        brightness/passthrough settings, test ID/count bookkeeping, the
 *        persisted battery percentage -- see initialize_nvs() for the full
 *        set of keys) and leave NVS re-initialized and ready to use again.
 *        Does not refresh any of the in-RAM mirrors of that state (event_flags,
 *        log_bootupstatus, battery_per, etc.) -- same as the existing
 *        esptool-based erase, a power cycle is needed afterward for those to
 *        pick up the now-defaulted values.
 *
 * @return ESP_OK on success, or the esp_err_t from nvs_flash_erase()/
 *         nvs_flash_init() on failure (also printed).
 */
static int nvs_erase_cmd(int argc, char **argv)
{
	esp_err_t err = nvs_flash_erase();
	if (err != ESP_OK)
	{
		printf("nvs_flash_erase failed: %s\n", esp_err_to_name(err));
		return ESP_FAIL;
	}
	err = nvs_flash_init();
	if (err != ESP_OK)
	{
		printf("nvs_flash_init (post-erase) failed: %s\n", esp_err_to_name(err));
		return ESP_FAIL;
	}
	printf("NVS erased\n");
	return ESP_OK;
}

/**
 * @brief Register the "nvs_erase" console command -- lets any serial
 *        terminal on UART0 (or the XalivaLogViewer app's DeviceFiles
 *        console channel) clear stored settings/calibration/latched error
 *        state without esptool, without a full-chip flash erase, and
 *        without disturbing the firmware or FATFS-held logs/images.
 */
void register_nvs_commands(void)
{
	const esp_console_cmd_t cmd =
	{
			.command = "nvs_erase",
			.help = "Erase the NVS partition (settings/calibration/latched errors) and reinitialize it.\n",
			.hint = NULL,
			.func = &nvs_erase_cmd,
	};
	ESP_ERROR_CHECK( esp_console_cmd_register(&cmd) );
}
