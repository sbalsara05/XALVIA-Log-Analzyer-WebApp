/*
 * stm_uart_comm.c
 *
 * Created on : 02-Apr-2024
 * Author     : root
 */

#include "stm_uart_comm.h"
#include "Xaliva_UI_main.h"
#include "T0T10Detect/t0_t10_detect.h"

/* =========================================================
 *                      DEFINES
 * ========================================================= */
#define TEST_TIMEOUT                 500     /* 500 * 100 = 50,000 ms (50 sec) */
#define TEST_DELAY                   100
#define RX_BUF_SIZE                  (1 * 2048)

#define STM32_UART_TASK_STACK_SIZE   (10 * 1024)
#define STM32_UART_TASK_PRIORITY     12

#define DELAY_1_SECOND               1000
#define BOOT_TEST_TIMEOUT            5        /* seconds */

#define GPIO_STATE_HIGH              1
#define GPIO_STATE_LOW               0

/* Binary printing helpers — expands a value into individual bit arguments for printf */
#define BITS2(v)  ((v)>>1)&1, (v)&1
#define BITS3(v)  ((v)>>2)&1, ((v)>>1)&1, (v)&1
#define BITS4(v)  ((v)>>3)&1, ((v)>>2)&1, ((v)>>1)&1, (v)&1

#define START_OF_FRAME               0x3A
#define END_OF_FRAME                 0x3B
#define EOF_MAX_COUNT                3

/** Maximum packet size handled by the static TX buffer.
 *  Normal command payloads are ≤200 bytes (retry_payload).
 *  Large OTA firmware-data packets fall back to a heap allocation. */
#define TX_PACKET_STATIC_MAX  (sizeof(stm32hdr_t) + 256u + CRC32CHECKSUMSIZE)

/* =========================================================
 *                  GLOBAL VARIABLES
 * ========================================================= */
uint8_t cart_status = 0;

stm32hdr_t retry_header = {0};
uint8_t retry_payload[200] = {0};
uint16_t retry_size = 0;

static bool onetime = 0;
static bool onetime_send = 0;
static uint8_t CurrentCommand = 0;

/* Command byte actually echoed back by the most recent validated (CRC-OK,
 * FLAG_BYTE-matched) response frame, set unconditionally in
 * parse_command_response_data() regardless of what's currently expected.
 * Exists so call sites that poll Event_data waiting for a *specific*
 * command's response (e.g. the boot-time RTC check waiting on CMD_GET_TIME)
 * can verify the frame that just updated Event_data was actually that
 * command's response, rather than trusting whatever frame happened to land
 * -- see the CurrentCommand==resData[1] check below, which is disabled. */
uint8_t last_response_cmd = 0;

/* RTC-valid bit as carried by the most recent ACK==1 Get_time reply frame,
 * captured straight from that frame's status word in the CMD_GET_TIME case of
 * parse_command_response_data(). The boot-time RTC check used to infer this
 * from Event_data.RTC / Status_data / last_response_cmd, but Event_data is a
 * shared struct written field-by-field by the RX task while the main task
 * clears it with clean_struct(), so a stale/partially-cleared combination
 * (RTC==0 && Status_data==5) could be misread as "RTC invalid" even though
 * every Get_time reply from the STM32 had RTC==1. Caller clears
 * g_get_time_reply_seen before sending Get_time and waits for it to be set. */
volatile bool    g_get_time_reply_seen = false;
volatile uint8_t g_get_time_reply_rtc  = 0;

Status_word Event_data = {0};
Status_word local_event_data = {0};
timestamp_t Event_time = {0};

static QueueHandle_t uart_rx_queue;
static int count = 0;
static uint16_t d_count = 0;

static uint8_t rx_buffer[RX_BUF_SIZE] = {0};

/** Static TX packet buffer — avoids per-call heap allocation on the hot
 *  UART send path.  Sized for all normal commands; OTA data uses heap. */
static uint8_t s_tx_packet[TX_PACKET_STATIC_MAX];

uint8_t hr = 0;
uint8_t mn = 0;
char wkday[10] = "";

uint16_t OpticalValue = 0;
uint16_t Set_opticalvalue = 0;
uint16_t std_deviation = 0;

uint32_t parameter_valid = 0;
uint32_t hiRezData_SampleFrequency = 0;

char optical_data[4100] = {0};
char single_data[400] = {0};

/* =========================================================
 *                  EXTERN VARIABLES
 * ========================================================= */
extern bool store_highspeed_data;
extern bool store_single_data;
extern bool store_hirez_only;

extern uint8_t OTAPacket_ack;
extern uint8_t STM32_SHA1_KEY[20];

/* =========================================================
 *                STATIC FUNCTION PROTOTYPES
 * ========================================================= */
static uint8_t parse_motor_status_string(const char *data);
static uint8_t stm32_hw_rev_from_digit_bits(uint8_t raw);

/* =========================================================
 *                  MODE / STATE
 * ========================================================= */
char version[50] = {0};
int8_t Bypass_mode = 0;
uint8_t motor_command_timeout = 0;

/* =========================================================
 *                  COMMAND ARGUMENTS
 * ========================================================= */
static struct
{
    struct arg_str *timedate;
    struct arg_end *end;
} cmd_args;

/* =========================================================
 *                  LOGGING / STRINGS
 * ========================================================= */
static const char *TAG = "CMD_UART";

char *weekday[7] =
{
    "Sun",
    "Mon",
    "Tue",
    "Wed",
    "Thu",
    "Fri",
    "Sat"
};


/**
 * @brief This will clean the one-time logging flags.
 *
 * Resets the onetime flags used to control logging behavior.
 */
void clean_onetime()
{
	onetime=0;
	onetime_send=0;
}

/**
 * @brief Store STM32 firmware version string.
 *
 * Copies the global STM32 version string into the provided buffer.
 *
 * @param data Destination buffer to store the version string
 */
void store_stm32_version(char * data)
{
//	strcpy(data,temp);
	strcpy(data,version);
}

/**
 * @brief Parse date and time received from STM32 and set ESP32 RTC.
 *
 * Converts the received date-time payload into UNIX time and sets the ESP32 RTC.
 *
 * @param date Pointer to 8-byte date-time array
 */
void parse_date_time(uint8_t *date)
{
	struct timeval tv = {0, 0};

	stm32time_t newTime = {
	        date[4],     // hours
	        date[5],     // minutes
	        date[6],     // seconds
	        date[7],     // amPM
	    };

	    stm32date_t newDate = {
	        date[0],     // day of the week (i.e., 'Monday')
	        date[1],     // month
	        date[2],     // day of the month (i.e., '12th')
	        date[3],     // year (offset from 2000)
	    };

	printf("%d:%d:%d %d-%d-%d\n",newTime.hours,newTime.minutes,newTime.seconds,newDate.date,newDate.month,newDate.year);

	/* Compute UTC Unix timestamp directly — avoids mktime() which applies the
	 * system timezone and produces a timestamp offset by however many minutes
	 * the local TZ differs from UTC.  The STM32 RTC stores wall-clock time
	 * with no timezone information; we treat it as UTC throughout. */
	int yr = 2000 + newDate.year;

	/* Days from Unix epoch (1970-01-01) to Jan 1 of yr */
	int y = yr - 1;
	int epoch_days = y*365 + y/4 - y/100 + y/400
	               - (1969*365 + 1969/4 - 1969/100 + 1969/400);

	/* Add days for each completed month in the current year */
	static const int month_days[13] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
	int leap = ((yr%4==0 && yr%100!=0) || yr%400==0) ? 1 : 0;
	for(int m = 1; m < (int)newDate.month; m++)
		epoch_days += month_days[m] + (m == 2 ? leap : 0);
	epoch_days += newDate.date - 1;

	tv.tv_sec = (time_t)((int64_t)epoch_days * 86400
	                     + newTime.hours   * 3600
	                     + newTime.minutes * 60
	                     + newTime.seconds);

	printf("tv.tv_sec=%ld\n", (long)tv.tv_sec);
	settimeofday(&tv, NULL);

	/* Set display globals directly from the received values — do NOT read
	 * them back from the struct tm after mktime() has touched it. */
	hr = newTime.hours;
	mn = newTime.minutes;

	/* Weekday: Unix epoch (1970-01-01) was a Thursday (tm_wday == 4). */
	int wday_idx = (int)(((int64_t)epoch_days + 4) % 7);
	strcpy(wkday, weekday[wday_idx]);
}

/**
 * @brief Parse optical sensor values from STM32 response.
 *
 * Extracts set value, current optical value, and standard deviation
 * from the response payload.
 *
 * @param data Payload containing optical sensor values
 */
void parse_wait_for_cartridge(uint8_t *data)
{
	Set_opticalvalue = data[0] | data[1] << 8 ;
	OpticalValue 	 = data[2] | data[3] << 8 ;
	std_deviation 	 = data[4] | data[5] << 8 ;
	printf("%x %x %x \n",Set_opticalvalue,OpticalValue,std_deviation);
}

/**
 * @brief Parse STM32 status word into event structure.
 *
 * Decodes ACK, NAK, pending, RTC and other status bits
 * from the 32-bit status word.
 *
 * @param data 32-bit status word from STM32
 */
void Status_word_parse(uint32_t data)
{

	Event_data.ACK         = data >> 30  & 3;
	Event_data.post_result = data >> 29  & 1;
	Event_data.pending     = data >> 28  & 1;
	Event_data.NAK         = data >> 25  & 7;
	if(Event_data.ACK==1)
	{
	Event_data.pending     = data >> 28  & 1;
	Event_data.NAK         = data >> 25  & 7;
	Event_data.RTC         = data >> 24  & 1;
	Event_data.Status_data = data >> 20  & 0xf;
	Event_data.blister_1   = data >> 12  & 0xf;
	Event_data.blister_2   = data >> 8   & 0xf;
	Event_data.valve       = data >> 4   & 0xf;
	Event_data.cartridge   = data >> 2   & 3;
	}
	local_event_data = Event_data;
}
/**
 * @brief Parse and handle STM32 command response packet.
 *
 * Validates CRC, parses status word, sequence number and payload.
 * Handles command-specific processing like version/time/OTA/optical values.
 *
 * @param resData Pointer to received packet buffer
 * @param size Length of received packet
 */
void parse_command_response_data(uint8_t *resData,uint16_t size)
{
	 convto32 temp ={0};
	 uint8_t payload[10];
	 uint8_t date_time[9]={0};
	 uint32_t checksum =0;
	 uint16_t length=0,i=0,j=14;

	 int len=0;
	 char tempdata[10]={0};
	 char data[200]={0};

	 /* Minimum valid packet: flag(1) + cmd(1) + status(4) + timestamp(4) +
	  * seqnum(2) + length(2) + CRC(4) = 18 bytes. Reject anything shorter. */
	 if (size < (sizeof(stm32hdr_t) + CRC32CHECKSUMSIZE))
	 {
		 printf("[UART] parse_command_response_data: packet too short (%d bytes)\n", size);
		 return;
	 }

	 temp.c[0]=resData[size-4];
	 temp.c[1]=resData[size-3];
	 temp.c[2]=resData[size-2];
	 temp.c[3]=resData[size-1];
	 uint32_t rx_crc      = temp.word;
	 checksum = crc32(resData, size - CRC32CHECKSUMSIZE);
	 if(checksum == temp.word && FLAG_BYTE == resData[0] )//&& CurrentCommand == resData[1])
	 {
		 last_response_cmd = resData[1];
		 temp.word=0;
		 /****************Status Data *************/
		 temp.c[0]=resData[2];
		 temp.c[1]=resData[3];
		 temp.c[2]=resData[4];
		 temp.c[3]=resData[5];
		 Status_word_parse(temp.word);
		 {
		     uint16_t rx_payload_len = resData[12] | (resData[13] << 8);
		     printf("RX: Flag %02X, Cmd %02X, Ack %d%d, post %d, pend %d, Nak %d%d%d, RTC %d, Pl %d%d%d%d, cart %d%d, crc=%08X, computed=%08X",
		             resData[0], resData[1],
		             BITS2(local_event_data.ACK), local_event_data.post_result, local_event_data.pending,
		             BITS3(local_event_data.NAK), local_event_data.RTC,
		             BITS4(local_event_data.Status_data), BITS2(local_event_data.cartridge),
		             rx_crc, checksum);
		     if (rx_payload_len > 0 && rx_payload_len <= (size - sizeof(stm32hdr_t) - CRC32CHECKSUMSIZE))
		     {
		         printf(", payload(%u):", rx_payload_len);
		         for (uint16_t _i = 0; _i < rx_payload_len; _i++)
		             printf(" %02X", resData[sizeof(stm32hdr_t) + _i]);
		     }
		     if (resData[1] == CMD_GET_OPTICAL_VALUE && rx_payload_len >= 2)
		     {
		         uint16_t rx_optical = resData[14] | (resData[15] << 8);
		         printf(", optical_value %u", rx_optical);
		     }
		     printf("\n");
		 }
		 /****************Time Stamp *************/
//		 temp.word=0;
//		 temp.c[0]=resData[6];
//		 temp.c[1]=resData[7];
//		 temp.c[2]=resData[8];
//		 temp.c[3]=resData[9];
//		 Event_time.coarse=temp.word;
//		 temp.word=0;
//		 temp.c[0]=resData[10];
//		 temp.c[1]=resData[11];
//		 Event_time.fine=temp.word;
//		 temp.word=0;
//		 temp.c[0]=resData[12];
//		 temp.c[1]=resData[13];
//		 Event_time.tick=temp.s_word;
//		 temp.word=0;
		 /****************Sequence Number *************/
		 if(Event_data.ACK==3)
		 {
			 if(run_test_log)
				 log_data_full(123,resData,size);
			 else
				 command_templog(resData,size);
			 event_flags.commmand_timeouton=0;
		 }
		 if(local_event_data.ACK==2 ||Event_data.ACK ==2)
		 {
			 switch(resData[1])
			 {
			  case CMD_GET_VERSION:
				  event_flags.command_timeoutvalue=Get_version;
				  break;
			  case CMD_GET_TIME:
				  event_flags.command_timeoutvalue=Get_time;
				  break;
			  case CMD_GET_TEMPERATURE:
				  event_flags.command_timeoutvalue=Get_temp;
				  break;
			  case CMD_GET_POST:
				  event_flags.command_timeoutvalue=Get_POST;
				  break;
			  case CMD_GET_OPTICAL_VALUE:
				  event_flags.command_timeoutvalue=Get_Optical_Value;
				  break;
			  case CMD_CARTRIDGE_PRESENT:
				  event_flags.command_timeoutvalue=Cartridge_Present;
				  break;
			  case CMD_MOTOR_FULL:
				  event_flags.command_timeoutvalue=motor_command_timeout;
				  break;
			  case CMD_WAIT_FOR_CARTRIDGE_WITHOUT_LOCK:
				  event_flags.command_timeoutvalue=Wait_for_cartridge_second_pkt;
				  break;
			  case CMD_GET_PARAMETER:
				  event_flags.command_timeoutvalue=Get_version;
				  break;
			  case CMD_Application_Code_verify:
				  event_flags.command_timeoutvalue=5;
				  break;
			  case CMD_ERASE_FLASH:
				  event_flags.command_timeoutvalue=5;
				  break;
			 }
			 if(resData[1]== CMD_Application_Code_data )
			 {
				 if(Event_data.ACK==3)
				 {
					 OTAPacket_ack =1;
				 }
				 else
				 {
					 OTAPacket_ack =0;
				 }
			 }
			 if((run_test_log ||run_test_log==0) && resData[1]!=CMD_Application_Code_data)
			 {
				 char *ptr = data;
				 if(resData[1]==20)
				 {
					 if(onetime==0 && run_test_log==1)
					 {
						 onetime=1;
						 log_data_full(123,resData,size);
					 }
					 if(onetime==0 && run_test_log==0)
					 {
						 onetime=1;
						 command_templog(resData,size);
//						 log_data_full(123,resData,size);
					 }
				 }
				 else
				 {
					 onetime=0;
					 if(run_test_log)
						 log_data_full(123,resData,size);
					 else
					 {
						 if(resData[1]==50)
						 {
							 if(event_flags.stm32parameter==0)
								 command_templog(resData,size);
						 }
						 else
							 command_templog(resData,size);
					 }
				 }
			 }
			return;
		 }
		 temp.word=0;
		 temp.c[0]=resData[10];
		 temp.c[1]=resData[11];
		 current_sequence=temp.s_word;
		 temp.word=0;
		 temp.c[0]=resData[12];
		 temp.c[1]=resData[13];
		 length = temp.s_word;
		 if(Event_data.ACK!=1)
		 {
			 return;
		 }
		 switch(resData[1])
		 {
		 	 case CMD_MOTOR_FULL:
		 		char *p=NULL;
		 		if(local_event_data.Status_data==3&& run_test_log==1)
		 		{
		 			//						 j=14;
		 			uint16_t data = hiRezData_SampleFrequency *10 *2;
		 			p = (length >= data) ? optical_data : single_data;
		 			len=0;
//		 			 for (i = 0; i < size; i++)
//		 			 {
//		 				 sprintf(&p[len], "%02x", resData[i]);
//		 				 len += 2;
//		 			 }
//		 			 p[len] = '\0';
		 			 if(length>=data)
		 			 {
		 				 log_data_full(123,resData,size);
//		 				 log_data_full(123,optical_data);
		 				 t0_capture_feed(resData,size);   /* mirror burst samples for new T0 detection */
		 				 printf("optstore\n");
		 				store_hirez_only=0;
		 				first_data=1;
		 				event_flags.command_timeoutvalue=5;
		 			 }
		 			 else
		 			 {
		 				if(local_event_data.pending==0)
		 				{
		 					last_data=1;
		 				}
		 				log_data_full(123,resData,size);
		 				//		 				 log_data_full(123,single_data);
		 				t0_capture_feed(resData,size);   /* mirror regular 1s packet samples for new T0 detection */
		 				store_highspeed_data=1;
		 				printf("s_data\n");
		 				event_flags.command_timeoutvalue=5;
		 			 }
		 		 }
		 		 else if (local_event_data.Status_data==14 && run_test_log==1)
		 		 {
//		 			 p=single_data;
//		 			 len=0;
//		 			 for (i = 0; i < size; i++)
//		 			 {
//		 				 sprintf(&p[len], "%02x", resData[i]);
//		 				 len += 2;
//		 			 }
//		 			 p[len] = '\0';
//		 			 log_data_full(123,single_data);
//		 			 memset(single_data,0,sizeof(single_data));
		 			 log_data_full(123,resData,size);
		 			 char temp[5]={0};
		 			 memset(data,0,sizeof(data));
		 			 for(i=0,j=14;i<length;i++,j++)
		 			 {
		 				 sprintf(temp,"%c",resData[j]);
		 				 strcat(data,temp);
		 				 memset(temp,0,sizeof(temp));
		 			 }
		 			 motor_full_err = parse_motor_status_string(data);
		 			 if (motor_full_err) printf("Status = %s \n", data);
		 		 }
		 		else if (local_event_data.Status_data==1 && run_test_log==1)
		 		{

		 			 log_data_full(123,resData,size);
		 		}
		 		else if (local_event_data.Status_data==1 && run_test_log==0)
		 		{
		 			command_templog(resData,size);
		 		}
		 		else if(local_event_data.Status_data==14 && run_test_log==0)
		 		{
		 			command_templog(resData,size);
		 			char temp[5]={0};
		 			memset(data,0,sizeof(data));
		 			for(i=0,j=14;i<length;i++,j++)
		 			{
		 				sprintf(temp,"%c",resData[j]);
		 				strcat(data,temp);
		 				memset(temp,0,sizeof(temp));
		 			}
		 			motor_full_err = parse_motor_status_string(data);
		 			if (motor_full_err) printf("Status = %s \n", data);
		 		}
		 		break;
		 case CMD_CARTRIDGE_PRESENT:
			 if(run_test_log==1)
			 {
				 if(local_event_data.cartridge==cart_status ||cart_status==4)
				 {
//				 char *p=data;
//				 len=0;
//				 for (i = 0; i < size; i++)
//				 {
//					 sprintf(&p[len], "%02x", resData[i]);
//					 len += 2;
//				 }
//				 p[len] = '\0';
//				 log_data_full(123,data);
				 log_data_full(123,resData,size);
//				 memset(single_data,0,500);
				 cart_status=5;
				 }
				 if(cartridge_timeout>=299)
				 {
					 log_data_full(123,resData,size);
				 }
			 }
			 else
			 {
				 if((local_event_data.cartridge==0 && local_event_data.ACK==1))
				 {
					 command_templog(resData,size);
				 }
				 if(event_flags.shutdown_count>=299 || cartridge_timeout>=299)
				 {
					 printf("last log..\n");
					 if(event_flags.tempfileopen && log_last_cartridge==0 )
					 {
						 command_templog(resData,size);
						 log_last_cartridge=1;
					 }

				 }
			 }
			 break;
		 case CMD_GET_OPTICAL_VALUE:
			 temp.c[0]=resData[14];
			 temp.c[1]=resData[15];
			 OpticalValue=temp.s_word;
			 if(single_data_active)
			 {
//				 char *ptr = data;
//				 len=0;
//				 for (i = 0; i < size; i++)
//				 {
//					 sprintf(&ptr[len], "%02x", resData[i]);
//					 len += 2;
//				 }
//				 ptr[len] = '\0';
//				 log_data_full(123,data);
				 log_data_full(123,resData,size);
				 store_single_data = 1;
				 single_data_active = 0;
			 }
			 break;
		 case CMD_Application_Code_verify:
			 if(length == 20)
			 {
				 event_flags.commmand_timeouton=0;
				 memcpy(STM32_SHA1_KEY, &resData[j], 20);
				 Wait_SHAKEY_STM32 = 1;
				 for (i = 0; i < 20; i++)
					 printf("%02x", resData[j + i]);
				 printf("\n");
			 }
			 break;
		 case CMD_GET_VERSION:
			 j=16;
			 memset(version, 0, sizeof(version));
			 for (i = 0; i < length-2; i++)
				 version[i] = (char)resData[j + i];
			 strcpy(event_flags.st_fw_version,version);
			 /* resData[14] is digit-packed strap bits, not a plain number -- see
			  * stm32_hw_rev_from_digit_bits(). resData[15] is left untouched. */
			 uint8_t hw_rev = stm32_hw_rev_from_digit_bits(resData[14]);
			 printf("version = %s\n hw_version %d %x",version,hw_rev,resData[15]);
			 sprintf(event_flags.st_hw_version,"rev%d.%x",hw_rev,resData[15]);
			 command_templog(resData,size);
			 break;
		 case CMD_GET_TIME:
			 event_flags.commmand_timeouton=0;
			 {
				 /* Only a Get_time reply with Status_data==5 counts (same
				  * qualifier the boot check always used). The RTC bit is read
				  * directly from this frame, not from Event_data. */
				 uint32_t sw = (uint32_t)resData[2] | ((uint32_t)resData[3] << 8) |
				               ((uint32_t)resData[4] << 16) | ((uint32_t)resData[5] << 24);
				 if(((sw >> 20) & 0xf) == 5)
				 {
					 g_get_time_reply_rtc  = (uint8_t)((sw >> 24) & 1);
					 g_get_time_reply_seen = true;
				 }
			 }
			 /* Only process responses that carry a full 8-byte time payload.
			  * Zero-length ACK packets (size==18: 14 hdr + 0 payload + 4 CRC)
			  * contain no time data — skipping them avoids parsing garbage. */
			 if(size >= 26) {  /* 14 hdr + 8 payload + 4 CRC */
				 memcpy(date_time,&resData[14],8);
				 parse_date_time(date_time);
				 event_flags.get_time_received = 1;
			 }
			 command_templog(resData,size);
			 break;
		 case CMD_WAIT_FOR_CARTRIDGE_WITHOUT_LOCK:
			 if(Event_data.cartridge==1)
			 {
//				 char *ptr = data;
//				 len=0;
//				 for (i = 0; i < size; i++)
//				 {
//					 sprintf(&ptr[len], "%02x", resData[i]);
//					 len += 2;
//				 }
//				 ptr[len] = '\0';
//				 log_data_full(123,data);
				 log_data_full(123,resData,size);
//				 memset(single_data,0,sizeof(single_data));
			 }
			 payload[0]=resData[14];
			 payload[1]=resData[15];
			 payload[2]=resData[16];
			 payload[3]=resData[17];
			 payload[4]=resData[18];
			 payload[5]=resData[19];
			 parse_wait_for_cartridge(payload);
			 event_flags.command_timeoutvalue=wait_for_cartridge_all_pkt;
			 break;
		 case CMD_GET_TEMPERATURE:
			 command_templog(resData,size);
			 temp.word=0;
			 temp.c[0]=resData[14];
			 temp.c[1]=resData[15];
			 OpticalValue=temp.s_word;
			 printf("temperature data=%d\n",OpticalValue);
			 stm32_temp=resData[14];
			 break;
		 case CMD_GET_PARAMETER:
			 if(event_flags.stm32parameter==0)
				 command_templog(resData,size);

			 /* parameter_valid lives at bytes 14-17 */
			 if (size >= 18)
			 {
				 temp.word=0;
				 temp.c[0]=resData[14];
				 temp.c[1]=resData[15];
				 temp.c[2]=resData[16];
				 temp.c[3]=resData[17];
				 parameter_valid=temp.word;
			 }
			 /* hiRezData_SampleFrequency lives at bytes 110-113 */
			 if (size >= 114)
			 {
				 temp.word=0;
				 temp.c[0]=resData[110];
				 temp.c[1]=resData[111];
				 temp.c[2]=resData[112];
				 temp.c[3]=resData[113];
				 hiRezData_SampleFrequency=temp.word;
			 }
			 printf("parameter bit=%d hirez=%d \n",parameter_valid,hiRezData_SampleFrequency);
			 break;
		 default:
			 break;
		 }
	 }
	 return;

}

/**
 * @brief Decode a motor status string from the STM32 into a numeric code.
 *
 * Extracted from the two identical inline blocks that previously existed in
 * the CMD_MOTOR_FULL receive path (run_test_log==1 and run_test_log==0 branches).
 *
 * @param data  NUL-terminated string received from the STM32.
 * @return      1 = optical sensor stopped motor,
 *              2 = target reached (success),
 *              3 = stallguard hit,
 *              4 = both stallguard + optical / NO STEPCOUNT,
 *              0 = unrecognised string.
 */
static uint8_t parse_motor_status_string(const char *data)
{
    if (strstr(data, "optical sensor detected motor"))                                           return 1;
    if (strstr(data, "motor target reached"))                                                   return 2;
    if (strstr(data, "motor stallguard hit"))                                                   return 3;
    if (strstr(data, "both stallguard and optical sensor triggered") || strstr(data, "NO STEPCOUNT")) return 4;
    return 0;
}

/**
 * @brief Recover the real "Core" hardware-revision number from the CMD_GET_VERSION
 *        response byte (resData[14]).
 *
 * The STM32 side packs its GPIO strap-pin bits together as decimal digits (bit
 * value 1,1 becomes the digit string "11") instead of combining them as actual
 * binary (bit value 1,1 -> 0b11 -> 3), so what arrives here as the number 11 is
 * really meant to be read back as binary "11", i.e. 3. This walks the decimal
 * digits of raw least-significant-first and folds each one in as a bit.
 *
 * Only ever seeing digits 0/1 is expected (strap bits can only be 0 or 1); if a
 * digit >1 ever shows up the byte isn't this digit-packed pattern, so the raw
 * value is returned unchanged rather than silently mangling a genuine number.
 *
 * @param raw  The raw resData[14] byte as received over UART.
 * @return     The real revision number (e.g. 11 -> 3), or raw unchanged if it
 *             doesn't look like a 0/1 digit-packed value.
 */
static uint8_t stm32_hw_rev_from_digit_bits(uint8_t raw)
{
    uint8_t digits[8];
    uint8_t count = 0;
    uint8_t value = raw;

    if (value == 0) return 0;

    while (value > 0 && count < sizeof(digits))
    {
        uint8_t digit = value % 10;
        if (digit > 1) return raw;   /* not a 0/1-only digit pattern -- leave as-is */
        digits[count++] = digit;
        value /= 10;
    }

    uint8_t result = 0;
    for (int8_t i = (int8_t)count - 1; i >= 0; i--)
    {
        result = (result << 1) | digits[i];
    }
    return result;
}

/**
 * @brief Compose a complete STM32 packet (header + payload + CRC).
 *
 * Builds the packet, calculates CRC32, logs the packet if enabled,
 * and sends it via UART.
 *
 * @param header Pointer to STM32 command header
 * @param payload Pointer to command payload
 * @param payload_size Length of payload
 */
void compose_packet(stm32hdr_t *header, uint8_t *payload, size_t payload_size)
{
	uint8_t i=0;
	char tx_packet[140]={0};
     /*
      * Put the header and payload together to make the packet.
      *
      * Use the pre-allocated static buffer for normal-sized packets to avoid
      * per-call heap fragmentation on the hot UART TX path.  Large OTA data
      * packets (payload > 256 bytes) are the only case that falls back to heap.
      */
     size_t   packet_size  = sizeof(stm32hdr_t) + payload_size + CRC32CHECKSUMSIZE;
     uint8_t *packet       = NULL;
     uint8_t *heap_packet  = NULL;

     if (packet_size <= TX_PACKET_STATIC_MAX) {
         packet = s_tx_packet;
     } else {
         heap_packet = malloc(packet_size);
         if (heap_packet == NULL) {
             printf("[UART] ERROR: compose_packet: malloc(%u) failed\n", (unsigned)packet_size);
             return;
         }
         packet = heap_packet;
     }

     memcpy(packet, header, sizeof(stm32hdr_t));
     CurrentCommand = packet[1];
//     printf("packet %d %d %d \n",packet_size,packet[0],packet[1]);

     if (payload_size > 0 && payload != NULL) {
          memcpy(&packet[sizeof(stm32hdr_t)], payload, payload_size);
     }

     // Calculate the 4-byte checksum and add it to the end:
     uint32_t checksum = crc32(packet, packet_size - CRC32CHECKSUMSIZE);
     uint32_t tx_crc = checksum;
//     uint32_t checksum1 = ~(esp_rom_crc32_le(0xffffffff,packet, packet_size - 4));
//     printf("The checksum is 0x%x 0x%x\n", checksum,checksum1);
     memcpy(&packet[sizeof(stm32hdr_t) + payload_size], ((char *) &checksum), sizeof(uint32_t));

     // Verify the packet using the checksum added to the end:
     checksum = crc32(packet, packet_size);

     if (packet[1] != CMD_Application_Code_data)
     {
         convto32 tx_sw;
         tx_sw.c[0] = packet[2]; tx_sw.c[1] = packet[3];
         tx_sw.c[2] = packet[4]; tx_sw.c[3] = packet[5];
         uint8_t tx_ack  = (tx_sw.word >> 30) & 3;
         uint8_t tx_pr   = (tx_sw.word >> 29) & 1;
         uint8_t tx_pend = (tx_sw.word >> 28) & 1;
         uint8_t tx_nak  = (tx_sw.word >> 25) & 7;
         uint8_t tx_rtc  = (tx_sw.word >> 24) & 1;
         uint8_t tx_sd   = (tx_sw.word >> 20) & 0xf;
         uint8_t tx_cart = (tx_sw.word >> 2)  & 3;
         printf("TX: Flag %02X, Cmd %02X, Ack %d%d, post %d, pend %d, Nak %d%d%d, RTC %d, Pl %d%d%d%d, cart %d%d, crc=%08X",
                 packet[0], packet[1],
                 BITS2(tx_ack), tx_pr, tx_pend, BITS3(tx_nak), tx_rtc,
                 BITS4(tx_sd), BITS2(tx_cart),
                 tx_crc);
         if (payload_size > 0)
         {
             printf(", payload(%u):", (unsigned)payload_size);
             for (size_t _i = 0; _i < payload_size; _i++)
                 printf(" %02X", packet[sizeof(stm32hdr_t) + _i]);
         }
         if (packet[1] == CMD_GET_OPTICAL_VALUE && payload_size >= 2)
         {
             uint16_t set_adc = (packet[sizeof(stm32hdr_t)] | (packet[sizeof(stm32hdr_t) + 1] << 8)) & 0x0FFF;
             printf(", Set_adc %u", set_adc);
         }
         printf("\n");
     }
//     printf("The verified checksum is 0x%0x\n", checksum);

//     if
//     if(packet[1]<=200)
//     {
//     for(i=0;i<packet_size;i++)
//    	 printf("%x ",packet[i]);
//     printf("\n");
//     }
     if((run_test_log  || run_test_log==0) && packet[1]!=CMD_Application_Code_data )
     {
         bool condition = (packet[1] == 20);
         bool do_log = true;
//         char *ptr = tx_packet;
         int len = 0;
         // If special condition is met, log only once
         if (condition)
         {
             if (onetime_send == 0)
             {
            	 onetime_send = 1;
             }
             else
             {
                 do_log = false;  // Skip logging
             }
         }
         else
         {
        	 onetime_send = 0;
         }

         if (do_log)
         {
             // Write "TX:" prefix

//             len = 0;

             // Convert packet data to hex
//             for (i = 0; i < packet_size; i++)
//             {
//                 sprintf(&ptr[len], "%02x", packet[i]);
//                 len += 2;
//             }
//             ptr[len] = '\0';
             if(run_test_log)
             {
            	 log_data_full(123,packet,packet_size);
             }
             else if(run_test_log==0)
             {
            	 if(packet[1]==50)
            	 {
            			if( event_flags.stm32parameter==0)
            				command_templog(packet,packet_size);
            	 }
            	 else
            	 {
            		 command_templog(packet,packet_size);
            	 }
             }
//             memset(tx_packet, 0, sizeof(tx_packet));
         }
     }
     uart_write_bytes(UART_NUM_1, packet, packet_size);

     /* Only free when we actually used the heap (large OTA packets). */
     if (heap_packet != NULL) {
         free(heap_packet);
         heap_packet = NULL;
     }

//     write_to_file(filename_prefix, packet, packet_size);
}

/**
 * @brief Send a command packet to STM32 and setup retry on timeout.
 *
 * Stores last command in retry buffer for retransmission.
 *
 * @param header Pointer to STM32 command header
 * @param payload Pointer to command payload
 * @param size Payload length
 */
void send_command(stm32hdr_t *header,uint8_t *payload,size_t size)
{
	header->timestamp=esp_timer_get_time()/1000;
    compose_packet(header, payload, size);
    if(header->cmd<=100 || header->cmd ==CMD_Application_Code_verify)
    {
    	memcpy(&retry_header,header,sizeof(stm32hdr_t));
    	memcpy(retry_payload,payload,size);
    	retry_size=size;
    	if(header->cmd!=CMD_CANCEL_WAIT_FOR_CARTRIDGE && header->cmd!=CMD_SET_TIME)
    	{
    		event_flags.commmand_timeouton=1;
    		event_flags.command_timeoutvalue=All_commands;
    	}
    	retrycount=0;
    }

}

/**
 * @brief Retry last command on timeout.
 *
 * Re-sends previously stored command using updated sequence number.
 */
void retry_commad()
{
	printf("retry_command\n");
	retry_header.timestamp=esp_timer_get_time()/1000;
	retry_header.sequencenumber=current_sequence+1;
	compose_packet(&retry_header, retry_payload, retry_size);
	if(retry_header.cmd<=100 || retry_header.cmd ==CMD_Application_Code_verify)
	{
		if(retry_header.cmd!=CMD_CANCEL_WAIT_FOR_CARTRIDGE && retry_header.cmd!=CMD_SET_TIME)
		{
			event_flags.commmand_timeouton=1;
			event_flags.command_timeoutvalue=All_commands;
		}
	}

}

/**
 * @brief UART event task for STM32 communication.
 *
 * Reads UART events, handles RX data, overflow errors,
 * and forwards received packets for parsing.
 *
 * @param pvParameters FreeRTOS task parameter (unused)
 */
static void uart_event_task(void *pvParameters)
{
	uart_event_t event;
	uint8_t* dtmp = (uint8_t*) malloc(RX_BUF_SIZE);
	static bool high_res_data=0;
//	uint8_t dtmp[RX_BUF_SIZE]={0};
	if (dtmp == NULL)
	{
		printf("[UART] uart_event_task: malloc(%d) failed, task exiting\n", RX_BUF_SIZE);
		vTaskDelete(NULL);
		return;
	}
	for(;;)
	{
		//Waiting for UART event.
		if(xQueueReceive(uart_rx_queue, (void * )&event, (TickType_t)portMAX_DELAY))
		{
			bzero(dtmp, RX_BUF_SIZE);
			ESP_LOGD(TAG, "uart[%d] event:", UART_NUM_1);
			switch(event.type)
			{
			//Event of UART receving data
			case UART_DATA:
				ESP_LOGD(TAG, "[UART DATA]: %d", event.size);
				uart_read_bytes(UART_NUM_1, dtmp, event.size, portMAX_DELAY);
//				printf("\n %x %d %d\n ",dtmp[0],event.size,d_count);
				count=0;
				if(event.size>=120 || high_res_data==1)
				{
					high_res_data=1;
					/* Guard against rx_buffer overflow before copying */
					if (d_count + event.size > RX_BUF_SIZE)
					{
						printf("[UART] rx_buffer overflow (d_count=%d size=%d) — dropping frame\n",
							   d_count, event.size);
						d_count = 0;
						high_res_data = 0;
						uart_flush_input(UART_NUM_1);
						xQueueReset(uart_rx_queue);
						break;
					}
					memcpy(&rx_buffer[d_count],dtmp,event.size);
					d_count += event.size;
					if(event.size<120)
					{
//						parse_command_response_data(rx_buffer,d_count);

						if(Bypass_mode)
							uart_write_bytes(UART_NUM_0, rx_buffer, d_count);
						else
							parse_command_response_data(rx_buffer,d_count);
						d_count=0;
						high_res_data=0;
					}
				}
				else if(dtmp[0]==0x55 && event.size >=4)
				{
					for(int j=0;j<event.size;j++)
					{
						rx_buffer[count++] = dtmp[j];
//						printf("%x ",dtmp[j]);
					}
//					printf("\n");
					if(store_highspeed_data==0)
					{
//
						if(Bypass_mode)
							uart_write_bytes(UART_NUM_0, rx_buffer, count);
						else
							parse_command_response_data(rx_buffer,count);
					}
					else
					{
//						memcpy(Queuedata,rx_buffer,count);
//						Queuedata_len=count;
					}
				}
				break;
			case UART_FIFO_OVF:
				ESP_LOGD(TAG, "hw fifo overflow");
				uart_flush_input(UART_NUM_1);
				xQueueReset(uart_rx_queue);
				break;
			case UART_BUFFER_FULL:
				ESP_LOGD(TAG, "ring buffer full");
				uart_flush_input(UART_NUM_1);
				xQueueReset(uart_rx_queue);
				break;
			case UART_BREAK:
				ESP_LOGD(TAG, "uart rx break");
				uart_flush_input(UART_NUM_1);
				xQueueReset(uart_rx_queue);
				break;
			case UART_PARITY_ERR:
				ESP_LOGD(TAG, "uart parity error");
				break;
			case UART_FRAME_ERR:
				ESP_LOGD(TAG, "uart frame error");
				break;
			default:
				ESP_LOGD(TAG, "uart event type: %d", event.type);
				break;
			}
		}
	}
	free(dtmp);
	dtmp = NULL;
	vTaskDelete(NULL);
}

/**
 * @brief This will reset the STM32 MCU.
 *
 * @return None
 */
void stm32_reset(void)
{
	gpio_set_level(STM32_RESET_PIN,GPIO_STATE_LOW);
	vTaskDelay(pdMS_TO_TICKS(DELAY_1_SECOND));
	gpio_set_level(STM32_RESET_PIN,GPIO_STATE_HIGH);
}
void stm32_off(void){
	gpio_set_level(STM32_RESET_PIN,GPIO_STATE_LOW);
}
/**
 * @brief This will initialise the UART
 */
void stm32_comm_init(void)
{
	const uart_config_t uart_config =
	{
			.baud_rate = 115200,
			.data_bits = UART_DATA_8_BITS,
			.parity = UART_PARITY_DISABLE,
			.stop_bits = UART_STOP_BITS_1,
			.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
			.source_clk = UART_SCLK_DEFAULT,
	};

	uart_driver_install(UART_NUM_1, RX_BUF_SIZE , 2048*2 , 20, &uart_rx_queue, 0);
	uart_param_config(UART_NUM_1, &uart_config);
	uart_set_pin(UART_NUM_1, STM32_TX_PIN, STM32_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

	xTaskCreate(uart_event_task, "uart_event_task", STM32_UART_TASK_STACK_SIZE, NULL, STM32_UART_TASK_PRIORITY, NULL);
}

/**
 * @brief Discards any bytes already sitting in the UART1 RX path (hardware
 *        FIFO / driver ring buffer / event queue) before sending a command
 *        whose response must not be confused with anything left over from
 *        before this call. Needed because stm32_comm_init() itself does not
 *        flush on startup -- the STM32 runs independently of the ESP32 and
 *        does not reset when it does, so a response (or retry) left in
 *        flight from whatever the STM32 was doing just before an ESP32
 *        reset/reboot can still arrive right as the new firmware session
 *        starts listening, and would otherwise be indistinguishable from a
 *        genuine reply to the very first command the new session sends.
 */
void stm32_uart_flush_rx(void)
{
	uart_flush_input(UART_NUM_1);
	if (uart_rx_queue != NULL)
		xQueueReset(uart_rx_queue);

}
/**
 * @brief This will set the time using serial command.
 *
 * @return None
 */
int stm32_set_time(int argc, char **argv)
{
	uint8_t payload[9]={0};
//	gpio_set_level(OPT_BRD_PWR_EN, 1);
//	vTaskDelay(100/portTICK_PERIOD_MS);
	int nerrors = arg_parse(argc, argv, (void **) &cmd_args);
	if (nerrors != 0)
	{
		arg_print_errors(stderr, cmd_args.end, argv[0]);
		return ESP_FAIL;
	}
	printf("date(day-month-date-year-hour-min-sec-am/pm) = %s\n",cmd_args.timedate->sval[0]);
	sscanf(cmd_args.timedate->sval[0],"%d-%d-%d-%d-%d-%d-%d-%d",&payload[0],&payload[1],&payload[2],&payload[3],&payload[4],&payload[5],&payload[6],&payload[7]);
	stm32hdr_t header_f = {
			FLAG_BYTE,
			CMD_SET_TIME, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,             // 'sequencenumber' field
			0                //  no payload
	};
	header_f.flag=0x55;
	header_f.cmd = CMD_SET_TIME;
	header_f.sequencenumber=current_sequence+1;
	header_f.length=8;

	send_command(&header_f, payload, 8);   /* payload decays to uint8_t*, not &payload */
	vTaskDelay(200/portTICK_PERIOD_MS);
	stm32_get_time();
	vTaskDelay(200/portTICK_PERIOD_MS);
	Set_time_command=1;
	return ESP_OK;
}
/**
 * @brief This will get the time from STM32.
 *
 * @return None
 */
void stm32_get_time()
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_GET_TIME, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
	header.length=0;
	send_command(&header, payload,0);
	return;
}

/**
 * @brief Dummy command to clear to log the data
 */
void dummy_command(void)
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			244, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence;
	header.length=1;
	payload[0]=1;
	send_command(&header, payload,1);
	return;
}
/**
 * @brief This will  get cartridge status from STM32
 *
 * @return None
 */
void cartridge_present(void)
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_CARTRIDGE_PRESENT, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
	header.length=1;
	payload[0]=1;
	send_command(&header, payload,1);
	return;
}
/**
 * @brief Send motor_home command
 *
 * @return None
 */
void home_motor(void)
{
	uint8_t payload[16]={0x00,0x02,0x0f,0x0c,0x0c,0x06,0x07,0x00,0x00,0x02,0xd0,0x07,0xA0,0x86,0x09,0x00};
	stm32hdr_t header = {
				FLAG_BYTE,
				CMD_MOTOR_FULL, 				// Command type
				0,                // Commands sent from ESP32 set the 'status' field to zero
				0,				  // time sequence form stm32
				0,             // 'sequencenumber' field
				0,                //  no payload
		};
		header.sequencenumber=current_sequence+1;
		header.length=16;
		send_command(&header, payload,16);
	return;
}

/**
 * @brief To send the motor command and calculate the timeout based on the description
 */
void motor_full(uint8_t * payload)
{
//	uint8_t payload[16]={0x00,0x01,0x0f,0x08,0x0d,0x06,0x17,0x00,0x00,0x07,0xd0,0x07,0xA0,0x86,0x01,0x00};
//	uint8_t payload[16]={0};
	uint32_t step=0,speed=0;
	uint8_t seconds=0;
	step=payload[15]<<24|payload[14]<<16|payload[13]<<8|payload[12];
	speed=payload[11]<<8|payload[10];
	seconds = (409 *(step/speed)/100000) + 5;
	if(step==0 && payload[0]!=0)
	{
		motor_command_timeout=15;
	}
	else
		motor_command_timeout=seconds;
	printf("motor_timeout = %d\n",motor_command_timeout);
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_MOTOR_FULL, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
//	header.sequencenumber=0;
	header.length=16;
	send_command(&header,payload,16);
	return;
}

/**
 * @brief send command to set the led off
 */
void set_led(void)
{
	uint8_t payload[2]={0xf0,0x00};
	stm32hdr_t header = {
			FLAG_BYTE,
			17, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
	header.length=2;
	send_command(&header, payload,2);
	return;
}
/*
 * @brief get stm32 set parameter
 *
 * @return None
 */
void stm32_get_parameter(void)
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_GET_PARAMETER, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
	header.length=0;
	send_command(&header, payload,0);
	return;
}
/*
 * @brief get stm32 set parameter
 *
 * @return None
 */
void stm32_set_parameter(void)
{
	uint8_t payload[104]={0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x20,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x02,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x70,0x17,0x00,0x00,0x00,0x00,0x00,0x00,0x64,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x06,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFA,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x32,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFA,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x64,0x00,0x00,0x00,0x00,0x00,0x00,0x01};
			stm32hdr_t header = {
			FLAG_BYTE,
			CMD_SET_PARAMETER, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
	header.length=104;
	send_command(&header, payload,104);
	return;
}
/**
 * @brief get stm32 version
 *
 * @return None
 */
void stm32_getversion(void)
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_GET_VERSION, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
	header.length=0;
	send_command(&header, payload,0);
	return;
}
/**
 * @brief get temperature from stm32
 *
 * @return None
 */
void stm32_getTemperature(void)
{
	uint8_t payload[2]={0};
	stm32hdr_t header = {
			FLAG_BYTE,
			CMD_GET_TEMPERATURE, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	header.sequencenumber=current_sequence+1;
	header.length=0;
	send_command(&header, payload,0);
	return;
}
/**
 * @brief get local time(esp32) to update time
 *
 * @return None
 */
void get_time_esp32()
{

	struct timeval tv;
	struct tm now={0};
	int64_t secs=0;
	gettimeofday(&tv,NULL);
	secs=tv.tv_sec;
	gmtime_r(&secs, &now);
	hr=now.tm_hour;
	mn=now.tm_min;
	strcpy(wkday,weekday[now.tm_wday]);
	if(event_flags.timerstart==0)
	{
		updatetimeon_Display();
	}
		return;
//	printf("hr = %d mn = %d  %s\n",hr,mn,wkday);
}

/**
 * @brief To set date and time using the command line argument on console
 */
void register_uart_command(void)
{
	cmd_args.timedate = arg_str1(NULL, NULL, "<data>", "Data to be send");
	cmd_args.end = arg_end(2);

	const esp_console_cmd_t cmd =
	{
			.command = "set_time",
			.help = "This will send a command to the STM32 UART\n"
					"Examples:\n"
					"set_time \"Weekday-month-dayofmonth-year-hour-minute-second-00\" \n"
					"default set time in 24 hour format \n"
					"set_time \"05-05-10-24-14-22-00-00\" \n"
					"\n",
					.hint = NULL,
					.func = &stm32_set_time,
					.argtable = &cmd_args
	};
	ESP_ERROR_CHECK( esp_console_cmd_register(&cmd) );

}
