/*
 * filesystemModule.h
 *
 *  Created on: 21-Jun-2023
 *      Author: manav
 */

//#include <stdlib.h>
//#include <stdio.h>
//#include <stdint.h>
//#include <string.h>
//#include <sys/types.h>
//#include <sys/stat.h>
//#include <fnmatch.h>
//#include <time.h>
//#include "esp_log.h"
//#include "argtable3/argtable3.h"
//#include "esp_console.h"
//#include "esp_chip_info.h"
//#include "esp_flash.h"
//#include "esp_flash_spi_init.h"
//#include "esp_partition.h"
//#include "esp_vfs.h"
//#include "esp_vfs_fat.h"
//#include "esp_system.h"
//#include "soc/spi_pins.h"
////#include "ymodem.h"
//#include "filesystemModule.h"
//#include "spiFlashModule/cmd_flash.h"
//#include "common_config.h"
//#include "accelModule/accelerometer.h"
//#include "esp_crc.h"
//#include "driver/uart.h"
//#include "NvsHandle/nvs_handle.h"
//#include "lcdModule/lcdModule.h"
//#include "Xaliva_UI_main.h"
//char Log_track[8192]="";
//char delet_Record[8192]="";
//#define PACKED					__attribute__ ((__packed__))
////extern uint8_t packet_store[17];
//
//static const char *TAG = "FATFS";
//extern uint16_t testcount;
//uint16_t pass_mode_enable=0;
//static struct
//{
//    struct arg_str *filename;
//    struct arg_end *end;
//} file_args;
//
//static struct
//{
//    struct arg_str *log_num;
//    struct arg_end *end;
//} log_file_args;
//typedef struct PACKED {
//    uint8_t flag;              // Must equal FLAG_BYTE (0x55)
//    uint8_t cmd;               // The command byte
//    uint32_t timestamp;        // A 1-millisecond resolution, monotonically increasing system 'tick'.
//    uint16_t length;           // Each command may be followed by up to MAX_PAYLOAD (64Kbytes) of data (if no payload, length is 0)
//} logging_data;
//#define TEST_TIMEOUT                    500
//#define TEST_DELAY                      100
//
//#if 0
//#define MOUNT_OFFSET_ADDRESS            0x400000
//#define MOUNT_SIZE                      0x400000		// 4MB
//#else
//#define MOUNT_OFFSET_ADDRESS            0x400000
//#define MOUNT_SIZE                      0xc00000
//#endif
////#else
////#define MOUNT_OFFSET_ADDRESS            0x800000
////#define MOUNT_SIZE                      0x400000
////#endif
//// === Maximal file size we can receive in bytes ===
//#define MAX_FILE_SIZE                   (0x100000 - 0x2000)
//
//#define MAX_NO_OF_FILES                 20
//#define BUFFER_SIZE                     32
//#define TIME_BUFFER_SIZE                80
//#define ONE_KB                          1024
//#define ERASE_SECTOR_SIZE               1048576
//#define ERASE_DELAY                     10
//
//#define FILE_BUFFER_SIZE                2048
//#define FILE_TRANSFER_DELAY             20
//
//#define CRC_POLYNOMIAL 					0xEDB88320
//
//// Handle of the wear levelling library instance
//static wl_handle_t s_wl_handle = WL_INVALID_HANDLE;
//extern esp_flash_t* flash;
//
//static const esp_partition_t* add_partition(esp_flash_t* ext_flash, const char* partition_label);
//static void list_data_partitions(void);
//static bool mount_fatfs(const char* partition_label);
//static bool stop_transmission=0;
//FILE *hirez_packet=NULL;
//FILE *templog=NULL;
//extern uint32_t hiRezData_SampleFrequency;
/*============================== Standard Includes ==========================*/
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fnmatch.h>
#include <fcntl.h>

/*============================== ESP-IDF Includes ============================*/
#include "esp_flash_spi_init.h"
#include "esp_partition.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "esp_crc.h"
#include "driver/uart.h"
#include "soc/spi_pins.h"
#include "argtable3/argtable3.h"

/*============================== Project Includes ============================*/
#include "filesystemModule.h"
#include "spiFlashModule/cmd_flash.h"
#include "common_config.h"
#include "accelModule/accelerometer.h"
#include "NvsHandle/nvs_handle.h"
#include "lcdModule/lcdModule.h"
#include "Xaliva_UI_main.h"

/*============================== Macros =====================================*/
#define TAG                         "FATFS"

#define PACKED                      __attribute__((__packed__))

#define TEST_TIMEOUT                500
#define TEST_DELAY                  100

#define MOUNT_OFFSET_ADDRESS        0x400000
#define MOUNT_SIZE                  0xC00000

#define MAX_FILE_SIZE               (0x100000 - 0x2000)
#define MAX_NO_OF_FILES             20

#define BUFFER_SIZE                 32
#define TIME_BUFFER_SIZE            80
#define ONE_KB                      1024

#define ERASE_SECTOR_SIZE           1048576
#define ERASE_DELAY                 10

#define FILE_BUFFER_SIZE            2048
#define FILE_TRANSFER_DELAY         20

#define CRC_POLYNOMIAL              0xEDB88320

/*============================== Type Definitions ============================*/
typedef struct PACKED
{
    uint8_t  flag;        /* Must equal FLAG_BYTE (0x55) */
    uint8_t  cmd;         /* Command byte */
    uint32_t timestamp;   /* 1 ms resolution system tick */
    uint16_t length;      /* Payload length */
} logging_data;

/*============================== External Symbols ============================*/
extern uint16_t testcount;
extern uint32_t hiRezData_SampleFrequency;
extern esp_flash_t *flash;

/*============================== Module Globals ==============================*/
char Log_track[8192]   = "";
char delet_Record[8192] = "";

uint16_t pass_mode_enable = 0;
static bool stop_transmission = 0;

FILE *hirez_packet = NULL;
FILE *templog      = NULL;

/* Wear levelling handle */
static wl_handle_t s_wl_handle = WL_INVALID_HANDLE;

/*============================== CLI Argument Tables =========================*/
static struct
{
    struct arg_str *filename;
    struct arg_end *end;
} file_args;

static struct
{
    struct arg_str *log_num;
    struct arg_end *end;
} log_file_args;

static struct
{
    struct arg_str *path;
    struct arg_end *end;
} file_send_args;

/*============================== Static Function Prototypes ==================*/
static const esp_partition_t *add_partition(esp_flash_t *ext_flash,
                                            const char  *partition_label);

static void list_data_partitions(void);
static bool mount_fatfs(const char *partition_label);
/**
 * @brief Calculates File CRC32
 *
 * @param filename    Pointer to a file for which CRC to be calculated
 *
 * @return CRC
 */
uint32_t calculateFileCRC(const char *filename)
{
    FILE *file = fopen(filename, "rb");
    if (!file)
    {
        perror("Error opening file");
        return 0;
    }

    uint32_t crc = 0xFFFFFFFF;  // Initial CRC value
    uint8_t buffer[FILE_BUFFER_SIZE];
    size_t bytesRead;

    while ((bytesRead = fread(buffer, 1, sizeof(buffer), file)) > 0)
    {
        for (size_t i = 0; i < bytesRead; i++)
        {
            crc ^= buffer[i];

            for (int j = 0; j < 8; j++)
            {
                if (crc & 1)
                {
                    crc = (crc >> 1) ^ CRC_POLYNOMIAL;
                }
                else
                {
                    crc >>= 1;
                }
            }
        }
    }

    fclose(file);
    return crc ^ 0xFFFFFFFF;  // Final XOR and complement
}

/**
 * @brief File copy function
 *
 * @param src   source file path
 *
 * @param dst   Destination file path
 *
 * @return None
 */
void file_copy(char *src, char  *dst)
{
	vTaskDelay(1500/portTICK_PERIOD_MS);
    FILE *f1=fopen(src, "rb");
    FILE *f2=fopen(dst,"wb");
    while(!feof(f1))
    {
//    	 char buf[512]={0};
        int rlen=fread(Log_track, 1, sizeof(Log_track), f1);
        fwrite(Log_track, 1, rlen, f2);
        vTaskDelay(pdMS_TO_TICKS(FILE_TRANSFER_DELAY));
    }
    fclose(f1);
    fclose(f2);
}

/**
 * @brief Append temp devicelog to main devicelog file
 * @return None
 */
void append_devicelog()
{
	char temp[100]={0};
//	char buf[512]={0};
//	close_templog();
	FILE *f1=fopen("/fatfs/log/temp_devicelog.txt", "rb");
    sprintf(temp,"/fatfs/log/%08d_devicelog.txt",deviceid_data);
    FILE *f2=fopen(temp,"ab");
    printf("append..\n");
    // f1 is legitimately NULL whenever there's no pending temp devicelog to append -- e.g. a
    // session that never ran a logging test never creates temp_devicelog.txt at all. feof(NULL)
    // is undefined behaviour (crashes: Guru Meditation LoadProhibited, seen when shutdown() ran
    // on a unit with no temp log yet). f2 failing to open is checked too, since fwrite() into a
    // NULL stream is just as unsafe.
    if (f1 && f2)
    {
        while(!feof(f1))
        {
            int rlen=fread(delet_Record, 1, 2048, f1);
            fwrite(delet_Record, 1, rlen, f2);
            vTaskDelay(pdMS_TO_TICKS(FILE_TRANSFER_DELAY));
        }
    }
    if (f1) fclose(f1);
    if (f2) fclose(f2);
    if (f1) remove("/fatfs/log/temp_devicelog.txt");
}

/**
 * @brief Get free size of fatfs
 * @return available space in filesystem
 */
uint16_t get_fs_size()
{
	uint64_t bytes_total, bytes_free;
	uint16_t ret=0;
	if(esp_vfs_fat_info(FATFS_BASE_PATH, &bytes_total, &bytes_free) != ESP_OK)
	{
		printf("Failed to init filesystem \n");
		return ESP_FAIL;
	}
//	printf("FAT FS: %lld kB total, %lld kB free \n", bytes_total / 1024, bytes_free / 1024);
	ret = (uint16_t) (bytes_free /1024);

	return ret;
}

/**
 * @brief This will initialise the FAT file system
 *
 * @return ESP_OK if success otherwise ESP_FAIL;
 */
uint8_t filesystem_init(void)
{
    // Add the entire external flash chip as a partition
    if(flash == NULL)
    {
        printf("External flash not initialised \n");
        return ESP_FAIL;
    }
    add_partition(flash, PARTITION_LABEL);
    list_data_partitions();
    // Initialize FAT FS in the partition
    if (!mount_fatfs(PARTITION_LABEL))
    {
        return ESP_FAIL;
    }

    // Print FAT FS size information
    uint64_t bytes_total, bytes_free;
    if(esp_vfs_fat_info(FATFS_BASE_PATH, &bytes_total, &bytes_free) != ESP_OK)
    {
        printf("Failed to init filesystem \n");
        return ESP_FAIL;
    }
    printf("FAT FS: %lld kB total, %lld kB free \n", bytes_total / 1024, bytes_free / 1024);

    return ESP_OK;
}

/**
 * @brief This will delete the folder from fatfs
 *
 * @return void
 */
void  delete_folder()
{
	int status;
	status= rmdir("/fatfs/log");
	printf("Error /fatfs/log \"%d\".\n", status);
}

/**
 * @brief Path of the per-device test-result track file:
 *        /fatfs/log/<deviceid>_logtrack.txt (used to be /fatfs/log/logtrack.txt).
 */
static void logtrack_path(char *out, size_t n)
{
	snprintf(out, n, "/fatfs/log/%08d_logtrack.txt", (int)deviceid_data);
}

/**
 * @brief One-time migration of the old logtrack.txt to <deviceid>_logtrack.txt so
 *        devices already in the field keep their result history. Skipped until the
 *        device ID is known; does nothing if the new file already exists.
 */
static void logtrack_migrate(void)
{
	static bool done = false;
	char newp[64];
	struct stat sb;

	if (done || deviceid_data == 0)
		return;
	logtrack_path(newp, sizeof(newp));
	if (stat("/fatfs/log/logtrack.txt", &sb) == 0 && stat(newp, &sb) != 0)
	{
		if (rename("/fatfs/log/logtrack.txt", newp) == 0)
			printf("logtrack.txt renamed to %s\n", newp);
		else
			printf("logtrack.txt rename to %s failed\n", newp);
	}
	done = true;
}

/**
 * @brief This will create the folder in fatfs if its not present
 *
 * @return void
 */
void creat_folder()
{
	DIR *dir = NULL;
	FILE * fp=NULL;
	char filename[150]={0};
	// Open directory
	dir = opendir("/fatfs/log/");
	if (!dir)
	{
		mkdir("/fatfs/log", S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH);
		printf("Error opening directory\r\n");
		return ;
	}
	closedir(dir);
	sprintf(filename,"/fatfs/log/%08d_devicelog.txt",deviceid_data);
	if (check_file(filename) == ESP_OK)
	{
		printf("main log file present..\n");

	}
	else
	{
		fp=fopen(filename,"a+");
		if(fp ==NULL)
		{
			return;
		}
		fclose(fp);
	}
	sprintf(filename,"/fatfs/log/temp_devicelog.txt");
	if (check_file(filename) == ESP_OK)
	{
	}
	else
	{
		fp=fopen(filename,"a+");
		if(fp ==NULL)
		{
			return;
		}
		fclose(fp);
	}
	logtrack_migrate();
	logtrack_path(filename, sizeof(filename));
	if (check_file(filename) == ESP_OK)
	{

	}
	else
	{

		fp=fopen(filename,"a+");
		if(fp ==NULL)
		{
			return;
		}
	fclose(fp);
	}
	return;
}

/**
 * @brief This will read the config file and store data in variables
 *
 * @return 0 =success -1 = fail
 */
int8_t read_config_file(void)
{
    char     payload_str[100];
    char     temp[50] = "/fatfs/payload.csv";
    uint8_t  payload[16];
    uint8_t  payload_short;
    uint16_t payload_long;
    uint16_t delay;
    uint16_t smpack;
    uint8_t  count = 0;
    uint8_t  last_no = 0xFF;
    int      no = 0;
    int      total = 0;

    FILE *log = NULL;

    log = fopen(temp, "rb");
    if (log == NULL)
    {
        event_flags.Poweron_self_test = 1;
        return -1;
    }

    total_time = 0;

#define FAIL_EXIT()        \
    do {                  \
        fclose(log);      \
        event_flags.Poweron_self_test = 1; \
        return -1;        \
    } while (0)

#define PARSE_PAYLOAD_16() \
    sscanf(payload_str,   \
           "%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx" \
           "%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx", \
           &payload[0],  &payload[1],  &payload[2],  &payload[3],  \
           &payload[4],  &payload[5],  &payload[6],  &payload[7],  \
           &payload[8],  &payload[9],  &payload[10], &payload[11], \
           &payload[12], &payload[13], &payload[14], &payload[15])

    while (fscanf(log, "%d,%32[^,],%d,%d",
                  &no, payload_str, &delay, &smpack) == 4)
    {
        if (no != last_no)
        {
            if ((last_no == 1 && count < 6) ||
                (last_no == 10 && (count < 3 || count > 12)))
            {
                FAIL_EXIT();
            }

            count = 0;
            last_no = no;
            total++;
        }

        switch (no)
        {
        case 0:
            pass_mode_enable = smpack;
            break;

        case 1:     /* Motor home */
        case 3:     /* Cartridge lock */
        case 5:     /* Cartridge misaligned */
        case 6:     /* Sample mixing 1 */
        case 8:     /* Sample mixing 2 */
        case 9:     /* Processing */
        case 10:    /* Cartridge release */
            if (strlen(payload_str) < 32 ||
                delay > 600 ||
                smpack == 0 ||
                smpack > 4)
            {
                FAIL_EXIT();
            }
            printf("%s\n",payload_str);
            PARSE_PAYLOAD_16();
            store_data(no, count, payload, delay, smpack);

            if (no == 8 || no == 9)
                total_time += delay;

            if (no == 9)
                total_time += payload[0] * 10;

            break;

        case 2:     /* Cartridge wait */
            if (smpack < 10 || smpack > 255)
                FAIL_EXIT();

            sscanf(payload_str, "%02hhx", &payload_short);
            store_data(2, count, &payload_short, delay, smpack);
            break;

        case 4:     /* Cartridge present */
            sscanf(payload_str, "%02hhx", &payload_short);
            store_data(4, count, &payload_short, delay, smpack);
            break;

        case 7:     /* Optical characterization */
            sscanf(payload_str, "%hx", &payload_long);
            store_data(7, count, &payload_long, delay, smpack);
            break;

        case 11:    /* Final configuration */
            if (smpack < 1 || smpack > 6)
                FAIL_EXIT();
            sscanf(payload_str, "%f", &cutoff_value);
            final_method = smpack;
            final_delay  = delay;
            break;

        default:
            FAIL_EXIT();
        }

        count++;

        /* Per-stage limits */
        if ((no == 1  && count > 6)  ||
            (no == 2  && count >= 2) ||
            (no == 3  && count >= 2) ||
            (no == 4  && count >= 2) ||
            (no == 5  && count >= 3) ||
            (no == 6  && count > 50) ||
            (no == 7  && count >= 2) ||
            (no == 8  && count > 50) ||
            (no == 9  && count >= 2) ||
            (no == 11 && count >= 2))
        {
            FAIL_EXIT();
        }
    }

    if (no < 11 || total < 12)
        FAIL_EXIT();

    fclose(log);
    return 0;
}

//int8_t read_config_file()
//{
//	char payload_str[100];
//	int no=0,total=0;
//	uint8_t payload[16]={0};
//	uint8_t payload_short=0;
//	uint16_t payload_long=0;
//	uint16_t delay;
//	uint16_t smpack;
//	uint8_t count=0,last_no=0;
//	char temp[50]="";
//	FILE *log = NULL;
//	sprintf(temp,"/fatfs/payload.csv");
//	log =fopen(temp,"rb");
//	if(log == NULL)
//	{
//		event_flags.Poweron_self_test=1;
//		printf("Error opening file \"%s\".\n", temp);
//		return -1;
//	}
//	total_time =0;
//	while (fscanf(log, "%d,%32[^,],%d,%d", &no, payload_str, &delay, &smpack)==4)
//	{
//		if(last_no!=no)
//		{
//			if(last_no==1)
//			{
//				if(count<6)
//				{
//					fclose(log);
//					event_flags.Poweron_self_test=1;
//					return -1;
//				}
//			}
//			if(last_no==10)
//			{
//				if(count<3 || count>12)
//				{
//					fclose(log);
//					event_flags.Poweron_self_test=1;
//					return -1;
//				}
//			}
//			count=0;
//			last_no=no;
//			total++;
//		}
//		switch(no)
//	   	{
//		  case 0:
//			  last_no=no;
//			  pass_mode_enable=smpack;
//			  //							 pass_mode_enable=1;
//			 total++;
//			  break;
//	   	  case 1:
//	   		last_no=no;
//	   	  	printf("payload_str=%s\n",payload_str);
//	   	  	if(strlen(payload_str)<32 || delay>600 || smpack>4 ||smpack==0)
//	   	  	{
//	   	  		fclose(log);
//	   	  		event_flags.Poweron_self_test=1;
//	   	  		return -1;
//	   	  	}
//	   	  	printf("Motor_home\n");
//			sscanf(payload_str,"%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7],&payload[8],&payload[9],&payload[10],&payload[11],&payload[12],&payload[13],&payload[14],&payload[15]);
//			store_data(1,count,payload,delay,smpack);
//			count++;
//	   		if(count>6)
//	   		{
//	   			fclose(log);
//	   	  		event_flags.Poweron_self_test=1;
//	   	  		return -1;
//	   		}
//	   		break;
//	   	case 2:
//	   		last_no=no;
//	   		printf("cartridge wait\n");
//	   		if(smpack<10 ||smpack>255)
//	   		{
//	   			event_flags.Poweron_self_test=1;
////	   			break;
//	   			return -1;
//	   		}
//	   		sscanf(payload_str,"%02hhx",&payload_short);
//	   		store_data(2,count,&payload_short,delay,smpack);
//			count++;
//			if(count>=2)
//			{
//				fclose(log);
//				event_flags.Poweron_self_test=1;
//				return -1;
//			}
//			break;
//	   	case 3:
//	   		last_no=no;
//	   		printf("cartridge lock\n");
//	   		if(strlen(payload_str)<32 || delay>600 || smpack>4 ||smpack==0)
//	   		{
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		sscanf(payload_str,"%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7],&payload[8],&payload[9],&payload[10],&payload[11],&payload[12],&payload[13],&payload[14],&payload[15]);
//	   		store_data(3,count,payload,delay,smpack);
//		   	count++;
//		   	if(count>=2)
//		   	{
//		   		fclose(log);
//		   		event_flags.Poweron_self_test=1;
//		   		return -1;
//		   	}
//		   	break;
//	   	case 4:
//	   		last_no=no;
//	   		printf("cartridge_present\n");
//	   		sscanf(payload_str,"%02hhx",&payload_short);
//	   		store_data(4,count,&payload_short,delay,smpack);
//			count++;
//			if(count>=2)
//			{
//				fclose(log);
//				event_flags.Poweron_self_test=1;
//				return -1;
//			}
//	   		break;
//	   	case 5:
//	   		last_no=no;
//	   		printf("cartrridge_misaligned..\n");
//	   		if(strlen(payload_str)<32)
//	   		{
//	   			fclose(log);
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		sscanf(payload_str,"%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7],&payload[8],&payload[9],&payload[10],&payload[11],&payload[12],&payload[13],&payload[14],&payload[15]);
//	   		store_data(5,count,payload,delay,smpack);
//	   		count++;
//	   		if(count>=3)
//	   		{
//	   			fclose(log);
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		break;
//	   	case 6:
//	   		last_no=no;
//	   		printf("sample mixing 1..\n");
//	   		if(strlen(payload_str)<32 || delay>600 || smpack>4 ||smpack==0)
//	   		{
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		sscanf(payload_str,"%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7],&payload[8],&payload[9],&payload[10],&payload[11],&payload[12],&payload[13],&payload[14],&payload[15]);
//	   		store_data(6,count,payload,delay,smpack);
//	   		count++;
//	   		if(count>50)
//	   		{
//	   			fclose(log);
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//			break;
//	   	case 7:
//	   		last_no=no;
//	   		printf("optical characterization\n");
//	   		sscanf(payload_str,"%hx",&payload_long);
//	   		store_data(7,count,&payload_long,delay,smpack);
//			count++;
//			if(count>=2)
//			{
//				fclose(log);
//				event_flags.Poweron_self_test=1;
//				return -1;
//			}
//			break;
//	   	case 8:
//	   		last_no=no;
//	   		if( strlen(payload_str) < 32 || delay>600 || smpack>4 ||smpack==0)
//	   		{
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		total_time +=delay;
//	   		printf("sample mixing 2..\n");
//	   		sscanf(payload_str,"%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7],&payload[8],&payload[9],&payload[10],&payload[11],&payload[12],&payload[13],&payload[14],&payload[15]);
//	   		store_data(8,count,payload,delay,smpack);
//	   		count++;
//	   		if(count>50)
//	   		{
//	   			fclose(log);
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		break;
//	   	case 9:
//	   		last_no=no;
//	   		if(strlen(payload_str) < 32 || delay>600 || smpack>4 ||smpack==0)
//	   		{
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		total_time +=delay;
//
//	   		sscanf(payload_str,"%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7],&payload[8],&payload[9],&payload[10],&payload[11],&payload[12],&payload[13],&payload[14],&payload[15]);
//	   		store_data(9,count,payload,delay,smpack);
//	   		total_time += payload[0]*10;
//	   		count++;
//	   		if(count>=2)
//	   		{
//	   			fclose(log);
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		break;
////	   	case 10:
////	   		last_no=no;
////	   		printf("data_collection..\n");
////	   		sscanf(payload_str,"%hx",&payload_long);
////	   		store_data_collection(count,payload_long,delay,smpack);
////	   		total_time = total_time +(delay * payload_long);
////	   		count++;
////	   		if(count>=2)
////	   		{
////	   			fclose(log);
////	   			event_flags.Poweron_self_test=1;
////	   			return;
////	   		}
////	   		break;
//	   	case 10:
//	   		last_no=no;
//	   		printf("payload_str=%s\n",payload_str);
//	   		if(strlen(payload_str)<32 || delay>600 || smpack>4 ||smpack==0)
//	   		{
//	   			fclose(log);
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		printf("cartridge_release\n");
//	   		sscanf(payload_str,"%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7],&payload[8],&payload[9],&payload[10],&payload[11],&payload[12],&payload[13],&payload[14],&payload[15]);
//	   		store_data(10,count,payload,delay,smpack);
//	   		count++;
////	   		if(count>6)
////	   		{
////	   			fclose(log);
////	   			event_flags.Poweron_self_test=1;
////	   			return;
////	   		}
//	   		break;
//	   	case 11:
//	   		last_no=no;
//	   		sscanf(payload_str,"%f",&cutoff_value);
//	   		final_method = smpack;
//	   		final_delay = delay;
//	   		printf("final_method = %d cutoff = %f\n",final_method,cutoff_value);
//	   		count++;
//	   		if(count>=2)
//	   		{
//	   			fclose(log);
//	   			event_flags.Poweron_self_test=1;
//	   			return -1;
//	   		}
//	   		break;
//	   	 default:
//	   	       break;
//	   	}
//	}
//	if(no<11 || total<12)
//	{
//		event_flags.Poweron_self_test=1;
//		return -1;
//	}
//	else
//	{
//		printf("success..\n");
//	}
//	fclose(log);
//	return 0;
//}

/**
 * @brief This will open the temporary device log file
 * @return void
 */
void open_templog()
{
	char filename[100]={0};
	if(event_flags.tempfileopen==0)
	{
		sprintf(filename,"/fatfs/log/temp_devicelog.txt",deviceid_data);
		templog=fopen(filename,"a+");
		event_flags.tempfileopen=1;
	}
//	file_copy("/fatfs/logtrack.csv","/fatfs/log/logtrack.txt");
}

/*
 * @brief This will store coomman log data to temporary device log file
 */
void devicetemp_log(uint8_t code, uint8_t *payload,uint16_t len)
{
	int i=0;
	logging_data header={
				0x5a,
				0,
				0,
				0,
	};
	header.cmd=code;
	header.timestamp=esp_timer_get_time()/1000;
	header.length = len;
	size_t packet_size = sizeof(logging_data) + len;
	uint8_t *packet = calloc(1, packet_size);
    memcpy(packet, &header, sizeof(logging_data));
    memcpy(&packet[sizeof(logging_data)], payload, len);
    for(i=0;i<packet_size;i++)
    {
//    	printf("%02x ",packet[i]);
		fprintf(templog,"%02x",packet[i]);
    }
	fprintf(templog,"\n");
free(packet);
packet=NULL;
//		sprintf(temp,"5a %02x %02x%02x%02x%02x %02x%02x ")
}

/*
 * @brief This will store command data to temporary device log file
 */
void command_templog(uint8_t *payload,uint16_t len)
{
	int i=0;
	for(i=0;i<len;i++)
		fprintf(templog,"%02x",payload[i]);

	fprintf(templog,"\n");
}

/*
 * @brief This will store close the  temporary device log file
 */
void close_templog()
{
	if(event_flags.tempfileopen)
	{
		fclose(templog);
		event_flags.tempfileopen=0;
	}
}

/**
 * @brief This will read the store log into buffer
 *
 * @return void
 */
void log_track_read()
{
	char temp[50]="";
	FILE *log = NULL;
	logtrack_migrate();
	logtrack_path(temp, sizeof(temp));
	log =fopen(temp,"rb");
	if(log == NULL)
	{
		printf("Error opening file \"%s\".\n", temp);
		return ;
	}
	while (!feof(log)) {

		fread(Log_track, sizeof(Log_track), 1, log);
		// Print the read data
	}
	//	 printf("Log_track=%s\n",Log_track);
	fclose(log);
}
/**
 * @brief This will write the result data into result file
 *
 * @return void
 */
 void log_track(uint16_t testid, char *result)
 {
	 char temp[50]="";
	 FILE *log_1 = NULL;
	 logtrack_migrate();
	 logtrack_path(temp, sizeof(temp));
	 if(testid==1)
	 {
		 remove(temp);
	 }
	 struct timeval tv;
	 struct tm now={0};
	 int64_t secs=0;
	 gettimeofday(&tv,NULL);
	 secs=tv.tv_sec;
	 gmtime_r(&secs, &now);
//	 sprintf(timestamp,"%02d/%02d/%02d %02d:%02d:%02d",now.tm_mon+1,now.tm_mday,(now.tm_year-100),now.tm_hour,now.tm_min,now.tm_sec);
	 log_1 =fopen(temp,"a+");
	 if(log_1 == NULL)
	 {
		 printf("Error opening file \"%s\".\n", temp);
//	 			return ESP_FAIL;
	 }
	 hr=now.tm_hour;
	 mn=now.tm_min;
	 fprintf(log_1,"ID%d,%s,%02d-%02d-%02d,%02d:%02d\n",testid,result,(now.tm_year-100),now.tm_mon+1,now.tm_mday,now.tm_hour,now.tm_min);
	 fclose(log_1);
	 if(testcount>200)
	 {
//			char fname[32] = {0};
//			sprintf(fname, "%s/log/%d.txt", FATFS_BASE_PATH,(testcount-200));
//			if (check_file(fname) == ESP_OK)
//			{
//				remove(fname);
//				printf("Removed \"%s\"\r\n", fname);
//			}
//			else
//			{
//				printf("File not found\n");
//				//return -1;
//			}
	 }
 }

 /*
  * @brief This will append the result data if result id more than 200
  */
 void append_log()
 {
	FILE *log=NULL;
	char temp1[100]="";
	if(testcount>200)
	{
		sprintf(temp1,"ID%d,",(testcount-200));
		if(strstr(Log_track,temp1))
		{
			printf("append log entered..\n");
//			log =fopen("/fatfs/log/logtrack.txt","rb");
//			fread(delet_Record, sizeof(delet_Record), 1, log);
//			fclose(log);
			//			 remove(temp);
			char *data = strstr(Log_track,temp1)+1;
			data = strstr(data,"\n")+1;
			//		 printf("%s\n",data);
			char track_path[64];
			logtrack_migrate();
			logtrack_path(track_path, sizeof(track_path));
			log =fopen(track_path,"wb");
			fwrite(data,strlen(data), 1, log);
			fclose(log);
//						 file_copy("/fatfs/log/temp.txt","/fatfs/log/logtrack.txt");
		}
		else
		{
			vTaskDelay(2700/portTICK_PERIOD_MS);
		}
	}
	else
	{
		vTaskDelay(2700/portTICK_PERIOD_MS);
	}
	printf("append log exit..\n");
}
/* Full path of the test-log file most recently opened by
 * fileopen_full_data() - captured once at open time (see below) so
 * read_t10_from_log() (T0T10Detect/t0_t10_detect.c) can reopen the EXACT
 * same file for the T10 readback without reconstructing the embedded
 * date/time itself. That matters because several minutes elapse between
 * test start (this function) and the T10 lookup, so a freshly-computed
 * "now" at read time would not match the timestamp baked into the
 * filename at open time. */
static char s_current_test_log_path[64] = "";

/**
 * @brief This will open the run test log file
 *
 * @return void
 */
void fileopen_full_data(uint16_t testid)
{
	char temp[64]="";
	struct timeval tv;
	struct tm now={0};
	int64_t secs=0;
	gettimeofday(&tv,NULL);
	secs=tv.tv_sec;
	gmtime_r(&secs, &now);

	/* Filename format: <deviceid>_<yyyymmdd>_<hhmmss>_<testid>.txt */
	uint32_t datestamp = (uint32_t)(now.tm_year+1900)*10000 + (uint32_t)(now.tm_mon+1)*100 + (uint32_t)now.tm_mday;
	uint32_t timestamp = (uint32_t)now.tm_hour*10000 + (uint32_t)now.tm_min*100 + (uint32_t)now.tm_sec;
	sprintf(temp,"/fatfs/log/%08d_%08d_%06d_%d.txt",deviceid_data,datestamp,timestamp,testid);
	strncpy(s_current_test_log_path, temp, sizeof(s_current_test_log_path)-1);

	hirez_packet=fopen(temp,"wb");
	if(hirez_packet == NULL)
	{
		printf("Error opening file \"%s\".\n", temp);
		//	 			return ESP_FAIL;
	}
}

/**
 * @brief Returns the full path of the test-log file most recently opened
 *        by fileopen_full_data(), so callers that need to reopen the SAME
 *        file later (e.g. read_t10_from_log() in T0T10Detect/) don't have
 *        to reconstruct the embedded date/time themselves.
 *
 * @return Pointer to a static buffer holding the path (valid until the
 *         next fileopen_full_data() call).
 */
const char *get_current_test_log_path(void)
{
	return s_current_test_log_path;
}

/**
 * @brief This will store the run test data to run test  log file
 *
 * @return void
 */
void log_data_full(uint16_t testid,uint8_t *data,uint16_t size)
 {
	int i=0;
	uint32_t avgdata=0;

	/* Guard against a closed/NULL file handle. The new T0/T10 post-
	 * processing (see t0_t10_process() in T0T10Detect/) closes this file
	 * early -- right after the hi-rez transfer finishes, so it can be
	 * reopened read-only for the T10 lookup -- while run_test_log is
	 * still 1. Anything logged after that point (e.g. send_command()
	 * logging the very next outgoing packet, such as the LED-off command)
	 * would otherwise dereference a NULL hirez_packet here and crash.
	 * Nothing meaningful is lost by skipping it: the hi-rez capture
	 * itself is already fully written and closed by this point. */
	if(hirez_packet == NULL)
	{
		return;
	}

	if(first_data||last_data)
	{

		uint16_t endsize = (hiRezData_SampleFrequency * 2) +14;//(size >= 218) ? 214 : 114;
		printf("size %d\n",size);
		for(i=0;i<size;i++)
		{
			fprintf(hirez_packet,"%02x",data[i]);

			if(i>=14 && i<endsize)
			{
				if((i % 2)==0)
				{
					avgdata= avgdata +((data[i+1] << 8)|(data[i]));
//					printf("%d\n",avgdata);
				}
			}
		}
		if(first_data)
		{
			printf("avgdata=%d\n",avgdata);
			optical_value_t0=avgdata/((endsize-14)/2);
		}
		else
		{
			printf("avgdata=%d\n",avgdata);
			optical_value_t10=avgdata/((endsize-14)/2);
			printf("last_data..\n");
		}
		first_data=0;
		last_data=0;
	}
	else
	{
		for(i=0;i<size;i++)
			fprintf(hirez_packet,"%02x",data[i]);
	}
	fprintf(hirez_packet,"\n");
 }

/**
 * @brief This will open the run test log file
 *
 * @return void
 */
void fileclose_full_data()
{
	 /* Guarded against double-close: the new T0/T10 post-processing closes
	  * this file early (right after hi-rez streaming ends) so it can be
	  * reopened read-only for the T10 lookup; the original call site
	  * later in Final_result() still calls this too. */
	 if(hirez_packet != NULL)
	 {
		 fclose(hirez_packet);
		 hirez_packet = NULL;
	 }
}

/**
 * @brief This will remove the run test log file to free up the space
 *
 * @return void
 */
void clearlog(uint16_t id)
{ uint8_t payload[4]={0};
	while(1)
	{
		/* The filename now embeds the date/time it was opened at
		 * (see fileopen_full_data()), which isn't known here from the
		 * testid alone, so we can no longer sprintf() the exact
		 * filename and check_file()/remove() it directly. Instead,
		 * scan /fatfs/log/ for whichever entry belongs to this
		 * deviceid and ends in "_<id>.txt" - this also transparently
		 * still matches leftover files from before this filename
		 * format change (old format was "<deviceid>_<id>.txt", which
		 * ends the same way). */
		char prefix[16] = {0};
		char suffix[16] = {0};
		sprintf(prefix, "%08d_", deviceid_data);
		sprintf(suffix, "_%d.txt", id);
		size_t prefix_len = strlen(prefix);
		size_t suffix_len = strlen(suffix);

		bool removed = false;
		DIR *dir = opendir("/fatfs/log/");
		if (dir != NULL)
		{
			struct dirent *ent;
			while ((ent = readdir(dir)) != NULL)
			{
				size_t name_len = strlen(ent->d_name);
				if (name_len <= suffix_len) continue;
				if (strncmp(ent->d_name, prefix, prefix_len) != 0) continue;
				if (strcmp(ent->d_name + (name_len - suffix_len), suffix) != 0) continue;

				char fname[64] = {0};
				sprintf(fname, "%s/log/%s", FATFS_BASE_PATH, ent->d_name);
				remove(fname);
				printf("Removed \"%s\"\r\n", fname);
				removed = true;
				break; /* testid is unique, no need to keep scanning */
			}
			closedir(dir);
		}
		else
		{
			printf("Error opening directory\r\n");
		}

		if (removed)
		{
			payload[0]=id & 0xff;
			payload[1]= (id >> 8) & 0xff;
			payload[2]= 0x00;
			devicetemp_log(3,payload,3);
		}
		else
		{
			printf("File not found\n");
			//return -1;
		}

		/* Persist how far the sweep has gotten so the NEXT sweep resumes
		 * from here instead of restarting from the same stale id every
		 * time (nvs_store_last_remove_id() previously existed but was
		 * never actually called anywhere). */
		nvs_store_last_remove_id(id);

		if(get_fs_size()>=4096)
		{
			uint16_t size = get_fs_size();
			payload[0]=size && 0xff;
			payload[1]= (size >> 8) && 0xff;
			payload[2]= 0x01;
			devicetemp_log(3,payload,3);
			break;
		}
		else
		{

			id++;
		}
		vTaskDelay(20/portTICK_PERIOD_MS);
	}
}

/**
 * @brief This will add partition to system
 *
 * @param ext_flash  pointer to the external flash
 *
 * @param partition_label   partition name
 *
 * @return esp_partition_t structure
 */
static const esp_partition_t* add_partition(esp_flash_t* ext_flash, const char* partition_label)
{
    ESP_LOGD(TAG, "Adding external Flash as a partition, label=\"%s\", size=%d KB", partition_label, ext_flash->size / 1024);
    const esp_partition_t* fat_partition;

    ESP_ERROR_CHECK(esp_partition_register_external(ext_flash, ext_flash->size/4, MOUNT_SIZE, partition_label, ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, &fat_partition));

    return fat_partition;
}

/**
 * @brief This willl list data partitions
 *
 * @return None
 */
static void list_data_partitions(void)
{
    ESP_LOGD(TAG, "Listing data partitiontpaths:");
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, NULL);

    for (; it != NULL; it = esp_partition_next(it))
    {
        const esp_partition_t *part = esp_partition_get(it);
        ESP_LOGD(TAG, "- partition '%s', subtype %d, offset 0x%x, size %d kB",
                part->label, part->subtype, part->address, part->size / 1024);
    }

    esp_partition_iterator_release(it);
}

/**
 * @brief This will mount FAT file system
 *
 * @param partition_label
 *
 * @return true if success else false
 */
static bool mount_fatfs(const char* partition_label)
{
    ESP_LOGD(TAG, "Mounting FAT filesystem");

    const esp_vfs_fat_mount_config_t mount_config =
    {
            .max_files = MAX_NO_OF_FILES,
            .format_if_mount_failed = true,
            .allocation_unit_size = CONFIG_WL_SECTOR_SIZE
    };
    esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl(FATFS_BASE_PATH, partition_label, &mount_config, &s_wl_handle);
    if (err != ESP_OK)
    {
        printf("Failed to mount FATFS (%s) \n", esp_err_to_name(err));
        return false;
    }
    return true;
}

/**
 * @brief This will unmount FAT file system
 *
 * @param partition_label
 *
 * @return true if success else false
 */
static bool unmount_fatfs(void)
{
    ESP_LOGD(TAG, "Unmounting FAT filesystem");

    esp_err_t err = esp_vfs_fat_spiflash_unmount_rw_wl(FATFS_BASE_PATH, s_wl_handle);
    if (err != ESP_OK)
    {
        printf("Failed to unmount FATFS (%s) \n", esp_err_to_name(err));
        return false;
    }
    return true;
}

/**
 * @brief To check file is exists or not.
 *
 * @param fname     filename
 *
 * @return ESP_OK if success else ESP_FAIL
 */
uint8_t check_file(char *fname)
{
    struct stat sb;
    if (stat(fname, &sb) != ESP_OK)
    {
        return ESP_FAIL;
    }
    return ESP_OK;
}

/**
 * @brief Diagnostic: count/list currently-open POSIX file descriptors.
 *
 * Added to chase down an ENFILE ("Too many open files in system") that's
 * been hitting displayPNG1()'s fopen() calls during BLE OTA -- every fd
 * slot (mount_config.max_files = MAX_NO_OF_FILES = 20 for /fatfs) appears
 * to already be consumed by the time the OTA screen draws its first icon,
 * well before OTA itself opens anything. fcntl(fd, F_GETFD) succeeds only
 * for a live fd, so this walks the low fd range and reports which ones are
 * actually open right now -- call at a few checkpoints to bracket where
 * the leak happens. fd 0/1/2 (stdin/stdout/stderr) are skipped.
 */
void debug_dump_open_fds(const char *checkpoint)
{
    int open_count = 0;
    for (int fd = 3; fd < 32; fd++)
    {
        if (fcntl(fd, F_GETFD) != -1)
        {
            printf("FD_DUMP[%s]: fd=%d is OPEN\n", checkpoint, fd);
            open_count++;
        }
    }
    printf("FD_DUMP[%s]: %d fd(s) open (of 32 checked)\n", checkpoint, open_count);
}

/**
 * @brief get file size
 *
 * @param fname     filename
 *
 * @return file size
 */
uint32_t get_file_size(char *fname)
{
    struct stat sb;
    if (stat(fname, &sb) != ESP_OK)
    {
        return ESP_FAIL;
    }
    return sb.st_size;
}

/**
 * @brief This will list the directory.
 *
 * @param path     Directory Path
 *
 * @param match    filename to be search
 *
 * @return ESP_OK if success else ESP_FAIL
 */
static uint8_t list(char *path, char *match)
{

    DIR *dir = NULL;
    struct dirent *ent;
    char type;
    char size[100]={0};
    char tpath[100]={0};
    char tbuffer[100]={0};
    struct stat sb;
    struct tm *tm_info;
    char *lpath = NULL;
    int statok;

    printf("LIST of DIR [%s]\r\n", path);
    // Open directory
    dir = opendir(path);
    if (!dir)
    {
        printf("Error opening directory\r\n");
        return ESP_FAIL;
    }

    // Read directory entries
    uint64_t total = 0;
    int nfiles = 0;
    printf("T  Size      Date/Time         Name\r\n");
    printf("-----------------------------------\r\n");
    while ((ent = readdir(dir)) != NULL)
    {
        sprintf(tpath, path);
        if (path[strlen(path)-1] != '/') strcat(tpath,"/");
        strcat(tpath,ent->d_name);
        tbuffer[0] = '\0';

        if ((match == NULL) || (fnmatch(match, tpath, (FNM_PERIOD)) == 0))
        {
            // Get file stat
            statok = stat(tpath, &sb);

            if (statok == 0)
            {
                tm_info = localtime(&sb.st_mtime);
                strftime(tbuffer, TIME_BUFFER_SIZE, "%d/%m/%Y %R", tm_info);
            }
            else sprintf(tbuffer, "                ");

            if (ent->d_type == DT_REG)
            {
                type = 'f';
                nfiles++;
                if (statok) strcpy(size, "       ?");
                else
                {
                    total += sb.st_size;
                    if (sb.st_size < (ONE_KB*ONE_KB)) sprintf(size,"%8d", (int)sb.st_size);
                    else if ((sb.st_size/ONE_KB) < (ONE_KB*ONE_KB)) sprintf(size,"%6dKB", (int)(sb.st_size / ONE_KB));
                    else sprintf(size,"%6dMB", (int)(sb.st_size / (ONE_KB * ONE_KB)));
                }
            }
            else {
                type = 'd';
                strcpy(size, "       -");
            }

            printf("%c  %s  %s  %s\r\n",
                    type,
                    size,
                    tbuffer,
                    strlwr(ent->d_name)
            );
        }
    }
    if (total)
    {
        printf("-----------------------------------\r\n");
        if (total < (ONE_KB*ONE_KB)) printf("   %8d", (int)total);
        else if ((total/ONE_KB) < (ONE_KB*ONE_KB)) printf("   %6dKB", (int)(total / ONE_KB));
        else printf("   %6dMB", (int)(total / (ONE_KB * ONE_KB)));
        printf(" in %d file(s)\r\n", nfiles);
    }
    printf("-----------------------------------\r\n");

    closedir(dir);

    free(lpath);

    uint64_t bytes_total, bytes_free;
    if(esp_vfs_fat_info(FATFS_BASE_PATH, &bytes_total, &bytes_free) != ESP_OK)
    {
        return ESP_FAIL;
    }
    printf("FAT FS: %lld kB total, %lld kB free \n", bytes_total / ONE_KB, bytes_free / ONE_KB);
    return ESP_OK;
}

/**
 * @brief This will remove the directory files.
 *
 * @param path     Directory Path
 *
 * @return ESP_OK if success else ESP_FAIL
 */
static uint8_t remove_directory_files(char *path)
{
    char fname[BUFFER_SIZE] = {0};
    DIR *dir = NULL;
    struct dirent *ent;
    uint64_t bytes_total, bytes_free;

    // Open directory
    dir = opendir(path);
    if (!dir)
    {
        printf("Error opening directory\r\n");
        return ESP_FAIL;
    }
    // Read directory entries
    while ((ent = readdir(dir)) != NULL)
    {
        sprintf(fname, "%s/%s", path, ent->d_name);
        printf("Removing file:%s\n",fname);
        remove(fname);
    }

    closedir(dir);

    if(esp_vfs_fat_info(FATFS_BASE_PATH, &bytes_total, &bytes_free) != ESP_OK)
    {
        return ESP_FAIL;
    }
    if(bytes_total != bytes_free)
    {
        return ESP_FAIL;
    }
    printf("\n FAT FS: %lld kB total, %lld kB free \n", bytes_total / ONE_KB, bytes_free / ONE_KB);
    return ESP_OK;
}
/**
 * @brief  remove data  in log
 *
 * @param fname     filename
 *
 * @return file size
 */
void removedir_file()
{
	remove_directory_files("/fatfs/log");
}
/**
 * @brief This remove file from FATFS.
 *
 * @param file_name     file to be removed
 *
 * @return ESP_OK if success else ESP_FAIL
 */
static uint8_t remove_file(const char *file_name)
{
    char fname[100] = {0};
    sprintf(fname, "%s/%s", FATFS_BASE_PATH, file_name);

    if (check_file(fname) == ESP_OK)
    {
        remove(fname);
        printf("Removed \"%s\"\r\n", fname);
    }
    else
    {
        printf("File not found\n");
        return ESP_FAIL;
    }
    return ESP_OK;
}

/**
 * @brief This will send file from the ymodem.
 */
static int send_log_file_from_ymodem(int argc, char **argv)
{
	int nerrors = arg_parse(argc, argv, (void **) &log_file_args);
	if (nerrors != 0)
	{
//		arg_print_errors(stderr, log_file_args.end, argv[0]);
		return ESP_FAIL;
	}
	esp_err_t status = ESP_OK;
	char temp[50]="";
	FILE *log = NULL;
	printf(" data = %s\n",log_file_args.log_num->sval[0]);
	if(strstr(log_file_args.log_num->sval[0],"payload"))
	{
		sprintf(temp,"/fatfs/payload.csv");
	}
	else
		sprintf(temp,"/fatfs/log/%s.txt",log_file_args.log_num->sval[0]);

	log =fopen(temp,"rb");
	if(log == NULL)
	{
		printf("Error opening file \"%s\".\n", temp);
		return -1;
		//		 			return ESP_FAIL;
	}
	while (!feof(log)) {
		char buf[1024]="";
		fread(buf, sizeof(buf), 1, log);
		printf("%s",buf);
		// Print the read data
	}
	fclose(log);
    return status;
}

/**
 * @brief This will get file from the ymodem & store it to the FATFS.
 */
static int get_file_from_ymodem(int argc, char **argv)
{
	esp_err_t status = ESP_OK;
	FILE *ffd = NULL;
	receive_frame_via_uart(ffd);
    return status;
}

/*============================== Framed download (file_send) =================================*/
// Device-to-PC counterpart of the file_receive/receive_frame_via_uart protocol above -- same
// wire format (see uart_frame_t / START_BYTE / HEADER_FRAME / DATA_FRAME / END_FRAME / ACK_FRAME
// in filesystemModule.h), just with the roles reversed: the device sends HEADER/DATA/END frames
// and waits for the PC's 5-byte ACK/NACK after each one. This replaces file_read /
// send_log_file_from_ymodem for anything that needs a reliable transfer -- that older command is
// an unframed raw printf dump with no ACK/CRC handshake and is unsafe for binary content.

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) -- matches the PC-side implementation exactly so
// the PC can actually validate this field, unlike the upload direction where process_received_frame
// stores the CRC but never checks it.
static uint16_t crc16_ccitt_false(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < length; i++)
    {
        crc ^= (uint16_t)(data[i] << 8);
        for (uint8_t bit = 0; bit < 8; bit++)
        {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

// Writes one request frame to UART0. Deliberately does NOT go through the uart_frame_t struct --
// receive_frame_via_uart above never reads/writes that struct's "dummy" padding byte either, so
// the on-the-wire layout is [start][type][seq][len_hi][len_lo][payload...][crc_hi][crc_lo][end],
// 8 bytes of framing plus payload, not sizeof(uart_frame_t).
static void send_frame_raw(uint8_t frame_type, uint8_t seq, const uint8_t *payload, uint16_t len)
{
    uint8_t header[5] = {
        START_BYTE, frame_type, seq,
        (uint8_t)((len >> 8) & 0xFF), (uint8_t)(len & 0xFF)
    };
    uart_write_bytes(UART_NUM_0, (const char *)header, sizeof(header));
    if (len > 0)
    {
        uart_write_bytes(UART_NUM_0, (const char *)payload, len);
    }
    uint16_t crc = crc16_ccitt_false(payload, len);
    uint8_t trailer[3] = { (uint8_t)((crc >> 8) & 0xFF), (uint8_t)(crc & 0xFF), END_BYTE };
    uart_write_bytes(UART_NUM_0, (const char *)trailer, sizeof(trailer));
}

// Blocks for the PC's 5-byte reply: [START_BYTE][ACK_FRAME][status][END_BYTE]['\n'].
// Returns 1 for ACK, 0 for NACK, -1 on timeout or a malformed reply.
static int wait_for_pc_ack(void)
{
    uint8_t resp[5];
    int total = 0;
    while (total < (int)sizeof(resp))
    {
        int n = uart_read_bytes(UART_NUM_0, resp + total, sizeof(resp) - total, pdMS_TO_TICKS(2000));
        if (n <= 0) return -1;
        total += n;
    }
    if (resp[0] != START_BYTE || resp[1] != ACK_FRAME || resp[3] != END_BYTE) return -1;
    if (resp[2] == 0x1B) return 1;  // ACK
    return 0;                       // 0x2B NACK, or anything else -- treat as failure to ACK
}

// Sends one frame and waits for ACK, retrying up to MAX_RETRY times (matches the retry budget
// filesystemModule.h already reserves for this protocol). Returns 1 on success, 0 if the PC
// never ACKed after all retries.
static uint8_t send_frame_with_retry(uint8_t frame_type, uint8_t seq, const uint8_t *payload, uint16_t len)
{
    for (int attempt = 0; attempt < MAX_RETRY; attempt++)
    {
        send_frame_raw(frame_type, seq, payload, len);
        if (wait_for_pc_ack() == 1) return 1;
    }
    return 0;
}

/**
 * @brief Sends one file from FATFS to the PC using the framed protocol. "path" is relative to
 * /fatfs (e.g. "payload.csv" or "log/XAL0342_devicelog.txt") -- the PC side already knows which
 * of the two it wants from its own file_list results, so there's no root-vs-log guessing here.
 */
static int file_send(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **) &file_send_args);
    if (nerrors != 0)
    {
        return ESP_FAIL;
    }

    // Belt-and-suspenders: switch_to_uart_raw_mode() (Xaliva_UI_main.c) sets Bypass_mode=1 and
    // then tears down the console task/driver for STM32 passthrough programming, so in practice
    // file_send can't be dispatched at all once bypass mode is active -- the console that would
    // invoke it is gone. This just covers the brief window between the flag being set and the
    // task teardown actually completing.
    if (Bypass_mode)
    {
        printf("file_send: unavailable while in passthrough/bypass mode\n");
        return ESP_FAIL;
    }

    const char *relative_path = file_send_args.path->sval[0];
    char full_path[80];
    snprintf(full_path, sizeof(full_path), FATFS_BASE_PATH"/%s", relative_path);

    FILE *f = fopen(full_path, "rb");
    if (!f)
    {
        printf("file_send: couldn't open \"%s\"\n", full_path);
        return ESP_FAIL;
    }

    uint8_t seq = 0;
    static uint8_t chunk[PAYLOAD_SIZE];
    int ok = 1;

    if (!send_frame_with_retry(HEADER_FRAME, seq++, (const uint8_t *)relative_path, (uint16_t)strlen(relative_path)))
    {
        printf("file_send: PC did not ACK header for \"%s\"\n", relative_path);
        ok = 0;
    }

    while (ok)
    {
        size_t n = fread(chunk, 1, PAYLOAD_SIZE, f);
        if (n == 0) break;
        if (!send_frame_with_retry(DATA_FRAME, seq++, chunk, (uint16_t)n))
        {
            printf("file_send: PC did not ACK a data chunk of \"%s\"\n", relative_path);
            ok = 0;
            break;
        }
        if (n < PAYLOAD_SIZE) break; // short read -- EOF reached on this chunk
    }

    if (ok && !send_frame_with_retry(END_FRAME, seq++, NULL, 0))
    {
        printf("file_send: PC did not ACK end of \"%s\"\n", relative_path);
        ok = 0;
    }

    fclose(f);
    printf(ok ? "file_send: sent \"%s\"\n" : "file_send: failed sending \"%s\"\n", relative_path);
    return ok ? ESP_OK : ESP_FAIL;
}

/**
 * @brief This will erase SPI flash chip.
 */
static int file_remove_all(int argc, char **argv)
{
    esp_err_t ret = ESP_OK;
    if(remove_directory_files(FATFS_BASE_PATH) != ESP_OK)
    {
        if(unmount_fatfs() != true)
        {
            printf("Failed to unmount FAT file system \n");
            return ESP_FAIL;
        }

        if(flash == NULL)
            printf("SPI flash not initalised \n");
        printf("Erasing FATFS...\n");
        int sAddress = MOUNT_OFFSET_ADDRESS;
        for(uint16_t i = 0; i < 12; i++)
        {
            esp_flash_erase_region(flash,sAddress,ERASE_SECTOR_SIZE);
            sAddress += ERASE_SECTOR_SIZE;
            vTaskDelay(pdMS_TO_TICKS(ERASE_DELAY));
        }
        printf("Erased successfully\n");

        // Initialize FAT FS in the partition
        if (!mount_fatfs(PARTITION_LABEL))
        {
            return ESP_FAIL;
        }
    }

    return ret;

}

/**
 * @brief This will print list of files from FATFS.
 */
static int file_list(int argc, char **argv)
{
    if(list(FATFS_BASE_PATH"/", NULL) != ESP_OK)
    {
        printf("Failed to list the files \n");
        return ESP_FAIL;
    }
    if(list(FATFS_BASE_PATH"/log/", NULL) != ESP_OK)
     {
         printf("Failed to list the files \n");
         return ESP_FAIL;
     }
    return ESP_OK;
}

/**
 * @brief This will remove file from FATFS.
 */
static int file_remove(int argc, char **argv)
{
    int nerrors = arg_parse(argc, argv, (void **) &file_args);
    if (nerrors != 0)
    {
//        arg_print_errors(stderr, file_args.end, argv[0]);
        return ESP_FAIL;
    }

    if(remove_file(file_args.filename->sval[0]) != ESP_OK)
    {
        return ESP_FAIL;
    }

    return ESP_OK;
}


/**
 * @brief This will register  file commands to the CLI.
 */
void register_file_commands(void)
{
    const esp_console_cmd_t cmd =
    {
            .command = "file_receive",
            .help = "Command to receive file from ymodem\n",
            .hint = NULL,
            .func = &get_file_from_ymodem,
    };
    ESP_ERROR_CHECK( esp_console_cmd_register(&cmd) );

    log_file_args.log_num = arg_str1(NULL, NULL, "<log file number>", "log file number(1-50)");
    log_file_args.end = arg_end(1);

    const esp_console_cmd_t file_send_cmd =
    {
//            .command = "file_send",
//            .help = "Command to semd file from ymodem\n",
//            .hint = NULL,
//            .func = &send_log_file_from_ymodem,
//            .argtable = &log_file_args
    		  .command = "file_read",
			  .help = "Command to semd file from ymodem\n",
			  .hint = NULL,
			  .func = &send_log_file_from_ymodem,
			  .argtable = &log_file_args
    };
    ESP_ERROR_CHECK( esp_console_cmd_register(&file_send_cmd) );

    const esp_console_cmd_t eraseAll_cmd =
    {
            .command = "file_remove_all",
            .help = "Command to erase all files\n",
            .hint = NULL,
            .func = &file_remove_all,
    };
    ESP_ERROR_CHECK( esp_console_cmd_register(&eraseAll_cmd) );

    file_args.filename = arg_str1(NULL, NULL, "<Filename>", "File to be removed from FATFS");
    file_args.end = arg_end(1);

    const esp_console_cmd_t erase_cmd =
    {
            .command = "file_remove",
            .help = "Command to erase file\n",
            .hint = NULL,
            .func = &file_remove,
            .argtable = &file_args
    };
    ESP_ERROR_CHECK( esp_console_cmd_register(&erase_cmd) );

    const esp_console_cmd_t list_cmd =
    {
            .command = "file_list",
            .help = "Command to list files\n",
            .hint = NULL,
            .func = &file_list,
    };
    ESP_ERROR_CHECK( esp_console_cmd_register(&list_cmd) );

    file_send_args.path = arg_str1(NULL, NULL, "<path>",
            "File to send, relative to /fatfs (e.g. payload.csv or log/XAL0342_devicelog.txt)");
    file_send_args.end = arg_end(1);

    const esp_console_cmd_t download_cmd =
    {
            .command = "file_send",
            .help = "Command to send a file to the PC using the framed protocol\n",
            .hint = NULL,
            .func = &file_send,
            .argtable = &file_send_args
    };
    ESP_ERROR_CHECK( esp_console_cmd_register(&download_cmd) );

}

////////custom protocol file-------------///////////////////

#define UART_PORT UART_NUM_0
#define BUF_SIZEE 2048
//  char temp_file[50] = "/fatfs/testt.bin";
 FILE *sfile = NULL;
// char temp_file[32] = "/fatfs/temp.bin";
 char filename[50]={0};  // To store the received filename

// Sequence number of the most recent DATA_FRAME we actually wrote to disk (and ACKed) for the
// file currently open in sfile. -1 means "no data written yet for this file." The PC retries a
// frame whenever it doesn't see our ACK within its own timeout -- which can happen because our
// ACK was just slow (external SPI flash writes can occasionally take a moment longer than usual),
// not because the frame was actually lost. If we blindly re-fwrite() a retried frame, we silently
// duplicate that chunk in the file. Since a retry always resends the exact same frame we most
// recently processed (never an arbitrarily older one), comparing against just the last-written
// sequence number is enough to recognize "already wrote this, just resend the ACK" safely.
static int last_written_seq = -1;

// Function to send ACK frame
void send_ack() {
    uint8_t ack_frame[] = { START_BYTE, ACK_FRAME, 0x1B,END_BYTE,'\n'};
    uart_write_bytes(UART_PORT, (const char *)ack_frame, sizeof(ack_frame));
    //  printf("ackkkkkkkkkk \n");
}
void send_nack() {
    uint8_t nack_frame[] = { START_BYTE, ACK_FRAME, 0x2B,END_BYTE, '\n'};
    uart_write_bytes(UART_PORT, (const char *)nack_frame, sizeof(nack_frame));
}
// Function to send STOP TRANSMISSION frame
void send_stop_transmission() {
    uint8_t stop_frame[] = { START_BYTE, ACK_FRAME, 0x3B,END_BYTE,'\n' };
    uart_write_bytes(UART_PORT, (const char *)stop_frame, sizeof(stop_frame));
}

/**
 * @brief This will print frame in hex
  *
  * @return void
  */
void print_frame_in_hex(uart_frame_t *frame) {
    printf("Frame in HEX: ");

    // Print start byte
    printf("%02X ", frame->start_byte);

    // Print frame type
    printf("%02X ", frame->frame_type);

    // Print sequence number
    printf("%02X ", frame->sequence_number);

    // Print payload length (in two bytes)
    printf("%02X %02X ", (frame->payload_length >> 8) & 0xFF, frame->payload_length & 0xFF);

    // Print payload
    for (int i = 0; i < frame->payload_length; i++) {
        printf("%02X ", frame->payload[i]);
    }

    // Print CRC (in two bytes)
    printf("%02X %02X ", (frame->crc >> 8) & 0xFF, frame->crc & 0xFF);

    // Print end byte
    printf("%02X\n", frame->end_byte);
}
#define MAX_FRAME_SIZE 1100  // Define a maximum size for the frame buffer
/**
  * @brief This will processed the received frame
  *
  * @return void
  */
void process_received_frame(uart_frame_t *frame, int *retry_count,FILE *file)
{
    if (frame->start_byte != START_BYTE) {
        printf("Invalid start byte\n");
        return;
    }
    if (frame->end_byte != END_BYTE) {
        printf("Invalid end byte\n");
        return;
    }

    *retry_count = 0;
    switch (frame->frame_type)
    {
		case HEADER_FRAME:
			if (sfile)
			{
				// A header frame for a file we already have open. The PC always sends
				// HEADER -> DATA* -> END sequentially and only starts a NEW file's HEADER
				// after seeing our END ack, so this can only be a retransmitted duplicate of
				// the header we already opened and ACKed -- our ACK was just slow, not lost.
				// Previously this branch did nothing at all (no ack, no nack), which left the
				// PC's retry hanging until it gave up and wrongly reported "couldn't open".
				send_ack();
			}
			else
			{
				// The filename is received in the header frame's payload
				snprintf(filename, sizeof(filename), MOUNT_POINT"/%s", frame->payload);
				sfile = fopen(filename, "wb");
				if(!sfile)
				{
					// This codebase has a known history of fd exhaustion (ENFILE) elsewhere --
					// see debug_dump_open_fds's own comment, added to chase the same symptom
					// during BLE OTA. Reuse it here rather than guessing again: this prints
					// exactly which fd slots are held open right at the moment fopen() failed,
					// which will confirm or rule out the same class of leak for uploads too.
					debug_dump_open_fds("file_receive_header_open_failed");
					send_nack();
				}
				else
				{
					last_written_seq = -1;
					send_ack();
				}
			}
			break;
		case DATA_FRAME:
			if ( frame->payload_length > 0)
			{
				// printf("Received DATA frame, writing payload, Sequence: %d\n", frame->sequence_number);
				// Write the payload to the file
				if (!sfile)
                {
                //printf("Failed to open file: \n" );
                send_nack();
                //negative ack
                }
                else if (frame->sequence_number == last_written_seq)
                {
                    // Retransmitted duplicate of the chunk we just wrote (see last_written_seq
                    // above) -- re-ACK without writing again so we don't duplicate this chunk.
                    send_ack();
                }
                else
                {
                    //printf("105 t\n");
					//size_t written ;
                    fwrite(frame->payload, 1, frame->payload_length, sfile);
                    last_written_seq = frame->sequence_number;
                    //printf("105 s %d/n",written);
                    send_ack();  // Send acknowledgment for data frame
                }
            }
            break;
        case END_FRAME:
            // Close the file
            if (sfile)
            {
                fclose(sfile);
                sfile = NULL;
                send_ack();  // Send acknowledgment for end frameSTM32_fwupdate
                //printf("125 \n");
                if(strstr(filename,".bin"))
                {
                	//nvs_set_OTA((uint8_t)1);
                }
            }
            else
            {
                // sfile is already NULL here. This isn't necessarily a protocol error -- it's
                // also exactly what happens if the PC's retry logic resent this END frame
                // because it didn't see our ACK within its own timeout, while we were still
                // inside fclose() above (external SPI flash + wear levelling can occasionally
                // make that close take a little longer than a plain data-frame write). By the
                // time this retransmitted frame gets processed, the file has ALREADY been
                // closed and saved successfully by the first attempt. NACKing it here used to
                // tell the PC "the end was rejected," which drove it into a retry loop against
                // an already-finished transfer until it gave up -- even though the upload had
                // actually succeeded. ACK instead: re-confirming "yes, already closed" is the
                // correct, safe response to a duplicate end-of-transfer frame.
                send_ack();
                //printf("126 \n");
            }
            // printf("Received END frame, closing file: %s\n", filename);
            break;
        case STOP_TRANSMISSION:
        	// Close the file
        	if (sfile)
        	{
        		fclose(sfile);
        		sfile = NULL;
        	}
        	send_stop_transmission();
        	stop_transmission=1;
        	// printf("Received END frame, closing file: %s\n", filename);
        	break;
        default:
            printf("Unknown frame type: %02X\n", frame->frame_type);
        break;
    }
}

/**
  * @brief This will received frame
  *
  * @return void
  */
void receive_frame_via_uart(FILE *ffd)
{
    uart_frame_t frame;
    uint8_t buffer[BUF_SIZEE];
    int length;
    int retry_count = 0;
    printf("receiving\n");

    while (1)
    {

        // Read the start byte (1 byte)
        // length = uart_read_bytes(UART_PORT, buffer, 1, pdMS_TO_TICKS(1000));
        length = uart_read_bytes(UART_PORT, buffer, 1, pdMS_TO_TICKS(6000));
        // buffer[29]= '\0';
        // printf("received_byte  buffer %d and %c \n",buffer[0],buffer[0]);
        // printf("received_byte  buffer %s \n",buffer);

        if (length == 1 && buffer[0] == START_BYTE)
        {
            frame.start_byte = buffer[0];
            buffer[0]=0;
            // Read the rest of the frame header (3 bytes)
            length = uart_read_bytes(UART_PORT, buffer, 4, pdMS_TO_TICKS(1000));
            if (length == 4)
            {
                frame.frame_type = buffer[0];
                frame.sequence_number = buffer[1];
                frame.payload_length = (buffer[2] << 8) | buffer[3];
                // printf("received_byte frame_type %d-%c sequence_number %d-%c  payload_length %d-%c \n",frame.frame_type,frame.frame_type,frame.sequence_number,frame.sequence_number,frame.payload_length,frame.payload_length    );
                // printf("Raw bytes frame_type0 %d-%c sequence_number1 %d-%c  payload_length2 %d-%c payload_length3 %d-%c  \n",  buffer[0], buffer[0], buffer[1], buffer[1], buffer[2], buffer[2], buffer[3], buffer[3]);
                buffer[0]=buffer[1]=buffer[2]=buffer[3]=0;
                // Read the payload (up to 2000 bytes)
                if (frame.payload_length <= PAYLOAD_SIZE)
                {

                    length = uart_read_bytes(UART_PORT, frame.payload, frame.payload_length, pdMS_TO_TICKS(1000));
                    // printf("reading the data check %d\n",length);
                    // printf("rx payload: %s :- length : %d",frame.payload,frame.payload_length);
                    if (length == frame.payload_length)
                    {
						frame.payload[length] = '\0';
                        // Read CRC and end byte (3 bytes)
                        length = uart_read_bytes(UART_PORT, buffer, 3, pdMS_TO_TICKS(1000));

                        // if (length == 3)
                        {
                            frame.crc = (buffer[0] << 8) | buffer[1];
                            frame.end_byte = buffer[2];

                            // Process the received frame
                            process_received_frame(&frame, &retry_count,ffd);
                        }
                    }
                    else
                    {
                        printf("404 error\n");
                    }
                }
            }
        }
        if(stop_transmission)
        {
        	stop_transmission =0;
        	break;
        }
    }
}
