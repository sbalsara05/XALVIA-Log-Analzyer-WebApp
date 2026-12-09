/*
 * filesystemModule.h
 *
 *  Created on: 21-Jun-2023
 *      Author: manav
 */

#ifndef RICOVR_XALIVA_FW_VOLANSYS_ESP32_FW_MAIN_SPIFLASHMODULE_FILESYSTEMMODULE_H_
#define RICOVR_XALIVA_FW_VOLANSYS_ESP32_FW_MAIN_SPIFLASHMODULE_FILESYSTEMMODULE_H_

#define FATFS_BASE_PATH                 "/fatfs"
// Mount path for the partition
#define PARTITION_LABEL                 "extflash"

#define PARTITION_LOG					"LOG"

uint8_t filesystem_init(void);

uint8_t check_file(char *fname);

uint32_t get_file_size(char *fname);

uint32_t calculateFileCRC(const char *filename);

void register_file_commands(void);

#define PAYLOAD_SIZE 2048
#define MOUNT_POINT "/fatfs"
#define MAX_RETRY 3

// Frame structure constants
#define START_BYTE '$' //0xA5
#define HEADER_FRAME 0x1A
#define DATA_FRAME 0x2A
#define END_FRAME 0x3A

#define END_BYTE '*'//0x3F
#define ACK_FRAME 0x4A
#define STOP_TRANSMISSION 0x5A

#define RxFail_imgDelete 0x6A
extern char Log_track[8192];

typedef struct  __attribute__((packed)) {
    uint8_t start_byte;
    uint8_t frame_type;
    uint8_t sequence_number;
    uint8_t dummy;
    uint16_t payload_length;
    uint8_t payload[PAYLOAD_SIZE];
    uint16_t crc;
    uint8_t end_byte;
} uart_frame_t;

typedef struct __attribute__((packed))  {

	uint16_t bootup_count_overflow:2;
	uint16_t reserverd_2: 3;
	uint16_t postfail_count:3;


	uint16_t brightness:2;
	uint16_t reserverd_1:1;
	uint16_t sound: 1;



	uint16_t STM32_parameter: 1;
	uint16_t passthrough: 1;
	uint16_t motor_error : 1;
	uint16_t fatal_error : 1;

	uint16_t bootupcount;
	uint16_t last_testid;
	uint16_t last_remove_testid;
	uint8_t battery_percentage;
	uint8_t charging_status;
}logging_status;
// Function declarations
void receive_frame_via_uart(FILE *ffd);
// esp_err_t init_fatfs();
void send_ack();
void send_stop_transmission();

#endif /* RICOVR_XALIVA_FW_VOLANSYS_ESP32_FW_MAIN_SPIFLASHMODULE_FILESYSTEMMODULE_H_ */
