/*
 * cmd_flash.c
 *
 *  Created on: 16-June-2023
 *      Author: manav
 */

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <driver/spi_master.h>
#include <driver/gpio.h>
#include "esp_log.h"
#include "esp_console.h"
#include "esp_flash.h"
#include "esp_flash_spi_init.h"
#include "esp_partition.h"
#include "argtable3/argtable3.h"
#include "cmd_flash.h"
#include "common_config.h"

static const char *TAG = "SPIFLASH";

#define WORD_BYTES							4
#define FF_CHECK_COUNT                      5
#define MAX_BYTES                           256
#define MAX_READ_BYTES                      0x4000      //16 kB
#define DELAY                               10
#define START_ADDRESS                       0x100000	// Start address to check SPI flash validation(Not for logging)

#define ERASE_SECTOR_SIZE                   0x100000 // (1 MB)it should be multiplication of 4096
#define ERASE_DELAY                         10

#define SPI_FLASH_FREQ_MHZ                  40
#define SPI_FLASH_FREQ_MHZ_1                  20


/** Arguments used by 'spiflash' function */
static struct
{
	struct arg_str *data;
	struct arg_end *end;
} spiflash_write_args;

static struct
{
	struct arg_int *bytes;
	struct arg_end *end;
} spiflash_read_args;

static struct
{
	struct arg_int *log_num;
	struct arg_int *bytes;
	struct arg_end *end;
} spiflash_read_logs_args;

esp_flash_t* flash;

/**
 * @brief dump the data to the console
 *
 * @param pData   Data to dump
 *
 * @param n       Bytes to dump(should be multiplication 256)
 *
 * @return None
 */
void print_data_to_console(uint8_t *pData, int n)
{
	uint16_t clm = 0;
	uint8_t data;
	uint8_t sum;
	uint8_t vsum[16];
	uint8_t total = 0;
	uint32_t saddr = 0;
	uint32_t eaddr = n-1;

	printf("----------------------------------------------------------\n");
	uint16_t i;
	for (i=0;i<16;i++) vsum[i]=0;
	uint32_t addr;
	for (addr = saddr; addr <= eaddr; addr++)
	{
		data = pData[addr];
		if (clm == 0)
		{
			sum =0;
			printf("%05"PRIx32": ",addr);
		}

		sum+=data;
		vsum[addr % 16]+=data;

		printf("%02x ",data);
		clm++;
		if (clm == 16)
		{
			printf("|%02x \n",sum);
			clm = 0;
		}
	}
	printf("----------------------------------------------------------\n");
	printf("       ");
	for (i=0; i<16;i++)
	{
		total+=vsum[i];
		printf("%02x ",vsum[i]);
	}
	printf("|%02x \n\n",total);

}

/**
 * @brief This will initialise the SPI flash
 *
 * @return esp_flash_t structure
 */
static esp_flash_t* spi_flash_init(void)
{
	const spi_bus_config_t bus_config =
	{
			.sclk_io_num = SPI_FLASH_CLK_PIN,
			.mosi_io_num = SPI_FLASH_MOSI_PIN,
			.miso_io_num = SPI_FLASH_MISO_PIN,
			.quadhd_io_num = SPI_FLASH_HD_PIN
	};

	const esp_flash_spi_device_config_t device_config =
	{
			.host_id = SPI_FLASH_HOST,
			.cs_id = 0,
			.cs_io_num = SPI_FLASH_CS_PIN,
			.io_mode = SPI_FLASH_DIO,
			.freq_mhz = 40,
	};

	// Initialize the SPI bus
	ESP_ERROR_CHECK(spi_bus_initialize(SPI_FLASH_HOST, &bus_config, SPI_DMA_CH_AUTO));

	// Add device to the SPI bus
	esp_flash_t* ext_flash;
	ESP_ERROR_CHECK(spi_bus_add_flash_device(&ext_flash, &device_config));

	// Probe the Flash chip and initialize it
	esp_err_t err = esp_flash_init(ext_flash);
	if (err != ESP_OK)
	{
		ESP_LOGE(TAG, "Failed to initialize external Flash: %s (0x%x)", esp_err_to_name(err), err);
		return NULL;
	}

	// Print out the ID and size
	uint32_t id;
	ESP_ERROR_CHECK(esp_flash_read_id(ext_flash, &id));
	printf("Initialized external Flash, size=%d KB, ID=0x%x \n", ext_flash->size / 1024, id);

	return ext_flash;
}

/**
 * @brief This will initialise the  external SPI flash
 *
 * @return ESP_OK if success else ESP_FAIL
 */
int8_t external_flash_init(void)
{
	// Set up SPI bus and initialize the external SPI Flash chip
	flash = spi_flash_init();
	if (flash == NULL)
	{
		printf("Failed to init SPI flash \n");
		return ESP_FAIL;
	}
	return ESP_OK;
}

/**
 * @brief Write log Configuration(Log index) to the SPI flash chip
 *
 * @param logCount Log count to be write
 *
 * @return
 *      - ESP_OK: success
 *      - ESP_FAIL: Fail
 */
uint8_t spi_flash_write_log_config(uint32_t logCount)
{
	uint8_t ret = ESP_FAIL;
	ret = spi_flash_erase_region(LOG_CONFIG_ADDRESS,LOG_CONFIG_SIZE);
	if (ret != ESP_OK)
	{
		printf("Failed to erase LOG configuration\n");
		return ret;
	}
	ret =  spi_flash_write_bytes((uint8_t *)&logCount, LOG_CONFIG_ADDRESS, WORD_BYTES);
	if (ret != ESP_OK)
	{
		printf("Failed to read memory\n");
		return ret;
	}
	return ESP_OK;

}

/**
 * @brief Get log count from the SPI flash chip
 *
 * @param pLogCount Pointer to store logs count
 *
 * @return
 *      - ESP_OK: success
 *      - ESP_FAIL: Fail
 */
uint8_t spi_flash_get_log_count(uint32_t *pLogCount)
{
	uint8_t ret = ESP_FAIL;
	if(pLogCount == NULL)
	{
		printf("Null Pointer \n");
		return ESP_FAIL;
	}
	ret =  spi_flash_read_bytes(pLogCount, LOG_CONFIG_ADDRESS, WORD_BYTES);
	if (ret != ESP_OK)
	{
		printf("Failed to read memory\n");
		return ret;
	}
	return ESP_OK;

}

/**
 * @brief Erase data from the SPI flash chip
 *
 * @param address   Address to start erasing flash. Must be sector aligned.
 *
 * @param length    Length of region to erase. Must also be sector aligned(4096 bytes).
 *
 * @return
 *      - ESP_OK: success
 *      - ESP_ERR_NO_MEM: Buffer is in external PSRAM which cannot be concurrently accessed, and a temporary internal buffer could not be allocated.
 *      - or a flash error code if operation failed.
 */
uint8_t spi_flash_erase_region(uint32_t address, uint32_t length)
{
	if(flash == NULL)
	{
		printf("SPI flash not initialized \n");
		return ESP_FAIL;
	}
	if(esp_flash_erase_region(flash, address, length) != ESP_OK)
	{
		return ESP_FAIL;
	}
	return ESP_OK;
}

/**
 * @brief Read data from the SPI flash chip
 *
 * @param buffer    pointer to store read buffer
 *
 * @param address   Address on flash to read
 *
 * @param length    length(in bytes) to read
 *
 * @return
 *      - ESP_OK: success
 *      - ESP_ERR_NO_MEM: Buffer is in external PSRAM which cannot be concurrently accessed, and a temporary internal buffer could not be allocated.
 *      - or a flash error code if operation failed.
 */
uint8_t spi_flash_read_bytes(void *buffer, uint32_t address, uint32_t length)
{
	if(flash == NULL)
	{
		printf("SPI flash not initialized \n");
		return ESP_FAIL;
	}
	if(esp_flash_read(flash, buffer, address, length) != ESP_OK)
	{
		return ESP_FAIL;
	}
	return ESP_OK;
}

/**
 * @brief Write data to the SPI flash chip
 *
 * @param buffer    pointer to write buffer
 *
 * @param address   Address on flash to write
 *
 * @param length    length(in bytes) to write
 *
 * @return
 *      - ESP_OK: success
 *      - ESP_ERR_NO_MEM: Buffer is in external PSRAM which cannot be concurrently accessed, and a temporary internal buffer could not be allocated.
 *      - or a flash error code if operation failed.
 */
uint8_t spi_flash_write_bytes(void *buffer, uint32_t address, uint32_t length)
{
	if(flash == NULL)
	{
		printf("SPI flash not initialized \n");
		return ESP_FAIL;
	}
	if(esp_flash_write(flash, buffer, address, length) != ESP_OK)
	{
		return ESP_FAIL;
	}
	return ESP_OK;
}

/**
 * @brief This will write data to the SPI flash
 */
static int spiflash_write(int argc, char **argv)
{
	int nerrors = arg_parse(argc, argv, (void **) &spiflash_write_args);
	if (nerrors != 0)
	{
		arg_print_errors(stderr, spiflash_write_args.end, argv[0]);
		return ESP_FAIL;
	}
	if(flash == NULL)
	{
		printf("SPI flash not initialized \n");
		return ESP_FAIL;
	}

	esp_err_t ret = ESP_OK;
	uint16_t bytesToWrite = 0;
	uint8_t buf[MAX_BYTES] = {0};

	uint32_t totalReadBytes = START_ADDRESS;
	uint8_t count = 0;
	bool read_flag = false;

	bytesToWrite = strlen(spiflash_write_args.data->sval[0]);

	if (bytesToWrite > MAX_BYTES )
	{
		printf("Data length exceeded\n");
		ret = ESP_FAIL;
	}
	else
	{
		while(1)
		{
			memset(buf, 0, MAX_BYTES);
			ret =  spi_flash_read_bytes(buf, totalReadBytes, MAX_BYTES);
			if (ret != ESP_OK)
			{
				printf("Failed to read memory\n");
				ret = ESP_FAIL;
			}
			for(uint16_t i = 0; i < MAX_BYTES; i++)
			{
				totalReadBytes++;
				if(buf[i] == 0xFF)
				{
					count++;
					if(count >= FF_CHECK_COUNT)
					{
						ESP_LOGD(TAG, "Total bytes read %d",totalReadBytes);
						read_flag = true;
						break;
					}
				}
				else
				{
					count = 0;
				}
			}
			if(read_flag == true)
			{
				read_flag = false;
				break;
			}
			vTaskDelay(pdMS_TO_TICKS(DELAY));
		}
		memcpy(buf,spiflash_write_args.data->sval[0],bytesToWrite);
		uint32_t addrToWrite = (totalReadBytes - FF_CHECK_COUNT);
		ESP_LOGD(TAG, "address to write %d",addrToWrite);
		ret =  spi_flash_write_bytes(buf, addrToWrite, bytesToWrite);
		if (ret != ESP_OK)
		{
			printf("Failed to write data to the flash\n");
			ret = ESP_FAIL;
		}
		else
		{
			printf("Data written successfully to the external flash\n");
		}
	}

	return ret;
}

/**
 * @brief This will read data to the SPI flash
 */
static int spiflash_read(int argc, char **argv)
{
	int nerrors = arg_parse(argc, argv, (void **) &spiflash_read_args);
	if (nerrors != 0)
	{
		arg_print_errors(stderr, spiflash_read_args.end, argv[0]);
		return ESP_FAIL;
	}
	if(flash == NULL)
	{
		printf("SPI flash not initialized \n");
		return ESP_FAIL;
	}
	esp_err_t ret = ESP_OK;
	uint16_t bytesToRead = 0;
	uint8_t chunkToDump = 0;
	uint8_t buf[MAX_BYTES] = {0};

	bytesToRead = spiflash_read_args.bytes->ival[0];
	if((bytesToRead > MAX_READ_BYTES) || (bytesToRead == 0))
	{
		printf("Invalid bytes to read input\n");
		ret = ESP_FAIL;
	}
	else
	{
		if((bytesToRead%MAX_BYTES) != 0)
		{
			chunkToDump = bytesToRead/MAX_BYTES + 1;
		}
		else
		{
			chunkToDump = bytesToRead/MAX_BYTES;
		}
		for(uint8_t i = 0; i < chunkToDump; i++)
		{
			memset(buf, 0, MAX_BYTES);
			ret =  spi_flash_read_bytes(buf,((i*MAX_BYTES)+ START_ADDRESS),MAX_BYTES);
			if (ret != ESP_OK)
			{
				printf("Failed to read memory\n");
				ret = ESP_FAIL;
			}
			print_data_to_console(buf, MAX_BYTES);
		}
		printf("Flash data read successfully \n");
	}
	return ret;
}

/**
 * @brief This will read log from SPI flash & store it to file.
 *
 * @param address   Log Address
 *
 * @param filename  file name
 *
 * @return ESP_OK if success else ESP_FAIL
 */
uint8_t spiflash_convert_log_to_file(uint32_t address,char *filename)
{
	uint8_t ret = ESP_FAIL;
	uint8_t buf[LOG_TRANSFER_CHUNK_SIZE] = {0};
	FILE *fp = fopen(filename,"wb");
	if(fp == NULL)
	{
		printf("Error opening file \"%s\".\n", filename);
		return ESP_FAIL;
	}
	for(uint16_t i = 0; i < (LOG_SIZE/LOG_TRANSFER_CHUNK_SIZE); i++)
	{
		memset(buf, 0, LOG_TRANSFER_CHUNK_SIZE);
		ret =  spi_flash_read_bytes(buf,address,LOG_TRANSFER_CHUNK_SIZE);
		if (ret != ESP_OK)
		{
			printf("Failed to read memory\n");
			ret = ESP_FAIL;
		}
		fwrite(buf,1,sizeof(buf),fp);
		address += LOG_TRANSFER_CHUNK_SIZE;
		vTaskDelay(pdMS_TO_TICKS(DELAY));
	}
	fclose(fp);
	return ESP_OK;
}

/**
 * @brief This will get stored logs count from the SPI flash
 */
static int spiflash_get_logs_count(int argc, char **argv)
{
	uint32_t log_count = 0;
	if(spi_flash_get_log_count(&log_count) != ESP_OK)
	{
		printf("Failed to get number of logs \n");
		return ESP_FAIL;
	}
	if(log_count == MAX_LOG_COUNT)
	{
		log_count = 0;
	}
	printf("\n Total Logs stored in SPI flash : %ld \n",log_count);
	return ESP_OK;
}

/**
 * @brief This will read logs from the SPI flash
 */
static int spiflash_read_logs(int argc, char **argv)
{
	int nerrors = arg_parse(argc, argv, (void **) &spiflash_read_logs_args);
	if (nerrors != 0)
	{
		arg_print_errors(stderr, spiflash_read_logs_args.end, argv[0]);
		return ESP_FAIL;
	}
	if(flash == NULL)
	{
		printf("SPI flash not initialized \n");
		return ESP_FAIL;
	}
	esp_err_t ret = ESP_OK;
	uint16_t bytesToRead = 0;
	uint8_t buf[LOG_TRANSFER_CHUNK_SIZE] = {0};

	bytesToRead = spiflash_read_logs_args.bytes->ival[0];
	uint8_t log_num = spiflash_read_logs_args.log_num->ival[0];

	if((log_num  > MAX_LOGS) || (log_num == 0))
	{
		printf("Invalid log number input\n");
		ret = ESP_FAIL;
	}
	else if((bytesToRead > MAX_READ_BYTES) || (bytesToRead == 0))
	{
		printf("Invalid bytes to read input\n");
		ret = ESP_FAIL;
	}
	else
	{
		uint32_t log_count = 0;
		if(spi_flash_get_log_count(&log_count) != ESP_OK)
		{
			printf("Failed to get number of logs \n");
			return ESP_FAIL;
		}
		if(log_count == MAX_LOG_COUNT)
		{
			log_count = 0;
		}
		if(log_num > log_count)
		{
			printf("Log not available \n");
			return ESP_FAIL;
		}
		uint32_t read_addr = (((log_num - 1)*LOG_SIZE) + LOG_START_ADDRESS);
		uint8_t chunkToDump = 0;
		if((bytesToRead%LOG_TRANSFER_CHUNK_SIZE) != 0)
		{
			chunkToDump = bytesToRead/LOG_TRANSFER_CHUNK_SIZE + 1;
		}
		else
		{
			chunkToDump = bytesToRead/LOG_TRANSFER_CHUNK_SIZE;
		}
		for(uint8_t i = 0; i < chunkToDump; i++)
		{
			memset(buf, 0, LOG_TRANSFER_CHUNK_SIZE);
			ret =  spi_flash_read_bytes(buf,read_addr,LOG_TRANSFER_CHUNK_SIZE);
			if (ret != ESP_OK)
			{
				printf("Failed to read memory\n");
				ret = ESP_FAIL;
			}
			print_data_to_console(buf, LOG_TRANSFER_CHUNK_SIZE);
			read_addr += LOG_TRANSFER_CHUNK_SIZE;
		}
		printf("Logs read data read successfully \n");
	}
	return ret;
}

/**
 * @brief This will erase the 4MB data of the SPI flash
 */
static int spiflash_erase(int argc, char **argv)
{
	esp_err_t ret = ESP_OK;
	if(flash == NULL)
	{
		printf("SPI flash not initialized \n");
		return ESP_FAIL;
	}
	printf("Erasing 4MB of flash...\n");
	uint32_t sAddress = 0;
	for(uint16_t i = 0; i < ((flash->size/2)/ERASE_SECTOR_SIZE); i++)
	{
		spi_flash_erase_region(sAddress,ERASE_SECTOR_SIZE);
		sAddress += ERASE_SECTOR_SIZE;
		vTaskDelay(pdMS_TO_TICKS(ERASE_DELAY));
	}
	printf("Erased successfully\n");
	return ret;
}

/**
 * @brief This will register commands for the SPI flash
 */
void register_external_flash(void)
{
	spiflash_write_args.data = arg_str1(NULL, NULL, "<data>", "Data to write");
	spiflash_write_args.end = arg_end(1);

	const esp_console_cmd_t write_cmd =
	{
			.command = "spi_flash_write",
			.help = "This test will write data to SPI flash memory\n"
					"Example: spi_flash_write \"hello\"\n"
					"\n",
					.hint = NULL,
					.func = &spiflash_write,
					.argtable = &spiflash_write_args
	};
	ESP_ERROR_CHECK( esp_console_cmd_register(&write_cmd) );

	spiflash_read_args.bytes = arg_int1(NULL, NULL, "<bytes to read>", "Bytes to read");
	spiflash_read_args.end = arg_end(1);

	const esp_console_cmd_t read_cmd =
	{
			.command = "spi_flash_read",
			.help = "This test will read bytes from SPI flash memory\n"
					"Example: spi_flash_read 256 \n"
					"\n",
					.hint = NULL,
					.func = &spiflash_read,
					.argtable = &spiflash_read_args
	};
	ESP_ERROR_CHECK( esp_console_cmd_register(&read_cmd) );

	spiflash_read_logs_args.bytes = arg_int1(NULL, NULL, "<bytes to read>", "Bytes to read");
	spiflash_read_logs_args.log_num = arg_int1(NULL, NULL, "<log number(1 to 50)>", "Logs to read");
	spiflash_read_logs_args.end = arg_end(2);

	const esp_console_cmd_t read_logs_cmd =
	{
			.command = "spi_flash_read_logs",
			.help = "This test will read logs from SPI flash memory\n"
					"Example: spi_flash_read_logs 1 \n"
					"\n",
					.hint = NULL,
					.func = &spiflash_read_logs,
					.argtable = &spiflash_read_logs_args
	};
	ESP_ERROR_CHECK( esp_console_cmd_register(&read_logs_cmd) );


	const esp_console_cmd_t get_logs_count_cmd =
	{
			.command = "spi_flash_get_logs_count",
			.help = "This test will get stored logs count in SPI flash.\n"
					"Example: spi_flash_get_logs_count 1 \n"
					"\n",
					.hint = NULL,
					.func = &spiflash_get_logs_count,
	};
	ESP_ERROR_CHECK( esp_console_cmd_register(&get_logs_count_cmd) );

	const esp_console_cmd_t flash_erase_cmd =
	{
			.command = "spi_flash_erase",
			.help = "This test will erase bytes from SPI flash memory\n",
			.hint = NULL,
			.func = &spiflash_erase
	};
	ESP_ERROR_CHECK( esp_console_cmd_register(&flash_erase_cmd) );

}
