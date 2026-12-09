/*
 * cmd_flash.h
 *
 *  Created on: 16-June-2023
 *      Author: manav
 */

#ifndef ESP_XALIVA_FW_MAIN_CMD_FLASH_H_
#define ESP_XALIVA_FW_MAIN_CMD_FLASH_H_

#include "driver/spi_master.h"

#define LOG_CONFIG_ADDRESS			0			 // Log config starting address.
#define LOG_START_ADDRESS           0x1000       //  LOG address
#define LOG_CONFIG_SIZE				0x1000		 // Log config size is 4096 Bytes
#define LOG_SIZE                    0x4000       // 16 kB single test run log size
#define LOG_TRANSFER_CHUNK_SIZE     0x200        // 512 bytes
#define MAX_LOGS                    50
#define MAX_LOG_COUNT				0xFFFFFFFF   // Max Log count

typedef struct
{
    uint32_t address;
    uint32_t log_index;
    uint8_t chunk_count;
}spi_flash_logging_s;

void print_data_to_console(uint8_t *pData, int n);

uint8_t spiflash_convert_log_to_file(uint32_t address,char *filename);

uint8_t spi_flash_write_log_config(uint32_t logCount);

uint8_t spi_flash_get_log_count(uint32_t *pLogCount);

uint8_t spi_flash_erase_region(uint32_t address, uint32_t length);

uint8_t spi_flash_write_bytes(void *buffer, uint32_t address, uint32_t length);

uint8_t spi_flash_read_bytes(void *buffer, uint32_t address, uint32_t length);

int8_t external_flash_init(void);
void  delete_folder();
void creat_folder();
void file_copy(char *src, char  *dst);
void removedir_file();
void log_data(uint16_t testid,char *data);
void log_data_full(uint16_t testid,uint8_t *data,uint16_t size);
void register_external_flash(void);
void readdata();
void log_track(uint16_t testid, char *result);
void device_log(uint8_t,char *);
void log_track_read();
int8_t read_config_file();
void append_log();
void fileopen_full_data(uint16_t testid);
const char *get_current_test_log_path(void);
void fileclose_full_data();
void clearlog(uint16_t id);
void open_templog();
void devicetemp_log(uint8_t code, uint8_t *payload,uint16_t len);
void command_templog(uint8_t *payload,uint16_t len);
void close_templog();
void append_devicelog();
uint16_t get_fs_size();
void debug_dump_open_fds(const char *checkpoint);
#endif /* ESP_XALIVA_FW_MAIN_CMD_FLASH_H_ */
