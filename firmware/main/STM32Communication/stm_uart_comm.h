/*
 * stm_uart_comm.h
 *
 *  Created on: 02-Apr-2024
 *      Author: root
 */
#ifndef ESP_XALIVA_FW_MAIN_CMD_UART_H_
#define ESP_XALIVA_FW_MAIN_CMD_UART_H_
#define CRC32CHECKSUMSIZE       (4)
#define PACKED					__attribute__ ((__packed__))
#include<stdint.h>
#include<stddef.h>
#include<stdbool.h>
#define FLAG_BYTE               (0x55)
#define MAX_PAYLOAD             (65536)
#define CRC32CHECKSUMSIZE       (4)
#define BLISTER1_MOTOR          (1 << 0)
#define BLISTER2_MOTOR          (1 << 1)
#define VALVE_MOTOR             (1 << 2)
#define All_commands					3
#define Get_version						3
#define Get_temp						3
#define Get_time						3
#define Get_POST						3
#define Get_Optical_Value				5
#define Cartridge_Present				4
#define Hi_res_10_sec					15
#define Hi_res_1_sec					5
#define Wait_for_cartridge_second_pkt	12
#define wait_for_cartridge_all_pkt		10
#define Cancel_Motor_Full
#define Get_parameters					3

extern uint8_t Wait_SHAKEY_STM32;
extern volatile bool Set_time_command;
extern uint8_t stm32_temp;
extern bool log_last_cartridge;
extern char wkday[10];
extern uint8_t hr,mn;
extern uint8_t cart_status;
volatile extern uint8_t retrycount;

extern uint16_t OpticalValue;
extern uint32_t hiRezData_SampleFrequency;

extern bool store_highspeed_data,store_single_data,store_hirez_only;
extern uint8_t OTAPacket_ack;
extern uint8_t STM32_SHA1_KEY[20];
extern bool single_data_active;

typedef struct PACKED {
    uint8_t hours;
    uint8_t minutes;
    uint8_t seconds;
    uint8_t amPM;                   // 0 - 24-hour format; else, AM/PM
} stm32time_t;

typedef enum {
    MONDAY = 1,
    TUESDAY,
    WEDNESDAY,
    THURSDAY,
    FRIDAY,
    SATURDAY,
    SUNDAY,
} dayOfWeekCodes_t;

typedef struct PACKED {
    uint8_t day;
    uint8_t month;
    uint8_t date;
    uint8_t year;                   // Exclusive of 'century', i.e., '24' means '2024'
} stm32date_t;
typedef union{
    uint32_t word;
    uint16_t s_word;
    char c[4];
}convto32;
typedef struct PACKED {
     uint8_t ACK : 2;
     uint8_t post_result: 1;
     uint8_t pending: 1;
     uint8_t NAK: 3;
     uint8_t RTC: 1;
     uint8_t Status_data: 4;
     uint8_t reserverd_2: 4;
     uint8_t blister_1: 4;
     uint8_t blister_2:4;
     uint8_t valve: 4;
     uint8_t cartridge :2;
     uint8_t reserved_1 :1;
} Status_word;
typedef struct {
     uint32_t coarse;           // Year, month, date, day, hours, minutes.
     uint16_t fine;             // Seconds
     uint16_t tick;             // Fraction of a second, or "ticks" (the tick is sub-millisecond)
} timestamp_t;

typedef struct PACKED {
    uint8_t flag;              // Must equal FLAG_BYTE (0x55)
    uint8_t cmd;               // The command byte
    uint32_t status;           // Equal to zero if ACK, or else a bitmask of error statuses
    uint32_t timestamp;        // A 1-millisecond resolution, monotonically increasing system 'tick'.
                               // This is set by the STM32 whenever it sends a packet to the ESP32.
                               // This 'tick' is provided by the STM32 'HAL_GetTick()' API, and is
                               // independent of the STM32's RTC function.
    uint16_t sequencenumber;   // Each command issued by the ESP32 is tagged with a sequence number; STM32 responses echo it.
    uint16_t length;           // Each command may be followed by up to MAX_PAYLOAD (64Kbytes) of data (if no payload, length is 0)
} stm32hdr_t;
typedef enum {
	CMD_NULL_CMD = 0,                  // For debugging, development, etc

	CMD_GET_VERSION = 1,
	CMD_GET_TEMPERATURE,
	CMD_GET_TIME,
	CMD_SET_TIME,
	CMD_GET_POST,

	CMD_SET_LED = 18,
	CMD_GET_OPTICAL_VALUE,
	CMD_CARTRIDGE_PRESENT,


	CMD_MOTOR_FULL = 33,
	CMD_MOTOR_HOME,
	CMD_WAIT_FOR_CARTRIDGE_WITHOUT_LOCK,
	CMD_WAIT_FOR_CARTRIDGE_WITH_LOCK,
	CMD_CANCEL_WAIT_FOR_CARTRIDGE,
	CMD_CANCEL_MOTOR_HOME,
	CMD_CANCEL_MOTOR_FULL,

//	CMD_RUN_TEST = 49,
//	CMD_CANCEL_RUN_TEST,
	CMD_SET_PARAMETER=49,
	CMD_GET_PARAMETER,

	CMD_Application_Code_data=0xf1,
	CMD_Application_Code_verify,
	CMD_Jump_To_App,
	CMD_ERASE_FLASH,
} stm32cmd_t;


typedef struct PACKED {

    // Number of HI_REZ_OPTICAL_DATA packets to send.
    // Underlying feature not yet implemented: present
    // FW assumes this value is 0 (no packets sent,
    // only motor movements). Actual value is ignored.
    uint8_t hi_rez_pkts;

    uint8_t motorID;
    uint8_t sgcsConf[3];        // SGSCONF bytes

    // Depending on 'spin or step' setting, the
    // 'pulseRampPerDiv' field is interpreted as
    // either 'pulses per div' or 'ramp per div':
    uint32_t pulseRampPerDiv;

    // The Configuration Byte:
    uint8_t direction:1;
    uint8_t spinStep:1;
    uint8_t stallguard:1;
    uint8_t opticalmotorsensor:1;
    uint8_t RESERVED:4;

    uint16_t speed;
    uint32_t stepcount;
} dmotorFullPayload_t;
extern stm32hdr_t retry_header;
extern uint8_t last_response_cmd;
extern volatile bool    g_get_time_reply_seen; /* set by Get_time ACK reply handler */
extern volatile uint8_t g_get_time_reply_rtc;  /* RTC bit from that reply's status word */
void stm32_comm_init(void);
void stm32_uart_flush_rx(void);
void send_command(stm32hdr_t *header,uint8_t *payload,size_t size);
void retry_commad();

uint32_t caluclate_crc32(uint32_t crc, const unsigned char *data, size_t length);
int stm32_set_time();
void get_time_esp32();
void stm32_get_time();
void cartridge_present(void);
void clean_onetime();
void home_motor(void);
void motor_full(uint8_t *);
void set_led(void);
void stm32_reset(void);
void stm32_off(void);
void stm32_getversion(void);
void stm32_get_parameter(void);
void stm32_set_parameter(void);
void stm32_getTemperature(void);
void register_uart_command(void);
void parse_command_response_data(uint8_t *resData,uint16_t size);
void store_stm32_version(char * data);
#endif /* ESP_XALIVA_FW_MAIN_CMD_UART_H_ */
