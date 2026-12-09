/**
 * @file OTA_update.c
 * @brief Handles STM32 firmware update, restore, verification, and jump-to-application
 *
 * This module manages OTA firmware transfer from ESP32 to STM32,
 * including SHA1 verification and factory restore support.
 */
#include "OTA_update.h"
#include "lcdModule/lcdModule.h"
#include "Xaliva_UI_main.h"      /* event_flags, stm32_bootloadermode/appmode, nvs_set_stm32_software_update_fail */
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PACKET_SIZE 2048
uint8_t Wait_SHAKEY_STM32=0;
uint8_t OTAPacket_ack =0;
uint8_t STM32_SHA1_KEY[20]={0};
uint8_t ESP32_SHA1_KEY[20]={0};
uint8_t ESP32_RESTORE_KEY[20]={0};
extern uint16_t current_sequence;
extern bool Command_timeout;


/**
 * @brief Restore STM32 firmware using factory image
 *
 * Reads the factory firmware binary from filesystem and sends it
 * to STM32 in fixed-size packets.
 */
void STM32_restore_fw()
{
	uint32_t image_size = get_file_size(STM32_FACTORY_FILE);
	const uint32_t NUMBER_OF_PACKETS = image_size/PACKET_SIZE;
	uint32_t size_of_last_sector = image_size%PACKET_SIZE;
	uint8_t payload[PACKET_SIZE]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_Application_Code_data,
			0,
			0,
			0,
			0,               	};
	FILE *fp1=fopen(STM32_FACTORY_FILE, "rb");
	int packetsPerStep = NUMBER_OF_PACKETS / 10;
	for (int j=0; j<NUMBER_OF_PACKETS; j++)
	{
		if(OTAPacket_ack==0)
		{
			size_t data_read = fread(payload, 1, PACKET_SIZE, fp1);
			if (data_read != PACKET_SIZE )
			{
				printf("READ FAIL..\n");
				/* File is no longer usable — close and abort. */
				fclose(fp1);
				return;
			}
			else
			{
				OTAPacket_ack = 1;
				header.sequencenumber = current_sequence+1;
				header.length = 2048;
				printf("data send..\n");
				send_command(&header, payload, PACKET_SIZE);
				vTaskDelay(2500/portTICK_PERIOD_MS);
			}
		}
		else
		{
			fclose(fp1);
			return;
		}
		if(j%packetsPerStep ==0 && j!=0)
		{
			int no = j/packetsPerStep;
			firmware_progress(no);
		}
	}
	if (size_of_last_sector)
	{
		header.sequencenumber = current_sequence+1;
		header.length = 2048;
		size_t data_read = fread(payload, 1, PACKET_SIZE, fp1);
		if(data_read!=0)
		{
			send_command(&header, payload, PACKET_SIZE);
		}
	}
	fclose(fp1);
return;
}

/**
 * @brief Update STM32 firmware using OTA update image
 *
 * Transfers the update firmware binary to STM32
 * and reports firmware update progress.
 */
void STM32_update_fw()
{
	uint32_t image_size = get_file_size(STM32_UPDATE_FILE);
	const uint32_t NUMBER_OF_PACKETS = image_size/PACKET_SIZE;
	uint32_t size_of_last_sector = image_size%PACKET_SIZE;
	uint8_t payload[PACKET_SIZE]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_Application_Code_data,
			0,
			0,
			0,
			0,               	};

FILE *fp1=fopen(STM32_UPDATE_FILE, "rb");
int packetsPerStep = NUMBER_OF_PACKETS / 10;
	for (int j=0; j<NUMBER_OF_PACKETS; j++)
	{
		if(OTAPacket_ack==0)
		{
			size_t data_read = fread(payload, 1, PACKET_SIZE, fp1);
			if (data_read != PACKET_SIZE )
			{
				printf("READ FAIL..\n");
				/* File is no longer usable — close and abort. */
				fclose(fp1);
				return;
			}
			else
			{
				OTAPacket_ack = 1;
				header.sequencenumber = current_sequence+1;
				header.length = 2048;
				printf("data send..\n");
				send_command(&header, payload, PACKET_SIZE);
				vTaskDelay(2500/portTICK_PERIOD_MS);
			}
		}
		else
		{
			fclose(fp1);
			return;
		}
		if(j%packetsPerStep ==0 && j!=0)
		{
			int no = j/packetsPerStep;
			firmware_progress(no);
		}
	}
	if (size_of_last_sector)
	{
		header.sequencenumber = current_sequence+1;
		header.length = 2048;
		size_t data_read = fread(payload, 1, PACKET_SIZE, fp1);
		if(data_read!=0)
		{
			send_command(&header, payload, PACKET_SIZE);
		}
		firmware_progress(10);
	}
	fclose(fp1);
return;
}

/**
 * @brief Calculate SHA1 hashes for factory and update firmware files from the flash
 */
void esp32_calculate_sha1()
{
	Compute_File_SHA1(STM32_FACTORY_FILE);
	Compute_File_SHA1(STM32_UPDATE_FILE);
}

/**
 * @brief Verify STM32 firmware update using SHA1 comparison
 *
 * @param key 0 = verify update image, 1 = verify factory image
 * @return 1 = success, 0 = SHA mismatch, 2 = command timeout
 */
uint8_t STM32_Verify_update(uint8_t key)//send us the key
{
	uint32_t image_size = 0;
	if(key==0)
	{
		image_size = get_file_size(STM32_UPDATE_FILE);
	}
	else
	{
		image_size = get_file_size(STM32_FACTORY_FILE);

	}
	uint8_t payload[4]={0};
	bzero((void *)STM32_SHA1_KEY,20);
	Wait_SHAKEY_STM32=0;
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_Application_Code_verify,
			0,
			0,
			0,
			0,};
	header.sequencenumber=current_sequence+1;
	header.length=4;
	payload[0]=image_size & 0xff;
	payload[1]=(image_size >> 8) & 0xff;
	payload[2]=(image_size >> 16) & 0xff;
	payload[3]=(image_size >> 24) & 0xff;
	send_command(&header, payload, 4);
	while(1)
	{
		if(Wait_SHAKEY_STM32)
		{
			break;
		}
		if(Command_timeout)
		{
			return 2;
//			break;
		}
	}
//	vTaskDelay(1500/portTICK_PERIOD_MS);
	int ret=0;
	if(key==0)
		 ret= memcmp(STM32_SHA1_KEY,ESP32_SHA1_KEY,20);
	else
		ret= memcmp(STM32_SHA1_KEY,ESP32_RESTORE_KEY,20);

	if(ret==0)
	{
		printf("key match \n");
		return 1;
	}
	else
	{
		printf("Key mismatch..\n" );
		return 0;
	}
}

/**
 * @brief Command STM32 to jump to application firmware
 */
void JumptoApp()//send us the key
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_Jump_To_App,
			0,
			0,
			0,
			0,};
	header.sequencenumber=current_sequence+1;
	send_command(&header, payload, 0);
}
/**
 * @brief Command STM32 to erase the flash.
 */
void eraseFlash()//send us the key
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_ERASE_FLASH,
			0,
			0,
			0,
			0,};
	header.sequencenumber=current_sequence+1;
	send_command(&header, payload, 0);
	vTaskDelay(1000/portTICK_PERIOD_MS);

}

/* ===========================================================================
 * Non-interactive STM32 update (BLE OTA flow)
 *
 * Mirrors the button-driven sequence in updateSoftware() (lcdModule.c,
 * firmware_update_col case 0 + the firmware_upload block) exactly, minus
 * every screen draw and OK-press wait — this version is meant to be called
 * from a background task once a new STM32_Update.bin has been staged,
 * whether that staging came from the PC/Ymodem console path or from the new
 * BLE OTA data channel.
 * ========================================================================= */
stm32_ota_result_t STM32_silent_update(void)
{
	esp32_calculate_sha1();
	stm32_bootloadermode();
	clean_struct();

	uint8_t ret = STM32_Verify_update(0);
	if (ret == 2)
		return STM32_OTA_VERIFY_TIMEOUT;

	if (ret == 1)
	{
		/* Already matches what's on the STM32 -- nothing to flash. */
		stm32_appmode();
		return STM32_OTA_ALREADY_UP_TO_DATE;
	}

	/* Mismatch: flash it, retrying up to twice on a failed re-verify,
	 * exactly like the interactive flow does. */
	for (uint8_t retry = 0; retry < 2; retry++)
	{
		STM32_update_fw();
		vTaskDelay(500 / portTICK_PERIOD_MS);
		uint8_t v_ret = STM32_Verify_update(0);

		if (v_ret == 1)
		{
			esp32_calculate_sha1();
			stm32_appmode();
			vTaskDelay(5000 / portTICK_PERIOD_MS);
			vTaskDelay(300 / portTICK_PERIOD_MS);
			stm32_getversion();
			vTaskDelay(700 / portTICK_PERIOD_MS);
			event_flags.commmand_timeouton = 0;
			return STM32_OTA_OK;
		}

		stm32_bootloadermode();
		vTaskDelay(1000 / portTICK_PERIOD_MS);
	}

	nvs_set_stm32_software_update_fail();
	return STM32_OTA_FLASH_FAILED;
}

/* ===========================================================================
 * Update-check (BLE OTA CHECK opcode) -- see OTA_update.h
 * ========================================================================= */
void print_sha1_key(const uint8_t key[20])
{
	for (int i = 0; i < 20; i++)
		printf("%02x", key[i]);
	printf("\n");
}

fw_check_result_t STM32_check_key(uint32_t size, const uint8_t expected_sha1[20],
                                  uint8_t out_key[20])
{
	bzero(out_key, 20);

	/* Same preamble as STM32_silent_update(): the verify command is only
	 * answered from the STM32 bootloader. */
	stm32_bootloadermode();
	clean_struct();

	uint8_t payload[4] = {0};
	bzero((void *)STM32_SHA1_KEY, 20);
	Wait_SHAKEY_STM32 = 0;
	Command_timeout   = false;   /* clear any stale timeout from a previous command */
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_Application_Code_verify,
			0,
			0,
			0,
			0,};
	header.sequencenumber = current_sequence + 1;
	header.length = 4;
	/* The size comes from the phone (server binary length), NOT from a local
	 * file -- the device may not hold the new binary at all at check time.
	 * The STM32 hashes exactly this many bytes of its flash, so a different
	 * length or different content both yield a mismatch, as required. */
	payload[0] = size & 0xff;
	payload[1] = (size >> 8) & 0xff;
	payload[2] = (size >> 16) & 0xff;
	payload[3] = (size >> 24) & 0xff;
	send_command(&header, payload, 4);

	/* Bounded wait, unlike STM32_Verify_update()'s bare busy-loop: yield
	 * while polling, and add a hard 15s cap on top of the Command_timeout
	 * retry mechanism so a wedged flag can never hang the writer task. */
	for (int i = 0; ; i++)
	{
		if (Wait_SHAKEY_STM32)
			break;
		if (Command_timeout || i >= 1500)
		{
			stm32_appmode();
			return FW_CHECK_TIMEOUT;
		}
		vTaskDelay(pdMS_TO_TICKS(10));
	}

	memcpy(out_key, STM32_SHA1_KEY, 20);
	stm32_appmode();

	return (memcmp(out_key, expected_sha1, 20) == 0) ? FW_CHECK_MATCH
	                                                 : FW_CHECK_MISMATCH;
}

fw_check_result_t esp32_check_running_image(uint32_t size, const uint8_t expected_sha1[20],
                                            uint8_t out_key[20])
{
	bzero(out_key, 20);

	const esp_partition_t *running = esp_ota_get_running_partition();
	if (running == NULL || size == 0 || size > running->size)
	{
		printf("FW_CHECK: ESP32 size %lu invalid for partition (%s, %lu bytes)\n",
		       (unsigned long)size,
		       running ? running->label : "none",
		       running ? (unsigned long)running->size : 0UL);
		return FW_CHECK_MISMATCH;
	}

	uint8_t *buf = malloc(4096);
	if (buf == NULL)
		return FW_CHECK_MISMATCH;

	SHA1_CTX ctx;
	SHA1_Init(&ctx);
	for (uint32_t off = 0; off < size; )
	{
		uint32_t chunk = size - off;
		if (chunk > 4096)
			chunk = 4096;
		if (esp_partition_read(running, off, buf, chunk) != ESP_OK)
		{
			printf("FW_CHECK: partition read failed at offset %lu\n",
			       (unsigned long)off);
			free(buf);
			return FW_CHECK_MISMATCH;
		}
		SHA1_Update(&ctx, buf, chunk);
		off += chunk;
	}
	free(buf);
	SHA1_Final(&ctx, out_key);

	return (memcmp(out_key, expected_sha1, 20) == 0) ? FW_CHECK_MATCH
	                                                 : FW_CHECK_MISMATCH;
}

/* ===========================================================================
 * ESP32 self-update (streamed straight into the inactive OTA partition)
 * ========================================================================= */
static esp_ota_handle_t      s_esp32_ota_handle    = 0;
static const esp_partition_t *s_esp32_ota_partition = NULL;

bool esp32_ota_begin_update(size_t total_size)
{
	s_esp32_ota_partition = esp_ota_get_next_update_partition(NULL);
	if (s_esp32_ota_partition == NULL)
	{
		printf("ESP32 OTA: no inactive partition available\n");
		return false;
	}
	if (total_size == 0 || total_size > s_esp32_ota_partition->size)
	{
		printf("ESP32 OTA: image size %u exceeds partition size %lu\n",
		       (unsigned)total_size, (unsigned long)s_esp32_ota_partition->size);
		s_esp32_ota_partition = NULL;
		return false;
	}

	esp_err_t err = esp_ota_begin(s_esp32_ota_partition, total_size, &s_esp32_ota_handle);
	if (err != ESP_OK)
	{
		printf("ESP32 OTA: esp_ota_begin failed: %d\n", err);
		s_esp32_ota_handle    = 0;
		s_esp32_ota_partition = NULL;
		return false;
	}
	printf("ESP32 OTA: begin OK, target partition '%s'\n", s_esp32_ota_partition->label);
	return true;
}

bool esp32_ota_write_chunk(const uint8_t *data, size_t len)
{
	if (s_esp32_ota_handle == 0 || data == NULL || len == 0)
		return false;

	/* Diagnostic: prove whether esp_ota_write() itself is what's hanging,
	 * vs. something before/after it. Only the first handful of calls are
	 * logged so a healthy transfer doesn't get flooded -- if the device
	 * hangs again, whichever "write #N begin" is the LAST line printed
	 * (with no matching "write #N done") tells us exactly which call
	 * never returned. */
	static uint32_t s_dbg_call_count = 0;
	bool verbose = (s_dbg_call_count < 8);
	if (verbose)
		printf("ESP32 OTA: write #%lu begin, len=%u, handle=%lu\n",
		       (unsigned long)s_dbg_call_count, (unsigned)len,
		       (unsigned long)s_esp32_ota_handle);

	esp_err_t err = esp_ota_write(s_esp32_ota_handle, data, len);

	if (verbose)
		printf("ESP32 OTA: write #%lu done, err=%d\n",
		       (unsigned long)s_dbg_call_count, err);
	s_dbg_call_count++;

	if (err != ESP_OK)
	{
		printf("ESP32 OTA: esp_ota_write failed: %d\n", err);
		return false;
	}
	return true;
}

esp32_ota_result_t esp32_ota_finish_update(void)
{
	if (s_esp32_ota_handle == 0)
		return ESP32_OTA_END_FAILED;

	esp_err_t err = esp_ota_end(s_esp32_ota_handle);
	s_esp32_ota_handle = 0;
	if (err != ESP_OK)
	{
		printf("ESP32 OTA: esp_ota_end failed (image invalid?): %d\n", err);
		s_esp32_ota_partition = NULL;
		return ESP32_OTA_END_FAILED;
	}

	err = esp_ota_set_boot_partition(s_esp32_ota_partition);
	s_esp32_ota_partition = NULL;
	if (err != ESP_OK)
	{
		printf("ESP32 OTA: esp_ota_set_boot_partition failed: %d\n", err);
		return ESP32_OTA_SET_BOOT_FAILED;
	}

	printf("ESP32 OTA: image committed, will boot into it on next restart\n");
	return ESP32_OTA_OK;
}

void esp32_ota_abort_update(void)
{
	if (s_esp32_ota_handle != 0)
	{
		esp_ota_abort(s_esp32_ota_handle);
		s_esp32_ota_handle = 0;
	}
	s_esp32_ota_partition = NULL;
}

void esp32_ota_confirm_boot_ok(void)
{
	const esp_partition_t *running = esp_ota_get_running_partition();
	esp_ota_img_states_t   state;

	if (running == NULL)
		return;
	if (esp_ota_get_state_partition(running, &state) != ESP_OK)
		return;

	if (state == ESP_OTA_IMG_PENDING_VERIFY)
	{
		esp_ota_mark_app_valid_cancel_rollback();
		printf("ESP32 OTA: boot confirmed good, rollback cancelled\n");
	}
}
