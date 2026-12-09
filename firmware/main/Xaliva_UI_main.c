
/**
 * @file    Xaliva_UI_main.c
 * @brief   Main UI state machine and control variables for XALIVA
 *
 * @author  root
 * @date    04-Mar-2024
 */

#include "Xaliva_UI_main.h"
#include "BLE/ble_time_sync.h"
#include "BLE/ble_ota.h"
#include "T0T10Detect/t0_t10_detect.h"
#include <math.h>

/*==============================================================================
 * DEFINES
 *============================================================================*/
#define PROMPT_STR                     "XALIVA"
#define ESP_INTR_FLAG_DEFAULT          0
#define CLI_TASK_STACK_SIZE            12288
#define FIRST_OPTICAL_VALUE			   4196
#define MAX_OPTICAL_VALUE			   6596  /* 4096 (DAC=0, LED-on flag) + 2500 max DAC */
/*==============================================================================
 * GLOBAL FLAGS & STATE VARIABLES
 *============================================================================*/
volatile bool Set_time_command        = false;
volatile bool Count_clear             = false;

bool Command_timeout                  = false;
bool run_test_log                     = false;
bool store_highspeed_data             = false;
bool store_single_data                = false;
bool store_hirez_only                 = false;
bool single_data_active               = false;
bool waiting_for_cartridge            = false;
bool cartridge_release_after_test     = false;

volatile bool idlestate               = false;
volatile bool update_battery          = false;

static bool poweroff_screen           = false;

bool save_payload = false;
/*==============================================================================
 * TEST SEQUENCE STATE VARIABLES (moved from static function-locals)
 * These must be reset by reset_test_state() when a test is aborted.
 *============================================================================*/
/* motor_calibration */
static uint8_t  mc_step    = 0;
static uint8_t  mc_pending = 0;

/* wait_for_cartridge */
static bool     wfc_cancel_select = false;
static bool     wfc_execute_once  = false;

/* cartridge_locking */
static bool     cl_lock_start = false;
static bool     cl_state      = false;
static uint8_t  cl_fatal_error = 0;

/* cartridge_misalign */
static bool     cm_state   = false;
static uint8_t  cm_step    = 0;
static uint8_t  cm_pending = 0;

/* Sample_mixing_1 */
static uint8_t  sm1_step    = 0;
static uint8_t  sm1_pending = 0;

/* optical_characterize */
static uint16_t oc_default_optical  = 4096;
static bool     oc_pending          = false;
/* Set once the very first CMD_GET_OPTICAL_VALUE round-trip of a sweep has
 * completed (payload 4096 = DAC 0 with the "keep LED on" flag bit set -
 * see optical_characterize()). Used to capture optical_value_ledoff from
 * that first reading specifically, instead of from wherever the sweep
 * happens to be later on. */
static bool     oc_first_reading_done = false;

/* sample_mixing_2 */
static uint8_t  sm2_step    = 0;
static uint8_t  sm2_pending = 0;

/* Sample_loading */
static uint8_t  sl_step    = 0;
static uint8_t  sl_pending = 0;
static uint16_t sl_hi_rez  = 0;

/* cartridge_release_state */
static uint8_t  cr_step    = 0;
static uint8_t  cr_pending = 0;

/* Final_result */
static uint8_t  fr_wait_ok     = 0;
static float    fr_absorption  = 0.0f;
static char     fr_result[20]  = {0};
static bool     fr_state       = false;
static bool     fr_shutdown_ok = false;
static bool     fr_home_ok     = false;
static bool     fr_shutdown_screen = false;

/*==============================================================================
 * STATE MACHINE OBJECTS
 *============================================================================*/
struct StateMachine *machine           = NULL;

struct State *statemainscreen          = NULL;
struct State *stateRuntest             = NULL;
struct State *stateSetting             = NULL;
struct State *stateFilevault           = NULL;
struct State *stateidle                = NULL;
struct State *statecartridge           = NULL;

/*==============================================================================
 * TIMING & COUNTERS
 *============================================================================*/
uint16_t current_sequence              = 0;
uint16_t cartridge_timeout              = 0;
uint16_t test_time                     = 900;
uint16_t total_time                    = 0;
uint16_t completed_time                = 0;

uint32_t press_time                    = 0;
uint32_t press_time_filevault          = 0;

/*==============================================================================
 * DEVICE & SYSTEM DATA
 *============================================================================*/
float device_temp                      = 25.0f;
uint8_t stm32_temp                     = 0;

uint32_t deviceid_data                 = 0;
char device_srno[20]                   = {0};

stm32state_t last_status;

/*==============================================================================
 * OPTICAL & TEST PARAMETERS
 *============================================================================*/
uint16_t optical_value_t0              = 0;
uint16_t optical_value_t10             = 0;
uint16_t optical_value_ledoff          = 0;
uint16_t optical_max_value             = 0;
uint16_t optical_delay                 = 0;
uint16_t optical_smpack                = 0;

float cutoff_value                     = 0.0f;
uint8_t final_method                   = 0;
uint8_t final_delay					   = 0;
uint8_t motor_full_err                 = 0;

/*==============================================================================
 * CARTRIDGE & MOTOR CONTROL
 *============================================================================*/
static uint8_t  motor_home[6][16]       = {0};
static uint16_t m_delay[6]              = {0};
static uint16_t m_smpack[6]             = {0};

static uint8_t  cart_wait_payload       = 0;
static uint16_t cart_wait_delay         = 0;
static uint16_t cart_wait_timeout       = 0;

static uint8_t  cart_lock_payload[16]   = {0};
static uint16_t cart_lock_delay         = 0;
static uint16_t cart_lock_smpack        = 0;

static uint8_t  cart_p_payload          = 0;
static uint16_t cart_p_delay            = 0;
static uint16_t cart_p_smcheck          = 0;

static uint8_t  car_mis_payload[2][16]  = {0};
static uint16_t car_mis_delay[2]        = {0};
static uint16_t car_mis_smcheck[2]      = {0};

bool cartridge_locking_done             = false;

/*==============================================================================
 * SAMPLE MIXING & DATA PACKETS
 *============================================================================*/
static uint8_t  samplemix_1[50][16]     = {0};
static uint8_t  samplemix_2[50][16]     = {0};

static uint16_t mix_1_delay[50]         = {0};
static uint16_t mix_1_smpack[50]        = {0};

static uint16_t mix_2_delay[50]         = {0};
static uint16_t mix_2_smpack[50]        = {0};

static uint8_t  sample_mix_1_count      = 0;
static uint8_t  sample_mix_2_count      = 0;

static uint8_t  paylod_packet[16]       = {0};
static uint16_t sample_delay            = 0;
static uint16_t sample_1_smpack         = 0;

/*==============================================================================
 * CARTRIDGE RELEASE SEQUENCE
 *============================================================================*/
static uint8_t  cart_release[12][16]    = {0};
static uint16_t cart_release_delay[12]  = {0};
static uint16_t cart_release_smpack[12] = {0};
static uint8_t  cart_release_count      = 0;

/*==============================================================================
 * COMMUNICATION & UART
 *============================================================================*/
static TaskHandle_t xConsoleTaskHandle  = NULL;
static QueueHandle_t uart_rx0_queue     = NULL;

const char *TAG                         = "UART_SWITCH_MODE";

bool first_data                         = false;
bool last_data                          = false;
volatile uint8_t retrycount             = 0;

/*==============================================================================
 * EVENTS & LOGGING
 *============================================================================*/
common_event_flags event_flags          = {0};

static uint8_t Result_detected          = 0;

extern bool log_last_cartridge;
extern logging_status log_bootupstatus;
extern uint16_t pass_mode_enable;

/*==============================================================================
 * STATIC FUNCTION PROTOTYPES
 *============================================================================*/
static void Power_On_Check(void);

/*
 * @brief Set ESP STM GPIO in OUTPUT Mode
 * @return None
 */
void ESP_STM_GPIO_OUTPUT()
{
	gpio_config_t io_conf;
	io_conf.intr_type = GPIO_INTR_DISABLE;          // disable interrupt
	io_conf.mode = GPIO_MODE_OUTPUT;                // set as output mode
	io_conf.pin_bit_mask = 1 << ESP_STM_GPIO;     // bit mask of the pins that you want to set
	io_conf.pull_down_en = 0;                       // disable pull-down mode
	io_conf.pull_up_en = 0;                         // disable pull-up mode
	gpio_config(&io_conf);        // configure GPIO with the given settings

	esp_rom_gpio_pad_select_gpio(ESP_STM_GPIO);

//	gpio_reset_pin(ESP_STM_GPIO);
	gpio_set_direction(ESP_STM_GPIO, GPIO_MODE_OUTPUT);
}

/*
 * @brief Set ESP STM GPIO in INPUT Mode
 * @return None
 */
void ESP_STM_GPIO_INPUT()
{
	gpio_reset_pin(ESP_STM_GPIO);
	gpio_config_t io_conf;
	io_conf.intr_type = GPIO_INTR_DISABLE;          // disable interrupt
	io_conf.mode = GPIO_MODE_INPUT;                // set as output mode
	io_conf.pin_bit_mask = 1 << ESP_STM_GPIO;     // bit mask of the pins that you want to set
	io_conf.pull_down_en = 0;                       // disable pull-down mode
	io_conf.pull_up_en = 0;                         // disable pull-up mode
	gpio_config(&io_conf);        // configure GPIO with the given settings
	gpio_set_direction(ESP_STM_GPIO, GPIO_MODE_INPUT);
//	gpio_set_pin(ESP_STM_GPIO);
}

/*
 *  @brief Reboot STM32 and boot in Application mode
 *  @return None
 */
void stm32_reboot()
{
	ESP_STM_GPIO_INPUT();
	gpio_set_level(ESP_STM_GPIO,0);
	gpio_set_level(OPT_BRD_PWR_EN, 0);
	vTaskDelay(1000/portTICK_PERIOD_MS);
	gpio_set_level(OPT_BRD_PWR_EN, 1);
	vTaskDelay(300/portTICK_PERIOD_MS);
	/* Wait up to 3 s (30 × 100 ms) for the STM32 to pull the GPIO low.
	 * Previously this was an infinite loop with no escape path; if the
	 * STM32 never responded the ESP32 would hang permanently.           */
	int reboot_timeout = 0;
	while (reboot_timeout < 30)
	{
		if (gpio_get_level(ESP_STM_GPIO) == 0)
		{
			break;
		}
		vTaskDelay(100 / portTICK_PERIOD_MS);
		reboot_timeout++;
	}
	if (reboot_timeout >= 30)
	{
		printf("stm32_reboot: timeout — STM32 GPIO did not go low\n");
		event_flags.Poweron_self_test = 1;
	}
	printf("rebooted..\n");
}

/*
 * @brief Checking the Command timeout or NAK response from the stm32
 * @return None
 */
void checkcommaderror()
{
	if (Event_data.ACK != 3 && !Command_timeout)
	{
		return;
	}

	printf("Command error: ACK=%d Timeout=%d\n",Event_data.ACK, Command_timeout);
	Command_timeout = false;
	event_flags.commmand_timeouton = 0;
	clean_struct();
	vTaskDelay(pdMS_TO_TICKS(1000));

	switch (retrycount)
	{
		case 0:
			retry_commad();
			break;

		case 1:
			stm32_reboot();
			retry_commad();
			break;
		case 2:
			if (retry_header.cmd == CMD_MOTOR_FULL)
			{
				nvs_set_motor_error(1);
			}

			reset_test_state();  /* clear stale per-test state before re-init */
			event_flags.Poweron_self_test = 1;
			event_flags.cartridge_screen_active = 0;

			if (event_flags.machine_currentstate >= 1)
			{
				runtime_error();
				run(machine);
			}
			else
			{
				selftest_fail();
			}

			transitionToState(machine, stateidle);
			event_flags.machine_currentstate = 0;
			break;

		default:
			break;
	}

	if (retrycount < 3)
		retrycount++;
}

/*
 * @brief This function is Motor Repair Algorithm
 *
 * @return 0 if success otherwise -1;
 */
int8_t motor_error(void)
{
//	00 00 0F 07 0D 01 07 00 00 0B C8 00 00 09 3D 00
//    uint8_t payload_1[] = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x0A,0xF4,0x01,0xE0,0x93,0x04,0x00};
//    uint8_t payload_2[] = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x02,0xF4,0x01,0xE0,0x93,0x04,0x00};
//    uint8_t payload_3[] = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x0B,0xC8,0x00,0x00,0x09,0x3D,0x00};
//    uint8_t payload_4[] = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x02,0xD0,0x07,0x00,0x00,0x0A,0x00};
//
//    uint8_t i = 0, j = 0;
//    uint8_t pending = 0;
//    uint8_t checking_nak = 0;
//    uint8_t nak_detected = 0;
//    while (1)
//    {
//        /* -------------------------------
//           FIRST PHASE
//        -------------------------------- */
//        if (checking_nak == 0)
//        {
//            if (i < 4 && pending == 0)
//            {
//                if (nak_detected == 0 && i<3)
//                {
//                    /* send command with optical enable */
//                	payload_1[1] = i;
//                	vTaskDelay(1000/portTICK_PERIOD_MS);
//                	clean_struct();
//                	motor_full(payload_1);
//                    i++;
//                    pending = 1;
//                }
//                else if(nak_detected && i<3)
//                {
//                    /* NAK is set then send command with optical disable */
//
//                	payload_2[1] = i;
//                	vTaskDelay(1000/portTICK_PERIOD_MS);
//                	clean_struct();
//                	motor_full(payload_2);
//                	i++;
//                	pending = 1;
////                    nak_detected = 0; // same as original behavior (retry once)
//                }
//                else if(i==3)
//                {
//                	payload_1[1] = 2;
//                    clean_struct();
//                    motor_full(payload_1);
//                    i++;
//                    pending = 1;
//                }
//            }
//
//            if (pending == 1)
//            {
//                if (Event_data.ACK == 1 && Event_data.pending == 0)
//                {
//                    event_flags.commmand_timeouton = 0;
//                    pending = 0;
//                    printf("ack..\n");
//                    if(nak_detected==0)
//                    {
//                		printf("clear..%d\n",i);
//                		checking_nak = 1;
//                    }
//                    if(nak_detected && i<=3)
//                    {
//                    	nak_detected=0;
//                    }
//                    else
//                    {
//                    	if(i==4)
//                    	{
//                    		printf("clear..%d\n",i);
//                    		checking_nak = 1;
//                    	}
//                    }
//                }
//                if (Event_data.ACK == 3)
//                {
//                	vTaskDelay(1000/portTICK_PERIOD_MS);
//                	clean_struct();
//                	event_flags.commmand_timeouton = 0;
//                    if(nak_detected==0 && i<=3)
//                    {
//                        i = i - 1;
//                    }
//                	nak_detected = 1;
//                    pending = 0;
//                    if(i==4)
//                    {
//                    	printf("return..1\n");
//                    	return -1;
//                    }
//                }
//            }
//        }
//
//        /* -------------------------------
//           SECOND PHASE
//        -------------------------------- */
//        else
//        {
//            if (j < 6 && pending == 0)
//            {
//                if (j % 2 == 0)
//                {
//                	vTaskDelay(1300/portTICK_PERIOD_MS);
//                    payload_3[1] = j / 2;
//                    clean_struct();
//                    printf("payload = %d\n",payload_3[1]);
//                    motor_full(payload_3);
//                }
//                else
//                {
//                	vTaskDelay(1200/portTICK_PERIOD_MS);
//                    payload_4[1] = j / 2;
//                    clean_struct();
//                    motor_full(payload_4);
//                }
//
//                j++;
//                pending = 1;
//            }
//
//            if (pending == 1)
//            {
//                if (Event_data.ACK == 1 && Event_data.pending == 0)
//                {
//                	vTaskDelay(500/portTICK_PERIOD_MS);
//                	clean_struct();
//                    event_flags.commmand_timeouton = 0;
//                    pending = 0;
//                    if (j == 6)
//                    {
//                    	printf("return..2\n");
//                    	return 0;
//                    }
//
//                }
//
//                if (Event_data.ACK == 3)
//                {
//                	vTaskDelay(500/portTICK_PERIOD_MS);
//                	printf("return..3\n");
//                	clean_struct();
//                    event_flags.commmand_timeouton = 0;
//                    pending = 0;
//                    return -1;
//                }
//            }
//        }
//    }
	/* -------------------------------
	 * Command Payloads
	 * ------------------------------- */
	static uint8_t payload_optical_on[]  = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x0A,0xF4,0x01,0xE0,0x93,0x04,0x00};
	static uint8_t payload_optical_off[] = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x02,0xF4,0x01,0xE0,0x93,0x04,0x00};
	static uint8_t payload_phase2_a[]    = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x0B,0xC8,0x00,0x00,0x09,0x3D,0x00};
	static uint8_t payload_phase2_b[]    = {0x00,0x00,0x0F,0x07,0x0D,0x01,0x07,0x00,0x00,0x02,0xD0,0x07,0x00,0x00,0x0A,0x00};

	/* -------------------------------
	 * State Variables
	 * ------------------------------- */
	uint8_t step_i           = 0;
	uint8_t step_j           = 0;
	uint8_t pending_cmd      = 0;
	uint8_t nak_detected     = 0;
	uint8_t phase2_active    = 0;

	while (1)
	{
		/* ==========================================================
		 * PHASE 1 : Optical Enable / Disable Validation
		 * ========================================================== */
		if (!phase2_active)
		{
			if (step_i < 4 && !pending_cmd)
			{
				vTaskDelay(pdMS_TO_TICKS(1000));
				clean_struct();

				if (step_i < 3)
				{
					if (!nak_detected)
					{
						payload_optical_on[1] = step_i;
						motor_full(payload_optical_on);
					}
					else
					{
						payload_optical_off[1] = step_i;
						motor_full(payload_optical_off);
					}
				}
				else
				{
					payload_optical_on[1] = 2;
					motor_full(payload_optical_on);
				}

				step_i++;
				pending_cmd = 1;
			}

			if (pending_cmd)
			{
				/* ACK RECEIVED */
				if (Event_data.ACK == 1 && Event_data.pending == 0)
				{
					event_flags.commmand_timeouton = 0;
					pending_cmd = 0;

					if (!nak_detected || step_i == 4)
					{
						phase2_active = 1;
					}
					else
					{
						nak_detected = 0;
					}
				}

				/* NAK RECEIVED */
				else if (Event_data.ACK == 3)
				{
					vTaskDelay(1200/portTICK_PERIOD_MS);
					clean_struct();
					event_flags.commmand_timeouton = 0;

					if (!nak_detected && step_i <= 3)
					{
						step_i--;
					}

					nak_detected = 1;
					pending_cmd = 0;

					if (step_i == 4)
					{
						return -1;
					}
				}
				else
				{
					/* Waiting for response — yield to avoid starving UART task */
					vTaskDelay(pdMS_TO_TICKS(10));
				}
			}
		}

		/* ==========================================================
		 * PHASE 2 : Motor Direction Validation
		 * ========================================================== */
		else
		{
			if (step_j < 6 && !pending_cmd)
			{
				clean_struct();

				if ((step_j % 2) == 0)
				{
					vTaskDelay(1500/portTICK_PERIOD_MS);
					payload_phase2_a[1] = step_j / 2;
					motor_full(payload_phase2_a);
				}
				else
				{
					vTaskDelay(1500/portTICK_PERIOD_MS);
					payload_phase2_b[1] = step_j / 2;
					motor_full(payload_phase2_b);
				}

				step_j++;
				pending_cmd = 1;
			}

			if (pending_cmd)
			{
				/* ACK RECEIVED */
				if (Event_data.ACK == 1 && Event_data.pending == 0)
				{
					vTaskDelay(500/portTICK_PERIOD_MS);
					clean_struct();
					event_flags.commmand_timeouton = 0;
					pending_cmd = 0;

					if (step_j == 6)
					{
						return 0;
					}
				}
				/* NAK RECEIVED */
				else if (Event_data.ACK == 3)
				{
					vTaskDelay(500/portTICK_PERIOD_MS);
					clean_struct();
					event_flags.commmand_timeouton = 0;
					return -1;
				}
				else
				{
					/* Waiting for response — yield to avoid starving UART task */
					vTaskDelay(pdMS_TO_TICKS(10));
				}
			}
		}
	}
}

/*
 * @brief Store payload in the variables for faster use
 * @return None
 */
void store_data(uint8_t seqno, uint8_t no, void *payload, uint16_t delay, uint16_t checkbyte)
{
    switch(seqno)
    {
        /* -----------------------------------------
           1. MOTOR CALIBRATION
        ----------------------------------------- */
        case 1:
            if (no >= 6) { printf("store_data: motor_home index %d out of range\n", no); break; }
            memcpy(motor_home[no], payload, 16);
            m_delay[no]   = delay;
            m_smpack[no]  = checkbyte;
            printf("%d %d\n", m_delay[no], m_smpack[no]);
            break;

        /* -----------------------------------------
           2. WAIT CARTRIDGE
        ----------------------------------------- */
        case 2:
            cart_wait_payload = *(uint8_t*)payload;
            cart_wait_delay   = delay;
            cart_wait_timeout = checkbyte;
            printf("%d %d %d\n", cart_wait_payload, cart_wait_delay, cart_wait_timeout);
            break;

        /* -----------------------------------------
           3. CARTRIDGE LOCK
        ----------------------------------------- */
        case 3:
            memcpy(cart_lock_payload, payload, 16);
            cart_lock_delay  = delay;
            cart_lock_smpack = checkbyte;
            printf("%d %d\n", cart_lock_delay, cart_lock_smpack);
            break;

        /* -----------------------------------------
           4. CARTRIDGE CHECK
        ----------------------------------------- */
        case 4:
            cart_p_payload = *(uint8_t*)payload;
            cart_p_delay   = delay;
            cart_p_smcheck = checkbyte;
            printf("%d %d %d\n", cart_p_payload, cart_p_delay, cart_p_smcheck);
            break;

        /* -----------------------------------------
           5. CARTRIDGE MISALIGN
        ----------------------------------------- */
        case 5:
            if (no >= 2) { printf("store_data: car_mis_payload index %d out of range\n", no); break; }
            memcpy(car_mis_payload[no], payload, 16);
            car_mis_delay[no]   = delay;
            car_mis_smcheck[no] = checkbyte;
            printf("%d %d\n", car_mis_delay[no], car_mis_smcheck[no]);
            break;

        /* -----------------------------------------
           6. MIXING 1
        ----------------------------------------- */
        case 6:
            if (no >= 50) { printf("store_data: samplemix_1 index %d out of range\n", no); break; }
            if(no == 0) sample_mix_1_count = 0;
            memcpy(samplemix_1[no], payload, 16);
            mix_1_delay[no]  = delay;
            mix_1_smpack[no] = checkbyte;
            sample_mix_1_count++;
            break;

        /* -----------------------------------------
           7. OPTICAL CHARACTER
        ----------------------------------------- */
        case 7:
            optical_max_value = *(uint16_t*)payload;
            optical_delay     = delay;
            optical_smpack    = checkbyte;
            printf("%d %d %d\n", optical_max_value, optical_delay, optical_smpack);
            break;

        /* -----------------------------------------
           8. MIXING 2
        ----------------------------------------- */
        case 8:
            if (no >= 50) { printf("store_data: samplemix_2 index %d out of range\n", no); break; }
            if(no == 0) sample_mix_2_count = 0;
            memcpy(samplemix_2[no], payload, 16);
            mix_2_delay[no]  = delay;
            mix_2_smpack[no] = checkbyte;
            sample_mix_2_count++;
            break;

        /* -----------------------------------------
           9. SAMPLE LOADING
        ----------------------------------------- */
        case 9:
            memcpy(paylod_packet, payload, 16);
            sample_delay     = delay;
            sample_1_smpack  = checkbyte;
            break;
        /* -----------------------------------------
           10. CARTRIDGE RELEASE
        ----------------------------------------- */
        case 10:
            if (no >= 12) { printf("store_data: cart_release index %d out of range\n", no); break; }
            if(no == 0) cart_release_count = 0;
            memcpy(cart_release[no], payload, 16);
            cart_release_delay[no]  = delay;
            cart_release_smpack[no] = checkbyte;
            cart_release_count++;
            break;

        /* -----------------------------------------
           DEFAULT
        ----------------------------------------- */
        default:
            printf("Invalid sequence number!\n");
            break;
    }
}

/*
 *  @brief Drawing the progress bar of the run test according time.
 *  @return None
 */
void runtest_progress()
{
	char temp[60] = {0};
	char filepath[40] ={0};

	static uint8_t lasttime = 0;
	uint8_t remain = 0;
	float remain_time = 0.0f;

	/* Calculate remaining time */
	remain_time = ((float)test_time - (float)completed_time) / 60.0f;
	remain = (test_time - completed_time) / 60;

	printf("completed = %d remain=%f %d\n",completed_time,remain_time,remain);

	/* Round up remaining minutes if needed */
	if (remain_time > (float)remain) {
		remain += 1;
	}

	/* Update display only if remaining time changed */
	if(remain!=lasttime)
	{
		Output_BatteryVoltage();
		get_time_esp32();
		if(remain==15)
		{
			lcdDrawFillRect(&dev, 0, 80, 320, 180, ST7789_COLOR_WHITE);
			displayStringBold(&dev, 90, 82, "Test in Progress", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
			displayPNG1(&dev,"/fatfs/progress-4.png", 320, 240, 32, 114);
			displayStringBold(&dev, 75, 140,"12 Minutes Remaining", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
			lasttime=remain;
			return;
		}
		else
		{

			snprintf(filepath, sizeof(filepath), "/fatfs/progress-%d.png",(15-remain +1));
			displayPNG1(&dev, filepath, 320, 240, 32, 114);
			lcdDrawFillRect(&dev, 0, 140, 320, 180, ST7789_COLOR_WHITE);
			if(remain<=1)
			{
				snprintf(temp, sizeof(temp), "Less than 1 Minute Remaining");
				displayStringBold(&dev, 34, 140, temp, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
			}
			else
			{
				snprintf(temp, sizeof(temp), "%d Minutes Remaining", remain);
				displayStringBold(&dev, 75, 140, temp, ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
			}
		}
	lasttime=remain;
	}
}

/*
 *  @brief Motor calibration by moving motorto home position
 *  @return stm32state_t
 */
stm32state_t motor_calibration(uint16_t testid)
{
	char temp[40]={0};


	/* Reset state when new run test is start*/
	if(run_test_log==0)
	{
		mc_step=0;
		mc_pending=0;
	}
    /* Initial entry into calibration  displya calibration screen*/
	if(mc_step==0 && last_status!=DATA_COLLECTION && last_status!=FINAL_RESULT && run_test_log==0)
	{
		uint8_t payload[3]={0};

		open_templog();
		Result_detected=0;

		payload[0]=testid & 0x00ff;
		payload[1]=(testid>>8) & 0xff;

		devicetemp_log(4, payload,2);
		close_templog();

		run_test_log=1;

		sprintf(temp,"Test ID #%05d",testid);
		lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
		displayStringBold(&dev,100,25,temp,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/calibrate.png",LCD_HEIGHT,  LCD_WIDTH,80,55);
		displayStringBold(&dev,80,145 ,"Device is Calibrating",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringRegular(&dev,105,165,"Please wait and",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringRegular(&dev,85,185,"Do Not Insert Cartridge",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

		sprintf(temp,"ID-%d",testid);
		fileopen_full_data(testid);
		t0_capture_init();   /* reset new T0/T10 detection state for this run */

		cartridge_release_after_test = 0;
	}
    /* Trigger motor movement sequence */
	if(mc_step<6 && mc_pending==0)
	{
		clean_struct();
		motor_full(motor_home[mc_step]);

		mc_step++;
		mc_pending=1;
		motor_full_err=0;
	}

    /* Wait for motor operation completion */
	if(mc_pending==1)
	{
		if(Event_data.ACK==1 && Event_data.pending ==0 && motor_full_err!=0)
		{
			printf("motor_err =%d\n",motor_full_err);
			event_flags.commmand_timeouton=0;
			if(motor_full_err == m_smpack[mc_step-1])
			{
				vTaskDelay((m_delay[mc_step-1])*1200/portTICK_PERIOD_MS);
				mc_pending=0;
				if(last_status==FINAL_RESULT && mc_step==6)
				{
					mc_step=0;
					cart_status=0;

					cartridge_present();
					waiting_for_cartridge=1;
					cartridge_timeout=0;

					return CARTRIDGE_PRESENT_CHECK;
				}
				if(mc_step==6)
				{
					mc_step=0;
					vTaskDelay(500/portTICK_PERIOD_MS);
					waiting_for_cartridge=0;
					return CARTRIDGE_WAIT;
				}
			}
			else
			{
				mc_step=0;
				cartridge_timeout=0;

				log_track(testid,"3");
				runtime_error();

				event_flags.Poweron_self_test=1;
				nvs_set_motor_error(1);

				return IDLE;
			}
			event_flags.commmand_timeouton=0;
		}
	}
	return MOTOR_CALIBRATION;
}

/**
 * @brief  Helper — shared "cancel cartridge wait" exit path.
 *
 * Extracted from the two former 'goto cancel_test' sites inside
 * wait_for_cartridge() to eliminate the goto without duplicating ~15 lines.
 */
static stm32state_t wfc_do_cancel(stm32hdr_t *header, uint8_t *payload)
{
	header->cmd            = CMD_CANCEL_WAIT_FOR_CARTRIDGE;
	header->sequencenumber = current_sequence + 1;
	header->length         = 0;

	send_command(header, payload, 0);
	vTaskDelay(500 / portTICK_PERIOD_MS);

	event_flags.commmand_timeouton = 0;

	lcdDrawFillRect(&dev, 0, 45, 320, 240, ST7789_COLOR_WHITE);
	displayStringBold(&dev, 100, 100, "Canceling Test",  ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	displayStringRegular(&dev, 120, 140, "Please Wait...", ST7789_COLOR_GRAY,  ST7789_COLOR_WHITE);

	button_flags.cap_int = 0;
	Result_detected      = 4;
	wfc_execute_once     = 0;
	wfc_cancel_select    = 0;
	cartridge_timeout    = 0;

	vTaskDelay(1500 / portTICK_PERIOD_MS);
	return FINAL_RESULT;
}

/*
 *  @brief Function is  waiting for the cartridge  to be inserted
 *  @return stm32state_t
 */
stm32state_t wait_for_cartridge(uint16_t testid)
{

	uint8_t payload[2]={0};
	char temp[40]={0};

	stm32hdr_t header = {
			FLAG_BYTE,
			0, 		// Command type
			0,        // Commands sent from ESP32 set the 'status' field to zero
			0,		// time sequence form stm32
			0,        // 'sequencenumber' field
			0,        //  no payload
	};

	/* -------------------------------------------------
	 * Initial entry
	 * ------------------------------------------------- */
	if(wfc_execute_once==0)
	{
		sprintf(temp,"Test ID #%05d",testid);

		lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/insert.png",LCD_HEIGHT,  LCD_WIDTH,100,55);
		displayStringBold(&dev,80,160 , "Insert Cartridge Now",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);

		header.cmd=CMD_WAIT_FOR_CARTRIDGE_WITHOUT_LOCK;
		header.sequencenumber=current_sequence+1;
		header.length=1;

		payload[0]=cart_wait_payload;
		send_command(&header,payload,1);

		wfc_execute_once=1;
		waiting_for_cartridge=1;
		cartridge_timeout=0;
		wfc_cancel_select=0;
		last_status = CARTRIDGE_WAIT;
	}

    /* -------------------------------------------------
     * Cartridge detected
     * ------------------------------------------------- */
	if(Event_data.ACK==1 && Event_data.cartridge==1 && Event_data.Status_data==2)
	{
		event_flags.commmand_timeouton=0;
		printf("cartrdige_detected....\n");

		if(cart_wait_delay>=1)
		{
			vTaskDelay(cart_wait_delay*1000/portTICK_PERIOD_MS);
		}
		clean_struct();
		OpticalValue=0;

		wfc_execute_once=0;
		waiting_for_cartridge=0;
		last_status = CARTRIDGE_WAIT;

		return CARTRIDGE_LOCK;
	}
	/* -------------------------------------------------
	 * Timeout handling
	 * ------------------------------------------------- */
	if(cartridge_timeout>=cart_wait_timeout)
	{
		return wfc_do_cancel(&header, payload);
	}
	if(button_flags.left_int)
	{
		button_flags.left_int=0;
		lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
		wfc_cancel_select=1;
		button_flags.cap_int=0;
	}
	if(button_flags.cap_int && wfc_cancel_select==1)
	{
		return wfc_do_cancel(&header, payload);
	}
	return CARTRIDGE_WAIT;
}

/*
 *  @brief This will lock the cartridge
 *  @return stm32state_t
 */
stm32state_t cartridge_locking(uint16_t testid)
{

	uint8_t payload[2] = {0};

	stm32hdr_t header = {
			FLAG_BYTE,
			0,      // Command type
			0,      // Status
			0,      // Time sequence
			0,      // Sequence number
			0       // Payload length
	};
	/* -------------------------------------------------
	 * Cartridge locking in progress
	 * ------------------------------------------------- */
	if(cartridge_locking_done==0)
	{
		/* Initial entry displaying cartridge locking on screen */
		if(cl_lock_start==0)
		{
			waiting_for_cartridge=0;
			cartridge_timeout=0;

			lcdDrawFillRect(&dev,0,50,320,240,ST7789_COLOR_WHITE);
			displayStringBold(&dev,120,150,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/cartridge_wait.png",LCD_HEIGHT,  LCD_WIDTH,83,45);
			displayStringRegular(&dev,70,169,"Cartridge Locking into Place",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

			cl_lock_start=1;
			cl_state=0;

			motor_full(cart_lock_payload);
			motor_full_err=0;
		}
		 /* Motor response */
		if(Event_data.ACK==1 && Event_data.Status_data == 14 && motor_full_err!=0)
		{
			printf("cartridge locked..\n");
			clean_struct();
			event_flags.commmand_timeouton=0;
			if(motor_full_err==2)
			{
				last_status = CARTRIDGE_LOCK;
				clean_struct();
				cl_lock_start=0;
				cl_state=0;
				header.cmd=CMD_CARTRIDGE_PRESENT;
				header.sequencenumber=current_sequence+1;
				header.length=1;
				payload[0]=cart_p_payload;
				vTaskDelay(50 / portTICK_PERIOD_MS);
				cart_status=4;
				send_command(&header,payload,1);
				printf("%d %d %d \n",cart_p_payload,cart_p_delay,cart_p_smcheck);
//				vTaskDelay(1200 / portTICK_PERIOD_MS);
				return CARTRIDGE_PRESENT_CHECK;
			}
			else
			{
				clean_struct();
				cl_lock_start=0;
				cl_state=0;
				return CARTRIDGE_MISALIGN;
			}
		}
		if(button_flags.left_int)
		{
			button_flags.left_int=0;

		}
		if(button_flags.cap_int && cl_fatal_error==1)
		{
			event_flags.shutdown_count=350;
			return 0;
		}
	}
	else
	{

		if(button_flags.left_int)
		{
			button_flags.left_int=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			lcdDrawFillRect(&dev,80,160,320,185,ST7789_COLOR_WHITE);
			displayStringBold(&dev,85,160,"Cancel to Stop Test",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			cl_state=1;
		}
		if(button_flags.right_int)
		{
			cl_state =0;
			button_flags.right_int=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			lcdDrawFillRect(&dev,80,160,320,185,ST7789_COLOR_WHITE);
			displayStringBold(&dev,80,160,"Click Ok to Start Test",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
		}
		if(button_flags.cap_int)
		{
			button_flags.cap_int=0;
			if(cl_state)
			{
				lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
				displayStringBold(&dev,100,100 , "Canceling Test",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayStringRegular(&dev,120,140,"Please Wait...",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
//				log_track(testid,"3");
				button_flags.cap_int=0;
				Result_detected=4;
				cl_state=0;
				cl_lock_start=0;
//				cartridge_locking_done=0;
				return CARTRIDGE_MISALIGN;
			}
			else
			{
				cl_state=0;
				cartridge_locking_done=0;
				cl_lock_start=0;
				return SAMPLE_MIX_1;

			}
		}
	}
    /* -------------------------------------------------
     * Timeout handling
     * ------------------------------------------------- */
	if(cartridge_timeout>=cart_wait_timeout)
	{
		waiting_for_cartridge=0;
		cartridge_timeout=0;

		lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
		displayStringBold(&dev,100,100 , "Canceling Test",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringRegular(&dev,120,140,"Please Wait...",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);

		button_flags.cap_int=0;
		Result_detected=4;
		cl_state=0;
		cl_lock_start=0;

		return CARTRIDGE_MISALIGN;
	}
	return CARTRIDGE_LOCK;
}

/*
 *  @brief This will move valve motor if cartridge misalign.
 *  @return stm32state_t
 */
stm32state_t cartridge_misalign(uint16_t testid)
{

	uint8_t payload[2] = {0};

	stm32hdr_t header = {
			FLAG_BYTE,
			0, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};

	if(cm_step<2 && cm_pending==0)
	{
		cm_pending=1;

		clean_struct();
		vTaskDelay(1300 / portTICK_PERIOD_MS);

		motor_full(car_mis_payload[cm_step]);
		motor_full_err=0;

		cm_step++;
	}
	if(cm_pending==1)
	{
		if(Event_data.ACK==1 && Event_data.pending ==0 && motor_full_err!=0)
		{
			vTaskDelay(1200/portTICK_PERIOD_MS);
			event_flags.commmand_timeouton=0;
			printf("motor_full_err =%d car_mis =%d \n",motor_full_err,car_mis_smcheck[cm_step-1]);
			if(motor_full_err==car_mis_smcheck[cm_step-1])
			{
				cm_pending=0;
				if(cm_step==2)
				{
					if(cartridge_locking_done)
					{
						cm_step=0;
						cartridge_locking_done=0;
						return FINAL_RESULT;
					}
					else if(last_status == CARTRIDGE_PRESENT_CHECK)
					{
						cm_step=0;
						clean_struct();
						return CARTRIDGE_WAIT;
					}
					else
					{
						lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
						displayPNG1(&dev, (char *)"/fatfs/cartridge_misalign.png",LCD_HEIGHT,  LCD_WIDTH,114,73);
						displayStringBold(&dev,65,135 ,"Cartridge is Misaligned ",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						displayStringRegular(&dev,110,165 ,"Please Readjust",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
						displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
						displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
						cm_state=1;
						waiting_for_cartridge=1;
						cartridge_timeout=0;
					}
				}
			}
			else
			{
				nvs_set_fatal_error();
				event_flags.Fatal_error=1;
				fatal_errror();
			}
		}
	}
	if(cm_step==2)
	{
		if(button_flags.cap_int)
		{
			button_flags.cap_int=0;
			if(cm_state)
			{
				last_status = CARTRIDGE_MISALIGN;
				stm32hdr_t header = {
						FLAG_BYTE,
						0, 				// Command type
						0,                // Commands sent from ESP32 set the 'status' field to zero
						0,				  // time sequence form stm32
						0,             // 'sequencenumber' field
						0,                //  no payload
				};
				clean_struct();
				header.cmd=CMD_CARTRIDGE_PRESENT;
				header.sequencenumber=current_sequence+1;
				header.length=1;
				cart_status=4;
				vTaskDelay(50 / portTICK_PERIOD_MS);
				send_command(&header,&cart_p_payload,1);
//				vTaskDelay(1200 / portTICK_PERIOD_MS);
				cm_step=0;
				return CARTRIDGE_PRESENT_CHECK;
			}
			else
			{
				header.cmd=CMD_CANCEL_WAIT_FOR_CARTRIDGE;
				header.sequencenumber=current_sequence+1;
				header.length=0;

				send_command(&header,payload,0);
				vTaskDelay(500/portTICK_PERIOD_MS);

				event_flags.commmand_timeouton=0;

				lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
				displayStringBold(&dev,100,100 , "Canceling Test",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
				displayStringRegular(&dev,120,140,"Please Wait...",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
				header.cmd =0;

				button_flags.cap_int=0;

				Result_detected=4;
				vTaskDelay(1500/portTICK_PERIOD_MS);
				cm_state=0;
				cm_step=0;
				return FINAL_RESULT;
			}
		}
		if(button_flags.right_int)
		{
			button_flags.right_int=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			cm_state=1;
		}
		if(button_flags.left_int)
		{
			button_flags.left_int=0;
			lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
			displayPNG1(&dev, (char *)"/fatfs/cancel_s.png",LCD_HEIGHT,  LCD_WIDTH,1,187);
			displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
			cm_state=0;
		}
	}
	if(cartridge_timeout>=cart_wait_timeout)
	{
		header.cmd=CMD_CANCEL_WAIT_FOR_CARTRIDGE;
		header.sequencenumber=current_sequence+1;
		header.length=0;

		send_command(&header,payload,0);
		event_flags.commmand_timeouton=0;

		vTaskDelay(500/portTICK_PERIOD_MS);

		lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
		displayStringBold(&dev,100,100 , "Canceling Test",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringRegular(&dev,120,140,"Please Wait...",ST7789_COLOR_GRAY,ST7789_COLOR_WHITE);
		header.cmd =0;

		button_flags.cap_int=0;
		Result_detected=4;
		vTaskDelay(1500/portTICK_PERIOD_MS);

		waiting_for_cartridge=0;
		cartridge_timeout=0;
		cm_state=0;
		cm_step=0;
		return FINAL_RESULT;
	}
return CARTRIDGE_MISALIGN;
}

/*
 *  @brief This will Check the cartridge is present or not and send result as per the requirement.
 *  @return stm32state_t
 */
stm32state_t CartridgePresentCheck(uint16_t testid)
{
    static bool shutdown_screen = false;
    static bool shutdown_ok = false;
    static bool error  = false;

    if (Event_data.ACK != 1)
        return CARTRIDGE_PRESENT_CHECK; // Early exit if not ACKed

    const bool cartridge_removed = (Event_data.cartridge == 0 || Event_data.cartridge == 3);
    const bool cartridge_inserted = (Event_data.cartridge == 1 || Event_data.cartridge == 2);
    const bool cartridge_aligned = (Event_data.cartridge == 1);
//    const bool shutdown_due = (event_flags.shutdown_count >= 240);

    stm32hdr_t header = {
        .flag = FLAG_BYTE,
        .cmd = 0,
        .status = 0,
        .timestamp = 0,
        .sequencenumber = 0,
        .length = 0
    };

    uint8_t state=last_status;

    if (button_flags.cap_int)
    {
    	button_flags.cap_int = false;
    	 /* Cartridge release after test */
    	if(cartridge_release_after_test)
    	{
    		waiting_for_cartridge=0;
    		cartridge_timeout=0;
    		event_flags.commmand_timeouton=0;
    		lcdDrawFillRect(&dev, 0, 130, 320, 240, ST7789_COLOR_WHITE);
    		displayStringBold(&dev, 40, 138, "Cartridge Release in Progress", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
    		displayStringRegular(&dev,110,165,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
    		event_flags.shutdown_count=0;
    		error = false;
    		return CARTRIDGE_RELEASE;
    	}
    	/* Shutdown OK confirmation */
    	if (shutdown_ok)
    	{
    		cartridge_release_after_test=0;
    		error = false;
    		shutdown_screen=0;
    		cartridge_timeout=0;
    		shutdown_ok=0;
    		Result_detected=0;
    		event_flags.shutdown_count = 350;
    		return IDLE;
    	}
    }

    /* ---------------- cartridge present check as per the current state ---------------- */
    switch (state)
    {
        case IDLE:
            if (Event_data.cartridge==0 && Event_data.ACK==1)
            {
            	event_flags.commmand_timeouton=0;
            	printf("cartridge_remove..\n");

            	displayPNG1(&dev, (char *)"/fatfs/instruction.png", LCD_HEIGHT, LCD_WIDTH,0,30);
            	displayPNG1(&dev, (char *)"/fatfs/ok_g.png", LCD_HEIGHT, LCD_WIDTH,135,194);

            	close_templog();
            	append_devicelog();

            	displayPNG1(&dev, (char *)"/fatfs/ok_s.png", LCD_HEIGHT, LCD_WIDTH,135,194);
            	displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,187);


                shutdown_screen 		= false;
                shutdown_ok 			= false;
                waiting_for_cartridge	=1;
                cartridge_timeout		=0;
                event_flags.cartridge_remove 		= false;
                event_flags.cartridge_screen_active = false;
                cartridge_release_after_test=0;

                return IDLE;
            }
            /****** waiting for the user to remove cartridge******/
            else if (cartridge_inserted)
            {
                if (cartridge_timeout>=240 && !shutdown_screen)
                {
                	Count_clear=1;
                	shutdown_screen_appear_cartridge();
                    shutdown_screen = true;
                    shutdown_ok = true;
                    log_last_cartridge=0;
                }
                clean_struct();
                current_sequence++;

                header.cmd = CMD_CARTRIDGE_PRESENT;
                header.sequencenumber = current_sequence;
                header.length = 1;

                send_command(&header, &cart_p_payload, 1);
                vTaskDelay(1500 / portTICK_PERIOD_MS);

                printf("%d\n",cartridge_timeout);
                if (cartridge_timeout>=300)
                {
                	event_flags.shutdown_count=300;
                    shutdown_screen = 0;
                    shutdown_ok = 0;
                    cartridge_timeout=0;
                }
            }
            break;
        case CARTRIDGE_LOCK:
            if (cartridge_aligned && cart_status == 5)
            {
            	event_flags.commmand_timeouton=0;

            	lcdDrawFillRect(&dev, 0, 45, 280, 188, ST7789_COLOR_WHITE);
                displayPNG1(&dev, "/fatfs/catridge.png", LCD_HEIGHT, LCD_WIDTH, 85, 50);
                displayStringBold(&dev, 80, 160, "Click Ok to Start Test", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                displayPNG1(&dev, (char *)"/fatfs/cancel.png",LCD_HEIGHT,  LCD_WIDTH,1,190);
                displayPNG1(&dev, "/fatfs/ok_s.png", LCD_HEIGHT, LCD_WIDTH, 138, 194);

                cartridge_locking_done 		 = 1;
                waiting_for_cartridge		 = 1;
    			cartridge_timeout			 = 0;
    			cartridge_release_after_test = 0;

    			clean_struct();
    			return CARTRIDGE_LOCK;
            }
            else if (cartridge_removed && cart_status == 5)
            {
            	event_flags.commmand_timeouton=0;
                last_status = CARTRIDGE_PRESENT_CHECK;
                clean_struct();
                return CARTRIDGE_MISALIGN;
            }
            break;

        case CARTRIDGE_MISALIGN:

            if (cartridge_aligned && cart_status == 5)
            {
            	event_flags.commmand_timeouton=0;
                clean_struct();
                return CARTRIDGE_LOCK;
            }
            else if (cartridge_removed && cart_status == 5)
            {
            	event_flags.commmand_timeouton=0;
            	clean_struct();
                return CARTRIDGE_WAIT;
            }
            break;

        case FINAL_RESULT:
            if (cartridge_removed && cart_status == 5)
            {
            	event_flags.timerstart		   =0;
            	event_flags.commmand_timeouton =0;

            	error 				  = false;
                shutdown_screen 	  = false;
                shutdown_ok 		  = false;
                waiting_for_cartridge = 0;
                cartridge_timeout 	  = 0;

                cartridge_release_after_test		= 0;
                event_flags.cartridge_remove 		= false;
                event_flags.cartridge_screen_active = false;

                clean_struct();
                vTaskDelay(100 / portTICK_PERIOD_MS);
                return FINAL_RESULT;
            }
            else if (cartridge_inserted)
            {
                if (!error && !shutdown_screen)
                {
                    lcdDrawFillRect(&dev, 0, 45, 320, 240, ST7789_COLOR_WHITE);
                    displayPNG1(&dev, "/fatfs/cartridge_remove.png", LCD_HEIGHT, LCD_WIDTH, 114, 73);
                    displayStringBold(&dev, 90, 138, "Please Remove and ", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
                    displayStringBold(&dev, 25, 160, "Dispose Cartridge & Collection Kit", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);

                    error 			= true;
                    shutdown_screen = false;
                    shutdown_ok 	= false;
                    event_flags.cartridge_remove = true;
                    waiting_for_cartridge=1;
                    cartridge_timeout=0;
                    if(cartridge_release_after_test==0)
                    {
                    	event_flags.timerstart=1;
                    }
                }
                else
                {
                	if(cartridge_timeout>=59 && cartridge_release_after_test==0 && shutdown_screen==0)
                	{
                		event_flags.command_timeoutvalue=0;
                		event_flags.timerstart=0;

                		vTaskDelay(800 / portTICK_PERIOD_MS);

                		lcdDrawFillRect(&dev, 0, 130, 320, 240, ST7789_COLOR_WHITE);
                		displayStringBold(&dev, 60, 138, "Please Remove Cartridge ", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
            			displayStringRegular(&dev,5,163,"Click Release if Cartridge Can't be Removed",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
                        displayPNG1(&dev, "/fatfs/release.png", LCD_HEIGHT, LCD_WIDTH, 120, 194);

                        cartridge_timeout=0;
                        cartridge_release_after_test=1;
                	}
                    if (cartridge_timeout>=240 && !shutdown_screen)
                    {
                    	cartridge_release_after_test=0;
                        shutdown_screen_appear_cartridge();
                        shutdown_screen = true;
                        shutdown_ok = true;
                    }
                    clean_struct();
                    current_sequence++;
                    vTaskDelay(cart_p_delay * 1000 / portTICK_PERIOD_MS);

                    header.cmd = CMD_CARTRIDGE_PRESENT;
                    header.sequencenumber = current_sequence;
                    header.length = 1;

                    vTaskDelay(50 / portTICK_PERIOD_MS);

                    if(cartridge_timeout<300)
                    	send_command(&header, &cart_p_payload, 1);

                    if(cartridge_timeout>=300)
                    {
                    	event_flags.shutdown_count  =300;
                    	shutdown_screen 		    = 0;
                    	shutdown_ok 			    = 0;
                        cartridge_timeout		    = 0;
                        cartridge_release_after_test= 0;
                        error						= 0;
                        Result_detected				= 0;
                    }
                }
            }
            break;
    }

    return CARTRIDGE_PRESENT_CHECK;
}

/*
 * @brief This will send commands which are there in the payload in mixing 1 payload
 * @return stm32state_t
 */
stm32state_t Sample_mixing_1(uint16_t testid)
{

	/* ---------------- Initial Screen Display ---------------- */
	if(sm1_step==0)
	{
		printf("totaltime = %d\n",total_time);

		lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/progress-0.png", LCD_HEIGHT,  LCD_WIDTH,27,114);
		displayStringBold(&dev,52,82,"Sample Mixing in Progress",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringBold(&dev,75,140,"Test will begin soon",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringRegular(&dev,25,185," Do not Move the Cartridge or Device",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	}
	/* ---------------- Start Mixing Step ---------------- */
	if((sm1_step < sample_mix_1_count) && (sm1_pending==0))
	{
		clean_struct();

		motor_full(samplemix_1[sm1_step]);
		motor_full_err=0;

		sm1_step++;
		sm1_pending	=1;
	}

	/* ---------------- Wait for Motor Completion ---------------- */
	if(sm1_pending==1)
	{
		if(Event_data.ACK==1 && Event_data.pending ==0 && motor_full_err!=0)
		{
			event_flags.commmand_timeouton=0;

			/* Expected motor feedback */
			if(motor_full_err == mix_1_smpack[sm1_step-1])
			{
				sm1_pending=0;

				/* All mixing steps completed */
				if(sm1_step==sample_mix_1_count)
				{
					sm1_step=0;

					completed_time=59;
					runtest_progress();
					waiting_for_cartridge=1;

					return OPTICAL_CHARACTERIZATION;
				}
				else
				{
					/* Delay before next step */
					vTaskDelay(mix_1_delay[sm1_step-1]*1000/portTICK_PERIOD_MS);
				}
			}
			else
			{
				/* Motor error handling */
				sm1_step=0;
				sm1_pending=0;

				log_track(testid,"3");
				runtime_error();

				event_flags.Poweron_self_test=1;
				return IDLE;
			}
		}

	}
	return SAMPLE_MIX_1;
}

/*
 * @brief This will set the desire optical value by incrementing the optical value present in the Software check byte in payload
 *@return stm32state_t
 */
stm32state_t optical_characterize(uint16_t testid)
{
	uint8_t payload[2]={0};

	stm32hdr_t header = {
			FLAG_BYTE,
			0, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};
	/* ---------------- Send Optical Read Command ---------------- */
	if(oc_pending==0)
	{
		header.cmd=CMD_GET_OPTICAL_VALUE;
		header.sequencenumber=current_sequence+1;
		header.length=2;

		payload[0]	= (oc_default_optical & 0xff);
		payload[1]  = ((oc_default_optical >> 8)  & 0xff);

		clean_struct();
		send_command(&header,payload,2);

		oc_pending			   	= 1;
		single_data_active 	= 1;
		oc_default_optical += optical_smpack;
	}
	/* ---------------- Process Optical Response ---------------- */
	if(Event_data.ACK==1 && OpticalValue>0 && oc_pending ==1 && store_single_data==1)
	{
		event_flags.commmand_timeouton=0;

		vTaskDelay(optical_delay*1000/portTICK_PERIOD_MS);

		oc_pending			  =0;
		store_single_data =0;

		/*********Getting the Optical value when led is off****************/
		/* This must be the reading from the FIRST round-trip of the sweep
		 * (payload 4096 = DAC 0, LED essentially off), not from wherever
		 * oc_default_optical happens to be when a later response comes
		 * in. oc_default_optical is incremented by optical_smpack right
		 * after each send (see above), so by the time ANY response is
		 * processed it already holds the NEXT payload to send, not the
		 * one that was just answered - checking it against
		 * MAX_OPTICAL_VALUE here previously captured a near-max-DAC
		 * reading instead of the DAC=0 one. oc_first_reading_done makes
		 * this unambiguous: it's only false on the very first response. */
		if(!oc_first_reading_done)
		{
			optical_value_ledoff  = OpticalValue;
			oc_first_reading_done = true;
			printf("optical off (DAC=0) = %d\n",optical_value_ledoff);
		}
		 /* Maximum sweep reached – abort and release cartridge */
		if(oc_default_optical>MAX_OPTICAL_VALUE)
		{
			clean_struct();

			cartridge_timeout=0;
			waiting_for_cartridge=0;
			oc_default_optical=4096;
			oc_first_reading_done=false;

			last_status = DATA_COLLECTION;
			Result_detected=3;

			return CARTRIDGE_RELEASE;
		}
		/* Valid optical signal detected – proceed to next mixing stage */
		if(OpticalValue >= optical_max_value)
		{
			printf("delay = %d \n",cartridge_timeout);

			oc_default_optical=4096;
			oc_first_reading_done=false;
			clean_struct();

			if(cartridge_timeout< mix_1_delay[sample_mix_1_count-1])
			{
				vTaskDelay((mix_1_delay[sample_mix_1_count-1]-cartridge_timeout)*1000/portTICK_PERIOD_MS);
			}

			cartridge_timeout	  = 0;
			waiting_for_cartridge = 0;

			return SAMPLE_MIX_2;
		}
	}
	return OPTICAL_CHARACTERIZATION;
}

/*
 * @brief This will send commands which are there in the payload in mixing 2 payload
 * @return stm32state_t
 */
stm32state_t sample_mixing_2(uint16_t testid)
{

    /* ---------------- Initialize Mixing Stage ---------------- */
	if(sm2_step==0)
	{
		completed_time = test_time -total_time;
	}

	/* ---------------- Start Next Mixing Step ---------------- */
	if( sm2_step < sample_mix_2_count && sm2_pending==0)
	{
		clean_struct();
		motor_full(samplemix_2[sm2_step]);
		sm2_step++;
		sm2_pending=1;
		motor_full_err=0;
	}

    /* ---------------- Wait for Motor Completion ---------------- */
	if(sm2_pending==1)
	{
		if(Event_data.ACK==1 && Event_data.pending ==0 && motor_full_err!=0)
		{
			event_flags.commmand_timeouton=0;
			/* Expected motor response */
			if(motor_full_err==mix_2_smpack[sm2_step-1])
			{

				vTaskDelay(mix_2_delay[sm2_step-1]*1000/portTICK_PERIOD_MS);
				sm2_pending=0;
				printf("mix2\n");
				completed_time +=mix_2_delay[sm2_step-1];
				runtest_progress();
				 /* All steps finished */
				if(sm2_step==sample_mix_2_count)
				{
					sm2_step=0;
					printf("go to sample_loading %d \n",optical_smpack);
					return SAMPLE_LOADING;
				}
			}
			else
			{
				/* Motor error handling */
				sm2_step=0;
				sm2_pending=0;

				log_track(testid,"3");
				runtime_error();

				event_flags.Poweron_self_test=1;
				return IDLE;
			}
		}
	}
	return SAMPLE_MIX_2;
}

/*
 * @brief This will get the high resolution packet and data collection described in payload
 * @return stm32state_t
 */
stm32state_t Sample_loading(uint16_t testid)
{

	uint8_t payload[2]={0};
	char temp[40]={0};

	stm32hdr_t header = {
			FLAG_BYTE,
			0, 				// Command type
			0,                // Commands sent from ESP32 set the 'status' field to zero
			0,				  // time sequence form stm32
			0,             // 'sequencenumber' field
			0,                //  no payload
	};

	/* ---------------- Initial Sample Load ---------------- */
	if((sl_step == 0) && (sl_pending == 0))
	{
		clean_struct();

		if(paylod_packet[0]>=1)
		{
			sl_hi_rez=((paylod_packet[0]-1)*10);
			printf("sl_hi_rez=%d \n",sl_hi_rez);

			if(paylod_packet[0]==1)
			{
				sl_hi_rez=1;
				store_hirez_only=1;
			}
		}
		motor_full(paylod_packet);
		motor_full_err=0;

		sl_step++;
		sl_pending=1;

	}

	/* ---------------- High Resolution Optical Path ---------------- */
	if(sl_hi_rez)
	{
		/* Motor response received */
		if(Event_data.ACK==1 && Event_data.pending==0 && motor_full_err!=0)
		{
			event_flags.command_timeoutvalue=15;
			printf("motor_full %d sample_smpack %d\n",motor_full_err,optical_delay);
			/* Expected motor feedback */
			if(motor_full_err==sample_1_smpack)
			{
				motor_full_err=0;
			}
			else
			{
				motor_full_err=0;

				header.cmd=CMD_CANCEL_MOTOR_FULL;
				header.sequencenumber=current_sequence+1;
				header.length=0;

				send_command(&header,payload,0);
				store_highspeed_data=0;
				vTaskDelay(sample_delay*1000/portTICK_PERIOD_MS);

				sl_pending=0;
				sl_step=0;

				completed_time +=sample_delay;
				Result_detected=3;
				printf("sample loading done..\n");
				header.cmd=CMD_SET_LED;
				header.sequencenumber=current_sequence+1;
				header.length=2;
				payload[0]=0x00;
				payload[1]=0x00;
				clean_struct();
				send_command(&header,payload,2);
				return CARTRIDGE_RELEASE ;
			}
		}
		/* High-speed data streaming */
		if(Event_data.ACK==1 && Event_data.pending==1 && sl_pending==1 && store_highspeed_data)
		{
			completed_time +=1;
			store_highspeed_data=0;
			sl_hi_rez--;

			if(sl_hi_rez%10==0)
			{
				runtest_progress();
			}
		}
		/* High-speed transfer completed */
		else if(Event_data.ACK==1 && Event_data.pending==0 && store_highspeed_data)
		{
			event_flags.commmand_timeouton=0;

			store_highspeed_data=0;
			completed_time +=sample_delay;

			runtest_progress();
			vTaskDelay(sample_delay*1000/portTICK_PERIOD_MS);

			printf("sample loading done..\n");

			/* T0/T10 detection now happens in Final_result() instead of
			 * here - see the comment there for why: this state only
			 * returns CARTRIDGE_RELEASE, and the actual cartridge-eject
			 * motor sequence runs in cartridge_release_state() right
			 * after this. Running the (I/O- and CPU-heavier) T0/T10 work
			 * here would delay that release - or, if it ever crashed,
			 * would leave the cartridge stuck inside the device since
			 * release would never run at all. Final_result() only runs
			 * after cartridge_release_state() has already finished. */

			sl_hi_rez =0;
			sl_step	   =0;
			sl_pending			=0;

			header.cmd=CMD_SET_LED;
			header.sequencenumber=current_sequence+1;
			header.length=2;
			payload[0]=0x00;
			payload[1]=0x00;
			clean_struct();
			send_command(&header,payload,2);
			return CARTRIDGE_RELEASE ;
		}
		 /* single Hi-rez data */
		else if(Event_data.ACK==1 && Event_data.Status_data==3 && Event_data.pending==0 && paylod_packet[0]==1 && store_hirez_only==1)
		{
			completed_time +=sample_delay;
			runtest_progress();
			if(sample_delay>2)
				vTaskDelay(sample_delay*1000/portTICK_PERIOD_MS);

			printf("sample loading done..\n");

			sl_hi_rez   =0;
			store_hirez_only =0;
			sl_step       =0;
			sl_pending			 =0;

			header.cmd=CMD_SET_LED;
			header.sequencenumber=current_sequence+1;
			header.length=2;
			payload[0]=0x00;
			payload[1]=0x00;
			clean_struct();
			send_command(&header,payload,2);
			return CARTRIDGE_RELEASE ;
		}
	}
	/* ---------------- only motor movement no hi-rez data ---------------- */
	else
	{
		if(Event_data.ACK==1 && Event_data.pending==0 && motor_full_err!=0)
		{
			printf("motor_full %d sample_smpack %d\n",motor_full_err,optical_delay);
			if(motor_full_err==sample_1_smpack)
			{
				store_highspeed_data=0;
				vTaskDelay(sample_delay*1000/portTICK_PERIOD_MS);
				sl_pending=0;
				sl_step=0;
				completed_time +=sample_delay;
				runtest_progress();
				printf("sample loading done..\n");
				header.cmd=CMD_SET_LED;
				header.sequencenumber=current_sequence+1;
				header.length=2;
				payload[0]=0x00;
				payload[1]=0x00;
				clean_struct();
				send_command(&header,payload,2);
				return CARTRIDGE_RELEASE ;
			}
		}
	}
	return SAMPLE_LOADING;

}

//stm32state_t data_collection(uint16_t testid)
//{
//	stm32hdr_t header = {
//			FLAG_BYTE,
//			0, 				// Command type
//			0,                // Commands sent from ESP32 set the 'status' field to zero
//			0,				  // time sequence form stm32
//			0,             // 'sequencenumber' field
//			0,                //  no payload
//	};
//	uint8_t payload[2]={0};
//	static bool pending=0;
//	static uint16_t samplecount=0;
//    static uint64_t last_request_time_ms = 0;
//	uint64_t now_ms = esp_timer_get_time() / 1000;
//
//	    // Wait for the delay before sending the next request
//	if (pending && (now_ms - last_request_time_ms >= (data_collection_delay * 1000)))
//	{
//		if(Event_data.ACK==1 && OpticalValue>0 && pending ==1 && store_single_data==1)
//		{
//			Event_data.ACK=0;
//			last_status = DATA_COLLECTION;
//			store_single_data=0;
//			pending=0;
//			completed_time +=data_collection_delay;
//			runtest_progress();
//			if(samplecount==1)
//			{
////				optical_value_t0=OpticalValue;
//			}
//			if(samplecount>=data_collection_count)
//			{
//				pending=0;
////				optical_value_t10=OpticalValue;
//				samplecount=0;
//				header.cmd=CMD_SET_LED;
//				header.sequencenumber=current_sequence+1;
//				header.length=2;
//				payload[0]	= 0x00;
//				payload[1]  = 0x00;
//				clean_struct();
//				send_command(&header,payload,2);
//				vTaskDelay(250/portTICK_PERIOD_MS);
//				if( Result_detected==3 || Result_detected==4 || Result_detected==5)
//					Result_detected=0;
//				printf("data_collection done..\n");
//				return CARTRIDGE_RELEASE;
//			}
//		}
//	}
//	if(pending==0)
//	{
//		header.cmd=CMD_GET_OPTICAL_VALUE;
//		header.sequencenumber=current_sequence+1;
//		header.length=2;
//		payload[0]	= 0x00;
//		payload[1]  = 0x10;
//		clean_struct();
//		send_command(&header,payload,2);
//		pending=1;
//		single_data_active=1;
//		samplecount++;
//		last_request_time_ms=now_ms;
//	}
//
//	return DATA_COLLECTION;
//}

/*
 * @brief  Cartridge release algorithm command as per the payload
 * @return stm32state_t
 */
stm32state_t cartridge_release_state(uint16_t testid)
{

    /* ---------------- Initial UI Display ---------------- */
	if((cr_step==0) && (last_status!= FINAL_RESULT))
	{
		lcdDrawFillRect(&dev,0,80,320,105,ST7789_COLOR_WHITE);
		lcdDrawFillRect(&dev,0,140,320,180,ST7789_COLOR_WHITE);

		displayStringBold(&dev,70,82,"Acquiring Test Result",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayPNG1(&dev, (char *)"/fatfs/progress-16.png", 320,240,32,114);

		last_status=CARTRIDGE_RELEASE;
	}
	if((cr_step<cart_release_count) && (cr_pending==0))
	{
		cr_pending=1;
		clean_struct();
		motor_full(cart_release[cr_step]);
		motor_full_err=0;
		cr_step++;
	}

    /* ---------------- Wait for Motor Completion ---------------- */
	if(cr_pending==1)
	{
		if(Event_data.ACK==1 && Event_data.pending ==0 && motor_full_err!=0)
		{
			event_flags.commmand_timeouton=0;
			printf("motor_full_err =%d car_mis =%d \n",motor_full_err,cart_release_smpack[cr_step-1]);

			/* Expected motor response */
			if(motor_full_err==cart_release_smpack[cr_step-1])
			{
				cr_pending=0;
				vTaskDelay(cart_release_delay[cr_step-1]*1000/portTICK_PERIOD_MS);

				 /* Calibration path after final result in case of cartridge_stuck */
				if(last_status==FINAL_RESULT && cr_step==3)
				{
					cr_step=0;
					return MOTOR_CALIBRATION;
				}
				 /* Release completed */
				if(cr_step==cart_release_count)
				{
					cr_step=0;
					return FINAL_RESULT;
				}
			}
			else
			{
				/* Motor error handling */
				cr_step	=0;
				cr_pending		=0;

				log_track(testid,"3");
				runtime_error();

				event_flags.Poweron_self_test=1;

				nvs_set_motor_error(1);
				return IDLE;
			}
		}
	}


    /* ---------------- Safety Reset ---------------- */
	if(event_flags.Poweron_self_test)
	{
		cr_step=0;
		cr_pending=0;

	}
	return CARTRIDGE_RELEASE;
}

/*
 * @brief This will show result as per the optical value and error faced
 * @return stm32state_t
 */
stm32state_t Final_result(uint16_t testid)
{
	float cal_value=0;
	char devsrnobuf[50]="";
	char temp[40]={0};
		uint8_t payload[14]={0};
//	if(last_status== CARTRIDGE_RELEASE || last_status ==CARTRIDGE_WAIT || last_status ==CARTRIDGE_LOCK || last_status ==CARTRIDGE_MISALIGN)
	if(last_status!=FINAL_RESULT)
	{
		fr_wait_ok=0;
	}
	if(fr_wait_ok ==0)
	{
		last_status=FINAL_RESULT;
		sprintf(devsrnobuf,"Device ID : %s",device_srno);
		sprintf(temp,"ID-%d",testid);

		/* New T0/T10 detection. Deliberately run here rather than right
		 * after the hi-rez transfer finishes in Sample_loading(): this
		 * state (FINAL_RESULT) is only reached after
		 * cartridge_release_state() has already run the full cartridge-
		 * eject motor sequence, so the cartridge is physically out of the
		 * device before this (I/O- and CPU-heavier) computation runs. If
		 * it were run earlier and crashed or hung, the device could shut
		 * down/reboot with the cartridge still inside.
		 *
		 * The hi-rez log file must be closed for writing before it can be
		 * reopened read-only for the T10 lookup; fileclose_full_data()
		 * guards against being called twice (it's also called again
		 * further down in this function, and elsewhere). On failure (no
		 * drop found, or T10 falls outside the captured data), mark the
		 * result INVALID. */
		fileclose_full_data();
		if (Result_detected != 4 && Result_detected != 3)
		{
			uint16_t new_t0 = 0, new_t10 = 0;
			if (t0_t10_process(testid, &new_t0, &new_t10))
			{
				optical_value_t0  = new_t0;
				optical_value_t10 = new_t10;
			}
			else
			{
				Result_detected = 3;
				printf("t0_t10_process: FAILED, marking result INVALID\n");
			}
		}

		printf("final_method=%d\n",final_method);

	 if(Result_detected!=4 && Result_detected!=3)
	 {
		 if((final_method==2 || final_method==5 || final_method==6) )
		 {
			 /* optical_value_t0/t10 come straight from t0_t10_process(),
			  * which already subtracts optical_value_ledoff internally
			  * (t0_t10_detect.c, matching Python's self.data = [x -
			  * self.baseline for x in self.data] step run BEFORE
			  * smoothing/detection). Subtracting it again here would
			  * double-subtract the baseline - Python's own downstream
			  * ratio (-log10(Tdata[i]/Tdata[0])) doesn't re-subtract it
			  * either, since Tdata was already baseline-corrected once,
			  * upstream. */
			 cal_value  = (float)optical_value_t10/(float)optical_value_t0;
			 printf("cal_value = %f\n",cal_value);

			 fr_absorption = -log10(cal_value);
			 printf("optical_value_t0 = %d optical_value_t10=%d optical_value_ledoff=%d fr_absorption = %f\n",optical_value_t0,optical_value_t10,optical_value_ledoff,fr_absorption);

			 if (final_method == 2)
				 Result_detected = 5;
			 else if (final_method == 5)
				 Result_detected = 6;
			 else /* final_method == 6: absorbance vs cutoff, label only */
				 Result_detected = (fr_absorption >= cutoff_value) ? 1 : 2;

			open_templog();

			union {
				float f;
				uint8_t b[4];
			} u;
			 payload[0] = (fr_absorption >= cutoff_value) ? 0x01 : 0x02;

			 u.f = (float)optical_value_t0;
			 memcpy(&payload[1], u.b, 4);

			 u.f = (float)optical_value_t10;
			 memcpy(&payload[5], u.b, 4);

			 u.f = fr_absorption;
			 memcpy(&payload[9], u.b, 4);

			devicetemp_log(8, payload,13);
			close_templog();
		}
		else
		 {
			if (final_method == 1)
				/* Alternate NEGATIVE / NON-NEGATIVE on each consecutive test */
				Result_detected = (testid % 2 == 1) ? 1 : 2;
			else if (final_method == 3)
				Result_detected = 1;
			else if (final_method == 4)
				Result_detected = 2;

			open_templog();
			memset(payload, 0, sizeof(payload));
			payload[0] = Result_detected;
			devicetemp_log(8, payload, 14);
			close_templog();
		 }
	 }
	 else
	 {
		 open_templog();
		 memset(payload, 0, sizeof(payload));
		 payload[0] = Result_detected;
		 devicetemp_log(8, payload, 14);
		 close_templog();
	 }
	 /* =========================================================
	  * RESULT PRESENTATION & TRACK LOGGING
	  * ========================================================= */
	 lcdDrawFillRect(&dev, 0, 45, 320, 240, ST7789_COLOR_WHITE);
	 displayStringRegular(&dev, 80, 50, devsrnobuf,ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 displayPNG1(&dev, "/fatfs/ok_g.png", LCD_HEIGHT, LCD_WIDTH, 138, 194);

	 switch (Result_detected)
	 {
	 	 case 1: /* NEGATIVE */
	 		 strcpy(fr_result, "Negative");
	 		 displayPNG1(&dev, "/fatfs/negative_m.png",LCD_HEIGHT, LCD_WIDTH, 130, 80);
	 		 displayStringBold(&dev, 120, 151, "NEGATIVE",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 		 log_track(testid, "1");
	 		 break;
	 	 case 2: /* NON-NEGATIVE */
	 		 strcpy(fr_result, "Non - Negative");
	 		 displayPNG1(&dev, "/fatfs/thc_detect.png",LCD_HEIGHT, LCD_WIDTH, 130, 80);
	 		 displayStringBold(&dev, 90, 151, "NON - NEGATIVE",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 		 log_track(testid, "0");
	 		 break;
	 	 case 3: /* INVALID */
	 		 strcpy(fr_result, "INVALID");
	 		 displayPNG1(&dev, "/fatfs/invalid_m.png",LCD_HEIGHT, LCD_WIDTH, 140, 85);
	 		 displayStringBold(&dev, 130, 131, "INVALID",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 		 displayStringBold(&dev,130,131,"INVALID",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		 displayStringRegular(&dev,53,153,"Last Test Result is Unconfirmed",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		 displayStringRegular(&dev,110,170,"Please Retest",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		 log_track(testid, "2");
	 		 break;
	 	 case 4: /* INCOMPLETE */
	 		 strcpy(fr_result, "INCOMPLETE");
	 		 displayPNG1(&dev, "/fatfs/incomplete_m.png",LCD_HEIGHT, LCD_WIDTH, 140, 85);
	 		 displayStringBold(&dev,110,131,"INCOMPLETE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		 displayStringRegular(&dev,63,153," Test Stopped Prematurely",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		 displayStringRegular(&dev,110,170,"Please Retest",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		 log_track(testid, "3");
	 		 clean_struct();
	 		 waiting_for_cartridge = 0;
	 		 break;
	 	 case 5: /* ABSORBANCE ONLY */
	 		 sprintf(fr_result, "%.05f", fr_absorption);
	 		 displayStringBold(&dev, 100, 101, "ABSORBANCE:",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 		 displayStringBold_28(&dev, 100, 127, fr_result,ST7789_COLOR_CELEBLUE, ST7789_COLOR_WHITE);
	 		 log_track(testid, fr_result);
	 		 break;
	 	case 6: /* ABSORBANCE + CUTOFF */

	 		if(fr_absorption>=cutoff_value)
	 			sprintf(fr_result,"1|%.05f",fr_absorption);
	 		else
	 			sprintf(fr_result,"0|%.05f",fr_absorption);

	 		displayStringBold(&dev, 25, 90, "ABSORBANCE:",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 		displayStringBold_28(&dev, 25, 116, fr_result+2,ST7789_COLOR_CELEBLUE, ST7789_COLOR_WHITE);

	 		if (fr_absorption >= cutoff_value)
	 		{
	 			displayPNG1(&dev, "/fatfs/negative_m.png",LCD_HEIGHT, LCD_WIDTH, 211, 90);
	 			displayStringBold(&dev, 200, 157, "NEGATIVE",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 		}
	 		else
	 		{
	 			displayPNG1(&dev, "/fatfs/thc_detect.png",LCD_HEIGHT, LCD_WIDTH, 211, 90);
	 			displayStringBold(&dev, 170, 157, "NON - NEGATIVE",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	 		}
	 		displayStringRegular(&dev,25,159,"Cutoff:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		sprintf(fr_result,"%.05f",cutoff_value);
	 		displayStringBold(&dev,82,159,fr_result,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	 		log_track(testid, fr_result);
	 		break;

	 	default:
	 		break;
	    }
	    displayPNG1(&dev, "/fatfs/ok_s.png",LCD_HEIGHT, LCD_WIDTH, 138, 194);

	    /* =========================================================
	     * STATE TRANSITION
	     * ========================================================= */
	    fr_wait_ok           = 1;
	    waiting_for_cartridge = 1;
	    cartridge_timeout      = 0;

//	 if(Result_detected==1 ||Result_detected ==0)
//		{
//			log_track(testid,"1");
//			strcpy(fr_result,"Negative");
//			lcdDrawFillRect(&dev, 0, 45, 320, 240, ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,80,50,devsrnobuf,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/negative_m.png",LCD_HEIGHT,  LCD_WIDTH,130,80);
//			displayStringBold(&dev,120,151,"NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
//			Result_detected=2;
//		}
//		else if(Result_detected==2)
//		{
//			log_track(testid,"0");
//			strcpy(fr_result,"Non - Negative");
//			lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,80,50,devsrnobuf,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/thc_detect.png",LCD_HEIGHT,  LCD_WIDTH,130,80);
//			displayStringBold(&dev,90,151,"NON - NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,130,190);
//			Result_detected=1;
//		}
//		else if(Result_detected==3)
//		{
//			open_templog();
//			memset(payload,0,sizeof(payload));
//			payload[0]=Result_detected;
//			devicetemp_log(8, payload,14);
//			close_templog();
//
//			log_track(testid,"2");
//			strcpy(fr_result,"INVALID");
//			lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,80,50,devsrnobuf,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/invalid_m.png",LCD_HEIGHT,  LCD_WIDTH,140,85);
//			displayStringBold(&dev,130,131,"INVALID",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,53,153,"Last Test Result is Unconfirmed",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,110,170,"Please Retest",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
//		}
//		else if(Result_detected==4)
//		{
//			open_templog();
//			memset(payload,0,sizeof(payload));
//			payload[0]=Result_detected;
//			devicetemp_log(8, payload,14);
//			close_templog();
//
//			waiting_for_cartridge=0;
//			strcpy(fr_result,"INCOMPLETE");
//			log_track(testid,"3");
//			lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,80,50,devsrnobuf,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/incomplete_m.png",LCD_HEIGHT,  LCD_WIDTH,140,85);
//			displayStringBold(&dev,110,131,"INCOMPLETE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,63,153," Test Stopped Prematurely",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,110,170,"Please Retest",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
//			clean_struct();
//		}
//		else if(Result_detected == 5)
//		{
//			waiting_for_cartridge=0;
////			strcpy(fr_result,"Negative");
//			sprintf(fr_result,"%.05f",fr_absorption);
//			log_track(testid,fr_result);
//			lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,80,50,devsrnobuf,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringBold(&dev,100,101,"ABSORBANCE:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringBold_28(&dev,100,127,fr_result,ST7789_COLOR_CELEBLUE,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
//		}
//		else if(Result_detected == 6)
//		{
//			waiting_for_cartridge=0;
//			//			strcpy(fr_result,"Negative");
//			if(fr_absorption>=cutoff_value)
//				sprintf(fr_result,"1|%.05f",fr_absorption);
//			else
//				sprintf(fr_result,"0|%.05f",fr_absorption);
//			log_track(testid,fr_result);
//			lcdDrawFillRect(&dev,0,45,320,240,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,85,50,devsrnobuf,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringBold(&dev,25,90,"ABSORBANCE:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringBold_28(&dev,25,116,fr_result+2,ST7789_COLOR_CELEBLUE,ST7789_COLOR_WHITE);
//
//			if(fr_absorption>=cutoff_value)
//			{
//				displayPNG1(&dev, (char *)"/fatfs/negative_m.png",LCD_HEIGHT,  LCD_WIDTH,211,90);
//				displayStringBold(&dev,200,157,"NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			}
//			else
//			{
//				displayPNG1(&dev, (char *)"/fatfs/thc_detect.png",LCD_HEIGHT,  LCD_WIDTH,211,90);
//				displayStringBold(&dev,170,157,"NON - NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			}
//			displayStringRegular(&dev,25,159,"Cutoff:",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			sprintf(fr_result,"%.05f",cutoff_value);
//			displayStringBold(&dev,82,159,fr_result,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
//		}
//		log_data_full(testid,fr_result);
//		fr_wait_ok=1;
//		waiting_for_cartridge=1;
//		cartridge_timeout=0;
	}
	if(fr_wait_ok ==1)
	{
		if(cartridge_timeout>=60 || button_flags.cap_int)
		{
			waiting_for_cartridge=1;
			cartridge_timeout=0;
			button_flags.cap_int=0;

			fr_wait_ok =2;

			stm32hdr_t header = {
					FLAG_BYTE,
					0, 				// Command type
					0,                // Commands sent from ESP32 set the 'status' field to zero
					0,				  // time sequence form stm32
					0,             // 'sequencenumber' field
					0,                //  no payload
			};

			clean_struct();
			header.cmd=CMD_CARTRIDGE_PRESENT;
			header.sequencenumber=current_sequence+1;
			header.length=1;
			//			payload[0]=1;
			cart_status=0;
			vTaskDelay(50 / portTICK_PERIOD_MS);
			send_command(&header,&cart_p_payload,1);
//			vTaskDelay(1200 / portTICK_PERIOD_MS);
			return CARTRIDGE_PRESENT_CHECK;
		}
	}

	if ((fr_wait_ok == 2) && (cart_status == 5))
	{
	    char header[50] = {0};

	    /* ---------------- Common Screen Setup ---------------- */
	    lcdDrawFillRect(&dev, 0, 25, 320, 240, ST7789_COLOR_WHITE);
	    sprintf(header,"Test ID #%05d", testid);
	    displayStringBold(&dev, 100, 25, header,ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);

	    /* ---------------- Result-Specific UI ---------------- */
	    switch (Result_detected)
	    {
	        case 1: /* NEGATIVE */
	        case 2: /* NON-NEGATIVE */
	        {
	            uint8_t x_pos = (strcmp(fr_result, "Negative") == 0) ? 120 : 100;

	            displayStringBold(&dev, x_pos, 47, fr_result,ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/file_logo.png",LCD_HEIGHT, LCD_WIDTH, 128, 72);
	            displayStringBold(&dev, 75, 157,"Record Test ID & Results",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/filevault.png",LCD_HEIGHT, LCD_WIDTH, 14, 185);
	            displayPNG1(&dev, "/fatfs/home.png",LCD_HEIGHT, LCD_WIDTH, 207, 185);
	            log_track_read();
	            break;
	        }

	        case 3: /* INVALID */
	        case 4: /* INCOMPLETE */
	        {
	            displayPNG1(&dev, "/fatfs/result_f.png",LCD_HEIGHT, LCD_WIDTH, 130, 50);
	            displayStringBold(&dev, 75, 133,"Please Run Test Again",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayStringRegular(&dev, 70, 155,"See Support Guide for Help",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/filevault.png",LCD_HEIGHT, LCD_WIDTH, 14, 185);
	            displayPNG1(&dev, "/fatfs/home.png",LCD_HEIGHT, LCD_WIDTH, 207, 190);
	            log_track_read();
	            Result_detected = 0;
	            break;
	        }

	        case 5: /* ABSORBANCE ONLY */
	        {
	            char line[50] = {0};

	            sprintf(line,"Absorbance: %s", fr_result);

	            displayStringBold(&dev, 70, 47, line,ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/file_logo.png",LCD_HEIGHT, LCD_WIDTH, 128, 72);
	            displayStringBold(&dev, 75, 157,"Record Test ID & Results",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/filevault.png",LCD_HEIGHT, LCD_WIDTH, 14, 185);
	            displayPNG1(&dev, "/fatfs/home.png",LCD_HEIGHT, LCD_WIDTH, 207, 185);

	            log_track_read();
	            Result_detected = 0;
	            break;
	        }

	        case 6: /* ABSORBANCE + CUTOFF */
	        {
	            const char *label =(fr_absorption >= cutoff_value) ?"NEGATIVE" : "NON - NEGATIVE";

	            uint8_t x_pos =(fr_absorption >= cutoff_value) ? 120 : 100;

	            displayStringBold(&dev, x_pos, 47, label,ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/file_logo.png",LCD_HEIGHT, LCD_WIDTH, 128, 72);
	            displayStringBold(&dev, 75, 157,"Record Test ID & Results",ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/filevault.png",LCD_HEIGHT, LCD_WIDTH, 14, 187);
	            displayPNG1(&dev, "/fatfs/home.png",LCD_HEIGHT, LCD_WIDTH, 207, 185);

	            log_track_read();
	            Result_detected = 0;
	            break;
	        }
	        default:
	            break;
	    }

	    /* ---------------- State Cleanup & Transition ---------------- */
	    waiting_for_cartridge = 1;
	    cartridge_timeout      = 0;
	    fr_wait_ok           = 3;

	    run_test_log = 0;
	    fileclose_full_data();

	    if (event_flags.tempfileopen == 0)
	    {
	        open_templog();
	    }

	    button_flags.left_int  = 0;
	    button_flags.right_int = 0;
	    button_flags.cap_int   = 0;
	}


//	if(fr_wait_ok==2 && cart_status==5)
//	{
//		if(Result_detected == 1 || Result_detected ==2)
//		{
//			char data[50]="";
//			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
//			sprintf(data,"Test ID #%05d",testid);
//			displayStringBold(&dev,100,25,data,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			if(strcmp(fr_result,"Negative")==0)
//				displayStringBold(&dev,120,47,fr_result,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			else
//				displayStringBold(&dev,100,47,fr_result,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/file_logo.png",LCD_HEIGHT,  LCD_WIDTH,128,72);
//			displayStringBold(&dev,75,157 ,"Record Test ID & Results",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
//			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,207,185);
//			log_track_read();
//		}
//		else if(Result_detected == 3 || Result_detected == 4)
//		{
//			char data[50]="";
//			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
//			sprintf(data,"Test ID #%05d",testid);
//			displayStringBold(&dev,100,25,data,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/result_f.png",LCD_HEIGHT,  LCD_WIDTH,130,50);
//			displayStringBold(&dev,75,133 ,"Please Run Test Again",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayStringRegular(&dev,70,155 ,"See Support Guide for Help",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
//			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,207,190);
//			log_track_read();
//			Result_detected=0;
//		}
//		else if(Result_detected ==5)
//		{
//			char data[50]="";
//			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
//			sprintf(data,"Test ID #%05d",testid);
//			displayStringBold(&dev,100,25,data,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			sprintf(data,"Absorbance: %s",fr_result);
//			displayStringBold(&dev,70,47,data,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/file_logo.png",LCD_HEIGHT,  LCD_WIDTH,128,72);
//			displayStringBold(&dev,75,157 ,"Record Test ID & Results",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,185);
//			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,207,185);
//			log_track_read();
//			Result_detected=0;
//		}
//		else if(Result_detected ==6)
//		{
//			char data[50]="";
//			lcdDrawFillRect(&dev,0,25,320,240,ST7789_COLOR_WHITE);
//			sprintf(data,"Test ID #%05d",testid);
//			displayStringBold(&dev,100,25,data,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			if(fr_absorption>=cutoff_value)
//			{
//				displayStringBold(&dev,120,47,"NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			}
//			else
//			{
//				displayStringBold(&dev,100,47,"NON - NEGATIVE",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			}
//			displayPNG1(&dev, (char *)"/fatfs/file_logo.png",LCD_HEIGHT,  LCD_WIDTH,128,72);
//
//			displayStringBold(&dev,75,157 ,"Record Test ID & Results",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,187);
//			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,207,185);
//			log_track_read();
//			Result_detected=0;
//		}
//		waiting_for_cartridge=1;
//		cartridge_timeout=0;
//		fr_wait_ok=3;
//		run_test_log=0;
//		fileclose_full_data();
//		if(event_flags.tempfileopen==0)
//		{
//			open_templog();
//		}
//		button_flags.left_int=0;
//		button_flags.right_int=0;
//		button_flags.cap_int=0;
//	}

	if (fr_wait_ok == 3)
	{

	    /* ---------------- Auto-Shutdown Handling ---------------- */
	    if (cartridge_timeout >= 240 && !fr_shutdown_screen)
	    {
	        fr_shutdown_ok = true;
	        fr_shutdown_screen = true;
	        shutdown_screen_appear();
	        displayPNG1(&dev, "/fatfs/home_us.png", LCD_HEIGHT, LCD_WIDTH, 200, 190);
	    }

	    if (cartridge_timeout >= 300)
	    {
	        /* Reset all states and return to idle */
	        fr_wait_ok = 0;
	        fr_state = 0;
	        fr_absorption = 0;
	        fr_shutdown_screen = 0;
	        fr_shutdown_ok = 0;
	        fr_home_ok = 0;
	        waiting_for_cartridge = 0;
	        cartridge_timeout = 0;
	        lcdDrawFillRect(&dev, 0, 0, 320, 240, ST7789_COLOR_WHITE);
	        event_flags.shutdown_count = 350;
	        return 0; // Exit early
	    }

	    /* ---------------- Button Handling ---------------- */
	    if (button_flags.left_int)
	    {
	        button_flags.left_int = 0;

	        if (fr_shutdown_screen)
	        {
	            fr_home_ok = false;
	            fr_shutdown_ok = true;

	            lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/ok_s.png", LCD_HEIGHT, LCD_WIDTH, 138, 194);
	            displayPNG1(&dev, "/fatfs/home_us.png", LCD_HEIGHT, LCD_WIDTH, 200, 190);
	            return FINAL_RESULT;
	        }

	        lcdDrawFillRect(&dev, 0, 185, 320, 240, ST7789_COLOR_WHITE);
	        displayPNG1(&dev, "/fatfs/home_us.png", LCD_HEIGHT, LCD_WIDTH, 207, 185);
	        displayPNG1(&dev, "/fatfs/filevault_s.png", LCD_HEIGHT, LCD_WIDTH, 14, 190);
	        fr_state = true;
	    }
	    else if (button_flags.right_int)
	    {
	        button_flags.right_int = 0;

	        if (fr_shutdown_screen)
	        {
	            fr_home_ok = true;
	            fr_shutdown_ok = false;

	            lcdDrawFillRect(&dev, 0, 190, 320, 240, ST7789_COLOR_WHITE);
	            displayPNG1(&dev, "/fatfs/ok.png", LCD_HEIGHT, LCD_WIDTH, 138, 194);
	            displayPNG1(&dev, "/fatfs/home.png", LCD_HEIGHT, LCD_WIDTH, 200, 190);
	            return FINAL_RESULT;
	        }

	        displayPNG1(&dev, "/fatfs/home.png", LCD_HEIGHT, LCD_WIDTH, 207, 190);
	        displayPNG1(&dev, "/fatfs/filevault.png", LCD_HEIGHT, LCD_WIDTH, 14, 187);
	        fr_state = false;
	    }
	    else if (button_flags.cap_int)
	    {
	        button_flags.cap_int = 0;

	        if (fr_shutdown_screen)
	        {
	            if (fr_home_ok)
	            {
	                fr_home_ok = false;
	                transitionToState(machine, statemainscreen);
	            }
	            if (fr_shutdown_ok)
	            {
	                fr_shutdown_ok = false;
	                lcdDrawFillRect(&dev, 0, 0, 320, 240, ST7789_COLOR_WHITE);
	                event_flags.shutdown_count = 350;
	            }

	            fr_wait_ok = 0;
	            fr_state = 0;
	            fr_absorption = 0;
	            fr_shutdown_screen = 0;
	            waiting_for_cartridge = 0;
	            cartridge_timeout = 0;

	            return IDLE;
	        }

	        /* Navigate based on selected fr_state */
	        if (fr_state == 0)
	        {
	            transitionToState(machine, statemainscreen);
	        }
	        else
	        {
	            transitionToState(machine, stateFilevault);
	        }

	        /* Reset common variables after navigation */
	        fr_state = 0;
	        fr_wait_ok = 0;
	        fr_absorption = 0;
	        return IDLE;
	    }
	}

//	if(fr_wait_ok==3)
//	{
//		static bool fr_state=0,fr_shutdown_ok=0,fr_home_ok=0,fr_shutdown_screen=0;
//		if(cartridge_timeout>=240 && fr_shutdown_screen==0)
//		{
//			fr_shutdown_ok=1;
//			fr_shutdown_screen=1;
//			shutdown_screen_appear();
//			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
//		}
//		if(cartridge_timeout>=300)
//		{
//			fr_wait_ok=0;
//			fr_state=0;
//			fr_absorption=0;
//			fr_shutdown_screen=0;
//			fr_shutdown_ok=0;
//			fr_home_ok=0;
//			waiting_for_cartridge=0;
//			cartridge_timeout=0;
//			lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
//			event_flags.shutdown_count=350;
//		}
//		if(button_flags.left_int)
//		{
//			button_flags.left_int = 0 ;
//			if(fr_shutdown_screen)
//			{
//				fr_home_ok=0;
//				fr_shutdown_ok=1;
//				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
//				displayPNG1(&dev, (char *)"/fatfs/ok_s.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
//				displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
//				return FINAL_RESULT;
//			}
//
//			lcdDrawFillRect(&dev,0,185,320,240,ST7789_COLOR_WHITE);
//			displayPNG1(&dev, (char *)"/fatfs/home_us.png",LCD_HEIGHT,  LCD_WIDTH,207,185);
//			displayPNG1(&dev, (char *)"/fatfs/filevault_s.png",LCD_HEIGHT,  LCD_WIDTH,14,190);
//			fr_state=1;
//		}
//		else if(button_flags.right_int)
//		{
//			button_flags.right_int=0;
//			if(fr_shutdown_screen)
//			{
//				fr_home_ok=1;
//				fr_shutdown_ok=0;
//				lcdDrawFillRect(&dev,0,190,320,240,ST7789_COLOR_WHITE);
//				displayPNG1(&dev, (char *)"/fatfs/ok.png",LCD_HEIGHT,  LCD_WIDTH,138,194);
//				displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,200,190);
//				return FINAL_RESULT;
//			}
//			button_flags.right_int = 0 ;
//			displayPNG1(&dev, (char *)"/fatfs/home.png",LCD_HEIGHT,  LCD_WIDTH,207,190);
//			displayPNG1(&dev, (char *)"/fatfs/filevault.png",LCD_HEIGHT,  LCD_WIDTH,14,187);
//			fr_state=0;
//		}
//		else if(button_flags.cap_int)
//		{
//			button_flags.cap_int=0;
//			if(fr_shutdown_screen)
//			{
//				if(fr_home_ok)
//				{
//					fr_home_ok=0;
//					transitionToState(machine,statemainscreen);
//				}
//				if(fr_shutdown_ok)
//				{
//					fr_shutdown_ok=0;
//					lcdDrawFillRect(&dev,0,0,320,240,ST7789_COLOR_WHITE);
//					event_flags.shutdown_count=350;
//				}
//				fr_wait_ok=0;
//				fr_state=0;
//				fr_absorption=0;
//				fr_shutdown_screen=0;
//				button_flags.cap_int=0;
//				waiting_for_cartridge=0;
//				cartridge_timeout=0;
//				return IDLE;
//			}
//			if(fr_state==0)
//			{
//				fr_state=0;
//				fr_wait_ok=0;
//				fr_absorption=0;
//				transitionToState(machine,statemainscreen);
//				return IDLE;
//			}
//			else
//			{
//				fr_state=0;
//				fr_wait_ok=0;
//				fr_absorption=0;
//				transitionToState(machine,stateFilevault);
//				return IDLE;
//			}
//		}
//	}

	return FINAL_RESULT;
}

/*
 * @brief This will payload file to devicelod
 * @return None
 */
void storePayloadtologfile()
{
	uint8_t i=0;
	uint8_t payload[100]={0};

	/* -----------------------------------------
			   0. PASS MODE
	----------------------------------------- */
		payload[3]=pass_mode_enable;
		devicetemp_log(9,payload,4);

	/* -----------------------------------------
		   1. MOTOR CALIBRATION
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	for(i=0;i<6;i++)
	{
		payload[0]=1;
		memcpy(&payload[1], motor_home[i], 16);
		payload[17]= m_delay[i] & 0xff;
		payload[18]= (m_delay[i] >> 8) & 0xff;
		payload[19]= m_smpack[i] & 0xff;
		devicetemp_log(9,payload,20);
	}
	/* -----------------------------------------
		   2. WAIT CARTRIDGE
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	payload[0] = 2;
	payload[1] = cart_wait_payload;
	payload[2] = cart_wait_delay & 0xff;
	payload[3] = (cart_wait_delay >> 8) & 0xff;
	payload[4] = cart_wait_timeout & 0xff;
	payload[5] = (cart_wait_timeout >> 8) & 0xff;
	devicetemp_log(9,payload,6);

	/* -----------------------------------------
		   3. CARTRIDGE LOCK
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	payload[0]=3;
	memcpy(&payload[1], cart_lock_payload, 16);
	payload[17]= cart_lock_delay & 0xff;
	payload[18]= (cart_lock_delay >> 8) & 0xff;
	payload[19]= cart_lock_smpack & 0xff;
	devicetemp_log(9,payload,20);

	/* -----------------------------------------
		   4. CARTRIDGE CHECK
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	payload[0] = 4;
	payload[1] = cart_p_payload;
	payload[2] = cart_p_delay;
	payload[3] = cart_p_smcheck & 0xff;
	devicetemp_log(9,payload,4);

	/* -----------------------------------------
			5. CARTRIDGE MISALIGN
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	for(i=0;i<2;i++)
	{
		payload[0]=5;
		memcpy(&payload[1], car_mis_payload[i], 16);
		payload[17]= car_mis_delay[i] & 0xff;
		payload[18]= (car_mis_delay[i] >> 8) & 0xff;
		payload[19]= car_mis_smcheck[i] & 0xff;
		devicetemp_log(9,payload,20);
	}
	/* -----------------------------------------
		   6. MIXING 1
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	for(i=0;i<sample_mix_1_count;i++)
	{
		payload[0]=6;
		memcpy(&payload[1], samplemix_1[i], 16);
		payload[17]= mix_1_delay[i] & 0xff;
		payload[18]= (mix_1_delay[i] >> 8) & 0xff;
		payload[19]= mix_1_smpack[i] & 0xff;

		devicetemp_log(9,payload,20);
	}
	/* -----------------------------------------
		   7. OPTICAL CHARACTER
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	payload[0]=7;
	payload[1] = optical_max_value & 0xff;
	payload[2] = (optical_max_value >> 8) & 0xff;
	payload[3] = optical_delay;
	payload[4] = optical_smpack & 0xff;
	devicetemp_log(9,payload,5);
	/* -----------------------------------------
		   8. MIXING 2
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	for(i=0;i<sample_mix_2_count;i++)
	{
		payload[0]=8;
		memcpy(&payload[1], samplemix_2[i], 16);
		payload[17]= mix_2_delay[i] & 0xff;
		payload[18]= (mix_2_delay[i] >> 8) & 0xff;
		payload[19]= mix_2_smpack[i] & 0xff;

		devicetemp_log(9,payload,20);
	}
	/* -----------------------------------------
	   	   9. SAMPLE LOADING
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	payload[0]=9;
	memcpy(&payload[1], paylod_packet, 16);
	payload[17]= sample_delay & 0xff;
	payload[18]= (sample_delay >> 8) & 0xff;
	payload[19]= sample_1_smpack & 0xff;

	devicetemp_log(9,payload,20);
	/* -----------------------------------------
		   10. CARTRIDGE RELEASE
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	for(i=0;i<cart_release_count;i++)
	{
		payload[0]=10;
		memcpy(&payload[1], cart_release[i], 16);
		payload[17]= cart_release_delay[i] & 0xff;
		payload[18]= (cart_release_delay[i] >> 8) & 0xff;
		payload[19]= cart_release_smpack[i] & 0xff;

		devicetemp_log(9,payload,20);
	}

	/* -----------------------------------------
		   11. FINAL RESULT
	----------------------------------------- */
	memset(payload,0,sizeof(payload));
	union {
		float convf;
		uint8_t u[4];
	} value;
	value.convf= cutoff_value;
	payload[0]=11;
	payload[1] = value.u[0];
	payload[2] = value.u[1];
	payload[3] = value.u[2];
	payload[4] = value.u[3];
	payload[5] = final_delay;
	payload[6] = final_method & 0xff;
	devicetemp_log(9,payload,7);
}

/*
 * @brief Log one Firmware Information event (0x0A).
 *
 * byte 0: bit0 = 0 first bootup / 1 fw update, bit1 = 0 ESP32 / 1 STM32,
 *         bit2 = 1 if the update came via BLE, bits 3-7 = 0.
 * byte 1..63: firmware name, ASCII (no terminator).
 */
static void log_firmware_info_one(const char *key, const char *name, bool is_stm32,
								  bool first_boot, bool via_ble)
{
	uint8_t payload[64] = {0};
	size_t n;

	if(name == NULL || name[0] == '\0')
		return;			/* name not known (e.g. no STM32 reply) */

	nvs_fw_cmp_t cmp = nvs_fw_name_check(key, name);
	if(!first_boot && cmp == NVS_FW_SAME)
		return;			/* nothing changed since the last boot */

	payload[0] = (first_boot ? 0 : 1) | (is_stm32 ? 2 : 0) | ((!first_boot && via_ble) ? 4 : 0);
	n = strnlen(name, 63);
	memcpy(&payload[1], name, n);
	devicetemp_log(10, payload, (uint16_t)(1 + n));
}

/*
 * @brief Log the ESP32 and STM32 firmware names once per boot when it is the
 *        first bootup, or when either name differs from the previous boot.
 *        Always consumes the "updated via BLE" flag so it can't go stale.
 */
static void log_firmware_info(bool first_boot)
{
	uint8_t ble = nvs_take_fw_ble();
	log_firmware_info_one("fw_esp", FW_NAME, false, first_boot, (ble & NVS_FW_BLE_ESP32) != 0);
	log_firmware_info_one("fw_stm", event_flags.st_fw_version, true, first_boot, (ble & NVS_FW_BLE_STM32) != 0);
}

/*
 * @brief This will boot stm32 in bootloader mode.
 * @return None
 */
void stm32_bootloadermode()
{
	gpio_set_level(OPT_BRD_PWR_EN, 0);
	ESP_STM_GPIO_OUTPUT();
	printf("stm32 ota available\n");
	gpio_set_level(ESP_STM_GPIO,0);
	vTaskDelay(500/portTICK_PERIOD_MS);
	gpio_set_level(OPT_BRD_PWR_EN, 1);
	vTaskDelay(300/portTICK_PERIOD_MS);
}

/*
 * @brief This will boot stm32 in Application mode.
 * @return None
 */
void stm32_appmode()
{
	ESP_STM_GPIO_INPUT();
	gpio_set_level(ESP_STM_GPIO,0);
	gpio_set_level(OPT_BRD_PWR_EN, 0);
	vTaskDelay(300/portTICK_PERIOD_MS);
	gpio_set_level(OPT_BRD_PWR_EN, 1);
	vTaskDelay(300/portTICK_PERIOD_MS);
}

/*
 * @brief  Getting device id.
 * @return None
 */
void get_mac()
{
	 char temp[20]="";
	 unsigned char mac_base[6] = {0};
	 esp_efuse_mac_get_default(mac_base);
	 esp_read_mac(mac_base, ESP_MAC_WIFI_STA);
	 sprintf(temp,"%02x%02x%02x",mac_base[3],mac_base[4],mac_base[5]);
	 printf("hex = %s\n",temp);
	 sscanf(temp,"%x",&deviceid_data);
	 sprintf(device_srno,"#%08d",deviceid_data);
	 printf("%s\n",device_srno);
}

/*
 * @brief This will shutdown the Device.
 * @return None
 */
void shutdown(){

	event_flags.sound_enable=0;
	ledc_set_duty(LEDC_MODE, LEDC_CHANNEL,LEDC_DUTY_OFF);
	ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
	if(event_flags.tempfileopen==1)
	{
		close_templog();
	}
	append_devicelog();
//	vTaskDelay(200/portTICK_PERIOD_MS);
	gpio_set_level(STM6600_PS_HOLD, 0);
}

/*
 * @brief This will update the clock at every minute, decide long press up down and ok button and shut down device after inactivity time
 * @return None
 */
void UpdateandCheck()
{
	static uint64_t timer_c=0;
	 /* -------------------------------------------------
	  * Allow input & updates when not in shutdown/error
	  * ------------------------------------------------- */
	if((event_flags.shutdown_screen_active==0 && event_flags.Fatal_error==0 && event_flags.Poweron_self_test==0 )||(event_flags.shutdown_screen_active==0 && event_flags.shutdown_count>=300 ))
	{
		/* -------------------------------------------------
		 * Capacitive button long-press (shutdown)
		 * ------------------------------------------------- */
		if(gpio_get_level(STM6600_CAPSENSE_INTERRUPT_PIN)== 0)
		{
			if(esp_timer_get_time()/1000000-press_time >=3 && press_time!=0)
			{
				if(event_flags.machine_currentstate==1 ||event_flags.machine_currentstate==3 || event_flags.machine_currentstate==4)
				{
					event_flags.Longpress_shutdown=1;
				}
				button_flags.cap_int = 0;
			}
		}
		 /* -------------------------------------------------
		  * File vault scroll down
		  * ------------------------------------------------- */
		if(gpio_get_level(DOWN_BUTTON)== 0 && esp_timer_get_time()/1000-press_time_filevault >= 1000 && event_flags.machine_currentstate ==4)
		{
			button_flags.scroll_down = 1;
			press_time_filevault=esp_timer_get_time()/1000;
		}
		else
		{
			button_flags.scroll_down =0;
		}
		 /* -------------------------------------------------
		  * File vault scroll up
		  * ------------------------------------------------- */
		if(gpio_get_level(UP_BUTTON)== 0 && esp_timer_get_time()/1000-press_time_filevault >= 1000 && event_flags.machine_currentstate ==4)
		{
			button_flags.scroll_up =1;
			press_time_filevault = esp_timer_get_time()/1000;
		}
		else
		{
			button_flags.scroll_up =0;
		}
		/* -------------------------------------------------
		 * Battery update
		 * ------------------------------------------------- */
		if(update_battery && (event_flags.machine_currentstate>=1 || event_flags.cartridge_screen_active))
		{
			Input_ChargingVoltage();
			vTaskDelay(500/portTICK_PERIOD_MS);
			Input_ChargingVoltage();
			vTaskDelay(500/portTICK_PERIOD_MS);
			Input_ChargingVoltage();
			updatetimeon_Display();
			uint8_t data = ((battery_per/5)<< 2) | (Battery_CHG << 7) ;
			if(event_flags.tempfileopen)
				devicetemp_log(7,&data,1);
			update_battery=0;
		}
		/* -------------------------------------------------
		 * Periodic time / battery tasks
		 * ------------------------------------------------- */
		if((((esp_timer_get_time()/1000000)-timer_c>59 ||Set_time_command)) && event_flags.Poweron_self_test==0)
		{
			if(event_flags.machine_currentstate==2)
			{
				if(event_flags.timerstart==0)
				{
					get_time_esp32();
					timer_c=esp_timer_get_time()/1000000;
				}
			}
			else
			{
				printf("123..\n");
				Output_BatteryVoltage();
				nvs_store_battery(battery_per);
				get_time_esp32();
				timer_c=esp_timer_get_time()/1000000;
				Output_BatteryCurrent();
				battery_fault();
				Input_ChargingVoltage();
				Set_time_command=0;
			}
		}
		/* -------------------------------------------------
		 * Shutdown handling
		 * ------------------------------------------------- */
		if(event_flags.shutdown_count>=300)
		{
			uint8_t payload=0;

			Count_clear=0;
			retrycount=0;
			event_flags.commmand_timeouton=0;

			printf("enter shutdown..\n");
			/* Cartridge cleanup before shutdown */
			if(event_flags.cartridge_screen_active && run_test_log==0)
			{
				if(log_last_cartridge==0)
				{
					cartridge_present();
					vTaskDelay(1600/portTICK_PERIOD_MS);
					event_flags.commmand_timeouton=0;
//					transitionToState(machine,stateidle);
//					return;
				}
				else
				{
					log_last_cartridge=0;
				}
			}
			if(event_flags.tempfileopen==0)
			{
				open_templog();
			}
			printf("enter shutdown..\n");
			/* Log shutdown stage */
			if(event_flags.shutdown_count>=350 && event_flags.shutdown_count<369)
			{
				payload=1;
				devicetemp_log(15,&payload,1);
			}
			else if(event_flags.shutdown_count>=370)
			{
				payload=2;
				devicetemp_log(15,&payload,1);
			}
			else
			{
				payload=3;
				devicetemp_log(15,&payload,1);

			}

			event_flags.bootup_event=0;
			poweroff_screen=0;

			/* Charging mode shutdown */
			if(Battery_CHG==1 ||Input_Voltage>4.5)
			{

				event_flags.cartridge_screen_active=0;
				event_flags.cartridge_remove =0;
				charging_enable();
				if(event_flags.tempfileopen)
				{
					close_templog();
				}
				if(run_test_log)
				{
					run_test_log=0;
					fileclose_full_data();
				}
				transitionToState(machine,stateidle);
				event_flags.shutdown_screen_active=1;
//				vTaskDelay(100/portTICK_PERIOD_MS);
				button_flags.cap_int=0;
				event_flags.shutdown_count=0;

			}
			else
			{
				if(run_test_log)
				{
					run_test_log=0;
					fileclose_full_data();
				}
				cleardisplay();
				vTaskDelay(250/portTICK_PERIOD_MS);
				shutdown();
			}
		}
	}
}

/* ---------------------------------------------------------------------------
 * Low-battery / unplugged fast shutdown
 * ---------------------------------------------------------------------------
 * With the battery below the boot threshold and no charger, the unplugged
 * screen could stay up for ~60 s. If battery_init() fails (battery controller
 * not answering on I2C) Poweron_self_test is set, and the main loop's self-test
 * branch (which only exits via a button press or shutdown_count>=60) comes
 * before the battery_per<10 shutdown, so the low-battery shutdown was never
 * reached. low_battery_shutdown_check() powers the device off a few seconds
 * after the unplugged screen appears, whatever Poweron_self_test says.
 */
#define LOWBATT_SHUTDOWN_MS   3000   /* unplugged screen is shown this long, then power off */

/*
 * @brief Power the device off LOWBATT_SHUTDOWN_MS after the unplugged screen
 *        appears if there is still no charger. Covers both a responding
 *        controller reporting <10% and a controller that never answered (battery
 *        level unknown), and takes priority over the Poweron_self_test /
 *        Fatal_error 60 s wait. Plugging in a charger cancels it.
 */
static void low_battery_shutdown_check(void)
{
	static TickType_t t_start = 0;

	bool low = event_flags.unplugged_screen &&
	           Battery_CHG == 0 &&
	           Input_Voltage < (float)4.0 &&
	           (!Battery_Controller_Present || battery_per < 10);

	if(!low)
	{
		t_start = 0;
		return;
	}

	if(t_start == 0)
	{
		t_start = xTaskGetTickCount();
		if(t_start == 0) t_start = 1;
		return;
	}

	if((xTaskGetTickCount() - t_start) >= pdMS_TO_TICKS(LOWBATT_SHUTDOWN_MS))
	{
		printf("low battery, no charger: shutting down\n");
		shutdown();
	}
}

/*
 * @brief This will Idle Function run under shutdown screen
 * @return None
 */
void idleFunc()
{
	static uint8_t wait_count=0;
	static uint64_t last_time_ms = 0;
	uint64_t current_time_ms = esp_timer_get_time() / 1000;

	// Execute once initialization
	if(machine->executeOnce)
	{
		event_flags.machine_currentstate=0;
	}

	/* ---------------- Device Wake-Up Logic ---------------- */
	if(Battery_CHG==1 || Input_Voltage >= (float) 4.0)
	{
		if(event_flags.Device_turn==1 && button_flags.cap_int==1)
		{
			printf("wake_updevice\n");

			event_flags.Poweron_self_test=0;
			Power_On_Check();

			event_flags.Device_turn=0;
			event_flags.wakeup=1;

			if(event_flags.cartridge_screen_active==0 && event_flags.RTC_Invalid==0)
				transitionToState(machine,statemainscreen);

			event_flags.shutdown_screen_active=0;
			event_flags.unplugged_screen=0;
			press_time=0;
			button_flags.cap_int =0;
			idlestate=0;

			return;
		}
	}

	/* ---------------- Periodic Battery & Charging Updates ----------------
	 * Skipped when no ACT2861 battery-controller IC was detected at boot (e.g. bare
	 * bench USB-UART programming setup with no battery-controller circuit attached).
	 * Behavior when the controller is present (normal device) is unchanged. */
	if(Battery_Controller_Present && current_time_ms-last_time_ms >10000)
	{

		Input_ChargingVoltage();
		Output_BatteryCurrent();
		vTaskDelay(50/portTICK_PERIOD_MS);

		Output_BatteryVoltage();
		vTaskDelay(50/portTICK_PERIOD_MS);

		nvs_store_battery(battery_per);
		vTaskDelay(50/portTICK_PERIOD_MS);

		update_charging();
		vTaskDelay(50/portTICK_PERIOD_MS);

		last_time_ms=current_time_ms;

	}

    /* ---------------- Low Battery Shutdown Handling ----------------
     * Skipped when no ACT2861 battery-controller IC was detected at boot, since
     * battery_per/Battery_CHG are meaningless without it (would otherwise read as
     * perpetually low and trigger a spurious shutdown mid file-transfer). */
	if(Battery_Controller_Present && battery_per<=15 && Battery_CHG==0)
	{
		wait_count++;
		vTaskDelay(800/portTICK_PERIOD_MS);

		if(wait_count>=5 && Battery_CHG==0)
		{
			shutdown();
		}
		else
		{
			printf("charge connected\n");
		}
	}

	/* ---------------- Post-Wakeup Input Update ---------------- */
	if(event_flags.wakeup==1 && event_flags.Device_turn==0)
	{
		event_flags.wakeup=0;
		Input_ChargingVoltage();
	}

	/* ---------------- Idle-State Shutdown ----------------
	 * Skipped when no ACT2861 battery-controller IC was detected at boot: without it,
	 * Input_ChargingVoltage() can never succeed, so Input_Voltage stays at its default of
	 * 0.0 -- meaning "Input_Voltage <= 4.8" is unconditionally true and this used to call
	 * shutdown() on every idle tick on bench USB-UART hardware (no battery-controller
	 * circuit attached), which crashes in append_devicelog() (NULL FILE* from a
	 * temp_devicelog.txt that a pure file-transfer session never creates -- see the
	 * NULL-guard added there too). Case-1 (battery present) behavior is unchanged. */
	if(Battery_Controller_Present && idlestate && Battery_CHG==0 )
	{
		Input_ChargingVoltage();
		if(Input_Voltage <= (float)4.8)
		{
		vTaskDelay(250/portTICK_PERIOD_MS);
		shutdown();
		}
		vTaskDelay(100/portTICK_PERIOD_MS);
	}
}

/*
 * @brief This will Cartridge present at bootup and wait untill its remove ore device get shutdown
 * @return None
 */
void cartridgeFunc()
{
	static bool cart_motor_event = false;
	static bool cartridge_release = false;
	static bool car_rel_motor = false;
	static bool cart_motor_calibration = false;
	static uint8_t i = 0, pending = 0;

	if(machine->executeOnce)
	{
		// Initialize all flags and counters
		cart_motor_event=0;cartridge_release=0;car_rel_motor=0;cart_motor_calibration=0;
		i=0;
		pending=0;
		Count_clear=1;
	}
	if (event_flags.cartridge_screen_active != 1)
	        return; // Exit early if cartridge screen inactive

	/* ---------------- Cartridge Release Motor Sequence ---------------- */
	if(car_rel_motor)
	{
		if(i<cart_release_count && pending==0)
		{
			pending=1;
			clean_struct();
			motor_full(cart_release[i]);
			motor_full_err=0;
			i++;
		}
		if(pending==1)
		{
			if(Event_data.ACK==1 && Event_data.pending ==0 && motor_full_err!=0)
			{
				event_flags.commmand_timeouton=0;
				printf("motor_full_err =%d car_mis =%d \n",motor_full_err,cart_release_smpack[i-1]);
				if(motor_full_err==cart_release_smpack[i-1])
				{
					pending=0;
					vTaskDelay(cart_release_delay[i-1]*1000/portTICK_PERIOD_MS);
					if(i==3)
					{
						i=0;
						car_rel_motor=0;
						cart_motor_calibration=1;
					}
				}
				else
				{
					pending=0;
					i=0;
					runtime_error();
					event_flags.Poweron_self_test=1;
					nvs_set_motor_error(1);
				}
			}
		}
	  }
	 /* ---------------- Motor homing/calibration sequence ---------------- */
	  else if(cart_motor_calibration)
	  {
		  if(i<6 && pending==0)
		  {
		  		clean_struct();
		  		motor_full(motor_home[i]);
		  		i++;
		  		pending=1;
		  		motor_full_err=0;
		  	}
		  	if(pending==1)
		  	{
		  		if(Event_data.ACK==1 && Event_data.pending ==0 && motor_full_err!=0)
		  		{
		  			printf("motor_err =%d\n",motor_full_err);
		  			event_flags.commmand_timeouton=0;
		  			if(motor_full_err == m_smpack[i-1])
		  			{
		  				vTaskDelay((m_delay[i-1])*1200/portTICK_PERIOD_MS);
		  				pending=0;
		  				if(i==6)
		  				{
		  					i=0;
		  					cart_motor_calibration=0;
		  					event_flags.shutdown_count =0;
		  					lcdDrawFillRect(&dev, 0, 130, 320, 240, ST7789_COLOR_WHITE);
		  					displayStringBold(&dev,90,138 ,"Remove Cartridge & ",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		  					displayStringBold(&dev,110,158 ,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//		  					vTaskDelay(500/portTICK_PERIOD_MS);
		  				}
		  			}
		  			else
		  			{
		  				i=0;
		  				pending=0;
		  				runtime_error();
		  				event_flags.Poweron_self_test=1;
		  				nvs_set_motor_error(1);
		  			}
		  			event_flags.commmand_timeouton=0;
		  		}
		  	}
//		  	return ;
	  }
    /* ---------------- Button Handling ---------------- */
	  else if(button_flags.up_int || button_flags.down_int || button_flags.cap_int || button_flags.right_int || button_flags.left_int)
	  {
		  button_flags.up_int=0;
		  button_flags.down_int=0;
		  button_flags.right_int=0;
		  button_flags.left_int = 0;

		  if(cartridge_release && button_flags.cap_int && cart_motor_event==0 )
		  {
			  i=0;
			  button_flags.cap_int=0;
			  car_rel_motor=1;
			  event_flags.shutdown_count =0;
			  cart_motor_event=1;
			  lcdDrawFillRect(&dev, 0, 130, 320, 240, ST7789_COLOR_WHITE);
			  displayStringBold(&dev, 40, 138, "Cartridge Release in Progress", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
			  displayStringRegular(&dev,100,165,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			  return ;
		  }
		  else
		  {
			  button_flags.cap_int=0;
		  }
	  }
	  else
	  {
		  clean_struct();
		  cartridge_present();
		  vTaskDelay(1500/portTICK_PERIOD_MS);
		  if(Event_data.ACK == 1 && Event_data.cartridge == 1)
		  {
			  event_flags.commmand_timeouton=0;
			  event_flags.cartridge_screen_active =1;
			  //					remove_cartridge();
		  }
		  else
		  {
			  event_flags.commmand_timeouton=0;
			  event_flags.cartridge_screen_active =0;
			  event_flags.cartridge_remove=0;
			  event_flags.shutdown_count =0;
			  cartridge_release=1;
			  Count_clear=0;
			  event_flags.timerstart=0;
			  i=0;
			  if(event_flags.RTC_Invalid)
			  {
				  transitionToState(machine,stateSetting);
			  }
			  else
				  transitionToState(machine,statemainscreen);

			  event_flags.shutdown_count =0;
		  }
		  if(event_flags.shutdown_count>=59 && event_flags.shutdown_count<=61 && cartridge_release==0)
		  {
			  event_flags.timerstart=0;
			  vTaskDelay(100/portTICK_PERIOD_MS);
			  lcdDrawFillRect(&dev, 0, 130, 320, 240, ST7789_COLOR_WHITE);
			  displayStringBold(&dev, 60, 138, "Please Remove Cartridge ", ST7789_COLOR_BLACK, ST7789_COLOR_WHITE);
			  displayStringRegular(&dev,5,163,"Click Release if Cartridge Can't be Removed",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
			  displayPNG1(&dev, "/fatfs/release.png", LCD_HEIGHT, LCD_WIDTH, 120, 194);
			  event_flags.shutdown_count=0;
			  cartridge_release=1;
			  i=0;
		  }
		  if(event_flags.shutdown_count>=240 && poweroff_screen ==0)
		  {
			  shutdown_screen_appear_cartridge();
			  poweroff_screen=1;
			  cart_motor_event=0;
			  cartridge_release=0;
			  Count_clear=1;
			  event_flags.cartridge_remove=0;
			  log_last_cartridge=0;
		  }
		  if((poweroff_screen && button_flags.cap_int == 1))
		  {
			  button_flags.cap_int=0;
			  poweroff_screen =0;
			  vTaskDelay(10/portTICK_PERIOD_MS);
			  Count_clear=0;
			  event_flags.shutdown_count=350;
			  cartridge_release=0;
			  idlestate=0;
			  button_flags.cap_int =0;
		  }
	  }
}

/*
 * @brief This will execute the mainscreen function and added in the statemachine list
 * @return None
 */
void mainScreen()
{
	lcdMainScreen();
}

/*
 * @brief This will execute the runtest function and added in the statemachine list
 * @return None
 */
void runTest()
{
	lcdRunTest();
}

/*
 * @brief This will execute the setting function and added in the statemachine list
 * @return None
 */
void setting()
{
	lcdSetting();
}

/*
 * @brief TThis will execute the filevault function and added in the statemachine list
 * @return None
 */
void filevault()
{
	lcdFilevault();
}

/*
 * @brief This Function used as task to turn On/Off on button press using buzz_on variable
 * @return None
 */
void buzzer_onoff()
{
	while(1)
	{
		if(event_flags.sound_enable|| event_flags.cartridge_screen_active || event_flags.cartridge_remove==1)
		{
			if(event_flags.buzz_on==1)
			{
				ledc_set_duty(0, LEDC_CHANNEL1, LEDC_DUTY_MED);
				ledc_update_duty(0, LEDC_CHANNEL1);
				vTaskDelay(150/portTICK_PERIOD_MS);
				ledc_set_duty(0, LEDC_CHANNEL1, 0);
				ledc_update_duty(0, LEDC_CHANNEL1);
				event_flags.buzz_on=0;
			}
		}
		vTaskDelay(10/portTICK_PERIOD_MS);
	}
}

/*
 * @brief This Function the event task for the UART 0 will use in the by pass mode
 * @return None
 */
static void uart_event_task(void *pvParameters)
{
	uart_event_t event;
	uint8_t rx_buffer[1024];
	static bool high_res_data=0;
	for(;;)
	{
		//Waiting for UART event.
		if(xQueueReceive(uart_rx0_queue, (void * )&event, (TickType_t)portMAX_DELAY))
		{
//			bzero(dtmp, RX_BUF_SIZE);
			switch(event.type)
			{
			//Event of UART receving data
			case UART_DATA:
				ESP_LOGD(TAG, "[UART DATA]: %d", event.size);
				uart_read_bytes(UART_NUM_0,rx_buffer, event.size, portMAX_DELAY);
//				printf("\n %x %d \n ",rx_buffer[0],event.size);
				uart_write_bytes(UART_NUM_1,rx_buffer, event.size);
				break;
			case UART_FIFO_OVF:
				ESP_LOGD(TAG, "hw fifo overflow");
				uart_flush_input(UART_NUM_0);
				xQueueReset(uart_rx0_queue);
				break;
			case UART_BUFFER_FULL:
				ESP_LOGD(TAG, "ring buffer full");
				uart_flush_input(UART_NUM_0);
				xQueueReset(uart_rx0_queue);
				break;
			case UART_BREAK:
				ESP_LOGD(TAG, "uart rx break");
				uart_flush_input(UART_NUM_0);
				xQueueReset(uart_rx0_queue);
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
//	free(dtmp);
//	dtmp = NULL;
	vTaskDelete(NULL);
}

/*
 * @brief This Function will make device run in by pass mode
 * @return None
 */
void switch_to_uart_raw_mode()
{
   printf("Switching to UART raw mode...\n");
   uart_driver_delete(CONFIG_ESP_CONSOLE_UART_NUM);
   ESP_ERROR_CHECK(esp_console_deinit());
   Bypass_mode=1;
   if(xConsoleTaskHandle != NULL)
   {
	   vTaskDelete(xConsoleTaskHandle);
   }
   const uart_config_t uart_config =
   	{
   			.baud_rate = 115200,
   			.data_bits = UART_DATA_8_BITS,
   			.parity = UART_PARITY_DISABLE,
   			.stop_bits = UART_STOP_BITS_1,
   			.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
   			.source_clk = UART_SCLK_DEFAULT,
   	};

   	uart_driver_install(UART_NUM_0, 2048 , 2048 , 20, &uart_rx0_queue, 0);
   	uart_param_config(UART_NUM_0, &uart_config);
//   	uart_set_pin(UART_NUM_0, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

   	xTaskCreate(uart_event_task, "uart_event_task", 8192, NULL, 10, NULL);
   printf("UART raw mode initialized.\n");
}

/*
 * @brief This Function will initialize console for the File
 * @return None
 */
static void initialize_console(void)
{
	/* Drain stdout before reconfiguring it */
	fflush(stdout);
	fsync(fileno(stdout));

	/* Disable buffering on stdin */
	setvbuf(stdin, NULL, _IONBF, 0);

	esp_vfs_dev_uart_port_set_rx_line_endings(CONFIG_ESP_CONSOLE_UART_NUM, ESP_LINE_ENDINGS_CR);
	esp_vfs_dev_uart_port_set_tx_line_endings(CONFIG_ESP_CONSOLE_UART_NUM, ESP_LINE_ENDINGS_CRLF);

	const uart_config_t uart_config =
	{
			.baud_rate = CONFIG_ESP_CONSOLE_UART_BAUDRATE,
			.data_bits = UART_DATA_8_BITS,
			.parity = UART_PARITY_DISABLE,
			.stop_bits = UART_STOP_BITS_1,
#if SOC_UART_SUPPORT_REF_TICK
			.source_clk = UART_SCLK_REF_TICK,
#elif SOC_UART_SUPPORT_XTAL_CLK
			.source_clk = UART_SCLK_XTAL,
#endif
	};

	ESP_ERROR_CHECK( uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM,
			2048, 0, 0, NULL, 0) );
	ESP_ERROR_CHECK( uart_param_config(CONFIG_ESP_CONSOLE_UART_NUM, &uart_config) );

	esp_vfs_dev_uart_use_driver(CONFIG_ESP_CONSOLE_UART_NUM);

	esp_console_config_t console_config =
	{
			.max_cmdline_args = 8,
			.max_cmdline_length = 256,
#if CONFIG_LOG_COLORS
			.hint_color = atoi(LOG_COLOR_CYAN)
#endif
	};
	ESP_ERROR_CHECK( esp_console_init(&console_config) );

	linenoiseSetMultiLine(1);

	linenoiseSetCompletionCallback(&esp_console_get_completion);
	linenoiseSetHintsCallback((linenoiseHintsCallback*) &esp_console_get_hint);

	linenoiseHistorySetMaxLen(100);

	linenoiseSetMaxLineLen(console_config.max_cmdline_length);

	linenoiseAllowEmpty(false);

	gpio_install_isr_service(ESP_INTR_FLAG_DEFAULT);
}
/*
 * @brief This Function used as task to communicate over UART on terminal
 * @return None
 */
// Maps esp_reset_reason() to a short human-readable tag. Printed at every boot (see below)
// so a watchdog/panic/brownout reboot that happens mid file-transfer (device silently
// restarts while the PC keeps streaming frame bytes at the fresh console) is immediately
// visible in the console trace instead of looking like an unexplained protocol desync.
static const char* reset_reason_str(esp_reset_reason_t reason)
{
	switch (reason)
	{
	case ESP_RST_POWERON:   return "POWERON (normal power-up)";
	case ESP_RST_EXT:       return "EXT (external pin reset)";
	case ESP_RST_SW:        return "SW (esp_restart() called)";
	case ESP_RST_PANIC:     return "PANIC (unhandled exception/panic)";
	case ESP_RST_INT_WDT:   return "INT_WDT (interrupt watchdog -- tick ISR starved)";
	case ESP_RST_TASK_WDT:  return "TASK_WDT (task watchdog)";
	case ESP_RST_WDT:       return "WDT (other watchdog)";
	case ESP_RST_BROWNOUT:  return "BROWNOUT (supply voltage dip)";
	case ESP_RST_SDIO:      return "SDIO";
	default:                return "UNKNOWN";
	}
}

void xaliva_cli_task( void * pvParameters )
{

	const char* prompt = LOG_COLOR_I PROMPT_STR "> " LOG_RESET_COLOR;

	printf("\nBOOT: reset_reason=%s\n", reset_reason_str(esp_reset_reason()));

	printf("\n"
			"******************************* XALIVA ***********************************\n"
			"*                                                                        *\n"
			"*  Type 'help' to get the list of commands.                              *\n"
			"*                                                                        *\n"
			"*  Use UP/DOWN arrows to navigate through command history.               *\n"
			"*                                                                        *\n"
			"*  Press TAB when typing command name to auto-complete.                  *\n"
			"*                                                                        *\n"
			"*  Press Ctrl+C will terminate the XALIVA console environment.           *\n"
			"*                                                                        *\n"
			"**************************************************************************\n");

	int probe_status = linenoiseProbe();
	if (probe_status)
	{ /* zero indicates success */
		printf("\n"
				"Your terminal application does not support escape sequences.\n"
				"Line editing and history features are disabled.\n"
				"On Windows, try using Putty instead.\n");
		linenoiseSetDumbMode(1);
#if CONFIG_LOG_COLORS
		prompt = PROMPT_STR "> ";
#endif
	}

	while(1)
	{
//		buzzer_onoff();
		char* line = linenoise(prompt);
		if (line != NULL)
		{
			if (strlen(line) > 0)
			{
				linenoiseHistoryAdd(line);
			}
			int ret;
			esp_err_t err = esp_console_run(line, &ret);
			if (err == ESP_ERR_NOT_FOUND)
			{
				printf("Unrecognized command\n");
			}
			else if (err == ESP_ERR_INVALID_ARG)
			{
				// command was empty
			}
			else if (err == ESP_OK && ret != ESP_OK)
			{
				printf("Command returned non-zero error code: 0x%x (%s)\n", ret, esp_err_to_name(ret));
			}
			else if (err != ESP_OK)
			{
				printf("Internal error: %s\n", esp_err_to_name(err));
			}
			linenoiseFree(line);
		}
	}
	ESP_LOGE("Console", "Error or end-of-input, terminating console");
	esp_console_deinit();
}

/*
 * @brief ISR function to receive GPIO interrupt
 * */
static void IRAM_ATTR external_gpio_isr_handler(void *  arg)
{
	if(Count_clear == 0)
	{
		event_flags.shutdown_count=0;
	}
	uint32_t gpio_num = (uint32_t) arg;
	if(gpio_num == STM6600_CAPSENSE_INTERRUPT_PIN)
	{
		if(gpio_get_level(gpio_num)== 1)
		{
			if(event_flags.Longpress_shutdown==1 && press_time!=0)
			{
				button_flags.cap_int = 0;
//				press_time=0;
			}
			else
			{
//				press_time=0;
				button_flags.cap_int = 1;
			}
			press_time=0;
		}
		if(gpio_get_level(gpio_num)== 0)
		{
			press_time=esp_timer_get_time()/1000000;
		}
	}
	if(gpio_num == LEFT_BUTTON && gpio_get_level(LEFT_BUTTON)== 1)
	{
		press_time=0;
		button_flags.left_int = 1;//right_int = 1;
	}
	if(gpio_num == DOWN_BUTTON )
	{
		if(gpio_get_level(DOWN_BUTTON)== 1)
		{
			press_time_filevault=0;
			press_time=0;
			button_flags.down_int = 1;
		}
		if(gpio_get_level(DOWN_BUTTON)== 0)
		{
			press_time_filevault=esp_timer_get_time()/1000;
		}
		//r	ight_int = 1;
	}
	if(gpio_num == RIGHT_BUTTON && gpio_get_level(RIGHT_BUTTON)== 1)
	{
		press_time=0;
		button_flags.right_int = 1;//right_int = 1;
	}
	if(gpio_num == UP_BUTTON)
	{
		if(gpio_get_level(UP_BUTTON)== 1)
		{
			press_time_filevault=0;
			press_time=0;
			button_flags.up_int = 1;
		}
		if(gpio_get_level(UP_BUTTON)== 0)
		{
			press_time_filevault=esp_timer_get_time()/1000;
		}
	}
	if(gpio_get_level(gpio_num)== 0 && event_flags.buzz_on==0 && gpio_num != BATTERY_CHARGING_EN && gpio_num !=BATTERY_INTERRUPT_PIN )
	{
		event_flags.buzz_on=1;
//		event_flags.shutdown_count=0;
	}
	if(gpio_get_level(BATTERY_CHARGING_EN)== 1 && gpio_num == BATTERY_CHARGING_EN)
	{
		Battery_CHG=0;//up_int = 1;
		event_flags.Device_turn=0;
		idlestate=1;
		//			shutdown_count=300;
		event_flags.wakeup=1;
		update_battery=1;
	}
	if(gpio_get_level(BATTERY_CHARGING_EN)== 0 && gpio_num == BATTERY_CHARGING_EN)
	{
		Battery_CHG=1;
		update_battery=1;
	}
}

/*
 * @brief This Function define GPIO in output mode
 * @return None
 */
void gpio_output_init()
{
	gpio_config_t io_conf;
	io_conf.intr_type = GPIO_INTR_DISABLE;          // disable interrupt
	io_conf.mode = GPIO_MODE_OUTPUT;                // set as output mode
	io_conf.pin_bit_mask = GPIO_OUTPUT_PIN_SEL;     // bit mask of the pins that you want to set
	io_conf.pull_down_en = 0;                       // disable pull-down mode
	io_conf.pull_up_en = 0;                         // disable pull-up mode
	gpio_config(&io_conf);        // configure GPIO with the given settings

	esp_rom_gpio_pad_select_gpio(OPT_BRD_PWR_EN);
	esp_rom_gpio_pad_select_gpio(STM6600_PS_HOLD);
//	esp_rom_gpio_pad_select_gpio(LEDC_OUTPUT_IO_BUZZ);

	gpio_reset_pin(OPT_BRD_PWR_EN);
	gpio_reset_pin(STM6600_PS_HOLD);

	gpio_set_direction(OPT_BRD_PWR_EN, GPIO_MODE_OUTPUT);
	gpio_set_direction(STM6600_PS_HOLD, GPIO_MODE_OUTPUT);
	gpio_set_direction(BATTERY_SHIPM_PIN, GPIO_MODE_OUTPUT);
//	gpio_set_direction(LEDC_OUTPUT_IO_BUZZ, GPIO_MODE_OUTPUT);


	gpio_set_level(STM6600_PS_HOLD, 1);
	gpio_set_level(OPT_BRD_PWR_EN, 1);
	gpio_set_level(BATTERY_SHIPM_PIN,0);
//	gpio_set_level(LEDC_OUTPUT_IO_BUZZ,0);
}

/*
 * @brief This Function define GPIO in Input mode
 * @return None
 */
void gpio_init()
{

	gpio_config_t io_conf1 = {};
	io_conf1.intr_type = GPIO_INTR_ANYEDGE;
	io_conf1.pin_bit_mask = GPIO_INPUT_PIN_SEL;//1ULL << STM6600_CAPSENSE_INTERRUPT_PIN ;
	io_conf1.mode = GPIO_MODE_INPUT;
	io_conf1.pull_up_en = 1;
	gpio_config(&io_conf1);

	gpio_isr_handler_add(STM6600_CAPSENSE_INTERRUPT_PIN, external_gpio_isr_handler, (void*) STM6600_CAPSENSE_INTERRUPT_PIN);
	gpio_isr_handler_add(LEFT_BUTTON, external_gpio_isr_handler, (void*) LEFT_BUTTON);
	gpio_isr_handler_add(DOWN_BUTTON, external_gpio_isr_handler, (void*) DOWN_BUTTON);
	gpio_isr_handler_add(RIGHT_BUTTON, external_gpio_isr_handler, (void*) RIGHT_BUTTON);
	gpio_isr_handler_add(UP_BUTTON, external_gpio_isr_handler, (void*) UP_BUTTON);
	gpio_isr_handler_add(BATTERY_INTERRUPT_PIN, external_gpio_isr_handler, (void*) BATTERY_INTERRUPT_PIN);
	gpio_isr_handler_add(BATTERY_CHARGING_EN, external_gpio_isr_handler, (void*) BATTERY_CHARGING_EN);

}
/*
 * adding the function into finite state machine
 */
/**
 * @brief Reset all test-sequence state variables to their initial values.
 *
 * Call this whenever a test is aborted or an unrecoverable error occurs so
 * the next test starts from a clean state.  These variables were previously
 * 'static' inside their respective functions and could not be reset externally.
 */
void reset_test_state(void)
{
	/* motor_calibration */
	mc_step = 0;  mc_pending = 0;

	/* wait_for_cartridge */
	wfc_cancel_select = false;  wfc_execute_once = false;

	/* cartridge_locking */
	cl_lock_start = false;  cl_state = false;  cl_fatal_error = 0;

	/* cartridge_misalign */
	cm_state = false;  cm_step = 0;  cm_pending = 0;

	/* Sample_mixing_1 */
	sm1_step = 0;  sm1_pending = 0;

	/* optical_characterize */
	oc_default_optical = 4096;  oc_pending = false;  oc_first_reading_done = false;

	/* sample_mixing_2 */
	sm2_step = 0;  sm2_pending = 0;

	/* Sample_loading */
	sl_step = 0;  sl_pending = 0;  sl_hi_rez = 0;

	/* cartridge_release_state */
	cr_step = 0;  cr_pending = 0;

	/* Final_result */
	fr_wait_ok = 0;  fr_absorption = 0.0f;
	memset(fr_result, 0, sizeof(fr_result));
	fr_state = false;  fr_shutdown_ok = false;
	fr_home_ok = false;  fr_shutdown_screen = false;
}

void Statemachine_Init()
{
	machine = createStateMachine();
	statemainscreen = addState(machine,&mainScreen);
	stateRuntest = addState(machine,&runTest);
	stateSetting = addState(machine,&setting);
	stateFilevault= addState(machine,&filevault);
	stateidle=addState(machine,idleFunc);
	statecartridge=addState(machine,cartridgeFunc);
	transitionToState(machine,statemainscreen);
}
/*
 * @brief Power On check function to check the peripheral
 */
static void Power_On_Check(void)
{
	int8_t err=0;
	uint8_t err_bit=0;


	 /* -------------------- NVS & TEMP LOG INIT -------------------- */
	getnvsstatus();

    if (!event_flags.tempfileopen)
    {
        open_templog();
    }

    /* -------------------- FATAL ERROR HANDLING -------------------- */
	if(event_flags.Fatal_error==1 || event_flags.postfail_count>=5)
	{
		fatal_errror();
		event_flags.Fatal_error=1;
		if(event_flags.bootup_event==0)
		{
			uint8_t payload[10]={0};
			log_bootupstatus.battery_percentage=battery_per;
			log_bootupstatus.charging_status=Battery_CHG;

			memcpy(payload,&log_bootupstatus,sizeof(logging_status));
			devicetemp_log(1,payload,10);
			event_flags.bootup_event=1;
		}
		return;
	}

	/* -------------------- POWER ON SELF TEST FAILURE -------------------- */

	if(event_flags.Poweron_self_test)
	{
		nvs_set_post_fail_count();
		printf("power_self_test fail..\n");
		event_flags.Poweron_self_test=1;
		selftest_fail();
		devicetemp_log(2,&err_bit,1);
		button_flags.cap_int=0;
		event_flags.shutdown_screen_active=0;
		return;
	}
	/* -------------------- BOOT SCREEN -------------------- */
	bootscreen();
	/*
	 * Create the bootup log entry if it is not created
	 */
	if(event_flags.bootup_event==0)
	{
		uint8_t payload[10]={0};
		log_bootupstatus.battery_percentage=battery_per;
		log_bootupstatus.charging_status=Battery_CHG;
		memcpy(payload,&log_bootupstatus,sizeof(logging_status));
		devicetemp_log(1,payload,10);
		event_flags.bootup_event=1;

	}

	/* -------------------- STM32 POST WAIT -------------------- */
	while(1)
	{
		static uint16_t wait_over=0;
		if(gpio_get_level(ESP_STM_GPIO)==0)
		{
			printf("waiting STM32 power up \n");
			wait_over=0;
			break;
		}else{
			vTaskDelay(100/portTICK_PERIOD_MS);
			wait_over++;
			if(wait_over%10 == 0)
			{
				printf("waiting for the STM32 POST Result \n");
			}
			if(wait_over>=30)
			{
				err_bit= 128;
				nvs_set_post_fail_count();
				printf("power_self_test fail..\n");
				event_flags.Poweron_self_test=1;
				selftest_fail();
				devicetemp_log(2,&err_bit,1);
				button_flags.cap_int=0;
				event_flags.shutdown_screen_active=0;
				return;
			}
		}
	}
	/* -------------------- RTC VALIDATION -------------------- */
	if(err_bit==0)
	{
		vTaskDelay(100/portTICK_PERIOD_MS);
		/* Discard anything already sitting in the UART1 RX path before we
		 * ask -- the STM32 doesn't reset when the ESP32 does, so a response
		 * (or retry) left over from whatever it was doing just before this
		 * boot could otherwise be mistaken for the Get_time reply we're
		 * about to wait on. */
		stm32_uart_flush_rx();
		clean_struct();
		g_get_time_reply_seen = false;
		stm32_get_time();
		while(1)
		{
			/* Decide from the RTC bit captured directly off the Get_time
			 * ACK reply frame (g_get_time_reply_* in stm_uart_comm.c), NOT
			 * from the shared Event_data struct: that is written field by
			 * field by the RX task and cleared by clean_struct() from this
			 * task, so a stale/partially-cleared RTC==0 && Status_data==5
			 * could be misread as "RTC invalid" even though the STM32
			 * reported RTC==1 in every reply. */
			if(g_get_time_reply_seen)
			{
				if(g_get_time_reply_rtc == 0)
				{
					event_flags.RTC_Invalid=1;
					printf("RTC_invalid\n");
				}
				else
				{
					printf("RTC_valid\n");
					event_flags.RTC_Invalid=0;
				}
				event_flags.commmand_timeouton=0;
				break;
			}
			checkcommaderror();
			if(event_flags.Poweron_self_test)
			{
				nvs_set_post_fail_count();
				printf("power_self_test fail..\n");
				event_flags.Poweron_self_test=1;
				selftest_fail();
				devicetemp_log(2,&err_bit,1);
				button_flags.cap_int=0;
				event_flags.shutdown_screen_active=0;
				return;

			}
		}
	}
	/* -------------------- HARDWARE CHECKS -------------------- */
	get_mac();

	if(battery_init() == -1)
	{
		err_bit= err_bit | 64;
		event_flags.Poweron_self_test=1;
	}
	printf("get parameter..\n");

	err = accel_check();
	if(err==-1)
	{
		err_bit = err_bit | 32;
		event_flags.Poweron_self_test=1;
	}

	get_version();

    /* -------------------- STM32 PARAMETER FETCH -------------------- */
	clean_struct();
	stm32_get_parameter();
	while(1)
	{
		if(Event_data.ACK==1)
		{
			event_flags.commmand_timeouton=0;
			break;
		}
		checkcommaderror();
		if(event_flags.Poweron_self_test)
		{
			nvs_set_post_fail_count();
			printf("power_self_test fail..\n");
			event_flags.Poweron_self_test=1;
			selftest_fail();
			devicetemp_log(2,&err_bit,1);
			button_flags.cap_int=0;
			event_flags.shutdown_screen_active=0;
			return;
		}
	}
	if(event_flags.stm32parameter==0)
	{
		printf("get parameter\n");
		nvs_set_stm32parameter(1);
		save_payload=1;

	}

	log_track_read();
	append_log();
//	Shutdown_timer_init();
	update_battery=0;
	clean_struct();
	stm32_getversion();
	while(1)
	{
		if(Event_data.ACK==1)
		{
			event_flags.commmand_timeouton=0;
			break;
		}
		checkcommaderror();
		if(event_flags.Poweron_self_test)
		{
			nvs_set_post_fail_count();
			printf("power_self_test fail..\n");
			event_flags.Poweron_self_test=1;
			selftest_fail();
			devicetemp_log(2,&err_bit,1);
			button_flags.cap_int=0;
			event_flags.shutdown_screen_active=0;
			return;
		}
	}
	err=read_config_file();
	/* "First bootup" = the same condition that writes the Payload Config logs. */
	bool fw_first_boot = save_payload;
	if(err==-1)
	{
		event_flags.Poweron_self_test=1;
		err_bit = err_bit | 16;
	}
	else
	{
		if(save_payload)
		{
			storePayloadtologfile();
			save_payload = false;
		}
	}
	log_firmware_info(fw_first_boot);
	if(log_bootupstatus.motor_error)
	{
		displayStringRegular(&dev,80,185,"Device is Recalibrating",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		displayStringRegular(&dev,120,205,"Please Wait",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
		int8_t ret = motor_error();
		if(ret==0)
		{
			log_bootupstatus.motor_error=0;
			nvs_set_motor_error(0);
		}
		else
		{
			err_bit = err_bit | 8;
		}
	}
	if(err_bit!=0 || event_flags.Poweron_self_test)
	{
		nvs_set_post_fail_count();
		printf("power_self_test fail..\n");
		event_flags.Poweron_self_test=1;
		selftest_fail();
		devicetemp_log(2,&err_bit,1);
		button_flags.cap_int=0;
		event_flags.shutdown_screen_active=0;

	}
	else
	{
		if(event_flags.postfail_count>=1)
		{
			event_flags.postfail_count=-1;
			nvs_set_post_fail_count();
		}
		printf("cartridge..\n");
		clean_struct();
		devicetemp_log(2,&err_bit,1);
		cartridge_present();
		TickType_t cart_start = xTaskGetTickCount();
		while(1)
		{
			if(Event_data.ACK == 1 && Event_data.cartridge == 1)
			{
				Count_clear=1;
				remove_cartridge();
				event_flags.timerstart=1;
				event_flags.shutdown_count=0;
//				vTaskDelay(1000/portTICK_PERIOD_MS);
				event_flags.cartridge_remove=1;
				event_flags.cartridge_screen_active =1;
				transitionToState(machine,statecartridge);
				break;
			}
			else if(Event_data.ACK == 1 && Event_data.cartridge == 0)
			{
				event_flags.commmand_timeouton=0;
				if(event_flags.RTC_Invalid)
				{
					printf("setting RTC_invalid\n");
					transitionToState(machine,stateSetting);
				}
				break;
			}
			if((xTaskGetTickCount() - cart_start) >= pdMS_TO_TICKS(5000))
			{
				printf("cartridge check timeout - POST fail\n");
				nvs_set_post_fail_count();
				event_flags.Poweron_self_test=1;
				selftest_fail();
				devicetemp_log(2,&err_bit,1);
				button_flags.cap_int=0;
				event_flags.shutdown_screen_active=0;
				return;
			}
			vTaskDelay(pdMS_TO_TICKS(10));
		}
	}
}
/*
 * @brief System initialize function
 */
static void system_init(void)
{
	BaseType_t xReturned;

	/* -------- Hardware Initialization -------- */
	gpio_output_init();

	if(lcd_init()== -1)
	{
		 /* LCD init failed – handle if needed */
	}
//	gpio_set_level(LEDC_OUTPUT_IO_BUZZ,1);
	if(external_flash_init()== -1)
	{
		/* External flash init failed – handle if needed */
	}

	filesystem_init();
	initialize_nvs();
	i2c_init();


	if(battery_init() == -1)
	{
		event_flags.Poweron_self_test=1;
	}

	splashScreen();
	initialize_console();
	/* -------- Console Commands -------- */
	esp_console_register_help_command();
	register_file_commands();
	register_nvs_commands();

	/* Print hardware/firmware version once at bootup, unconditionally -- the console (UART0)
	 * is already up at this point, and this runs before any of the blocking RTC-wait loops
	 * further down in system_init()/Power_On_Check() that could otherwise delay or skip it. */
	get_version();

    /* -------- Peripheral Initialization -------- */
	gpio_init();
	stm32_comm_init();
	get_mac();
	ble_time_sync_init();
	ble_ota_init();

	/* We made it this far without crashing -- confirm this boot image is
	 * good so CONFIG_APP_ROLLBACK_ENABLE's auto-revert doesn't kick in on
	 * the next reset. */
	esp32_ota_confirm_boot_ok();

	/* -------- Task Creation -------- */
	xReturned = xTaskCreate(xaliva_cli_task,"CLI Task",CLI_TASK_STACK_SIZE,NULL,tskIDLE_PRIORITY,NULL);
	if( xReturned != pdPASS )
	{
		printf("Failed to create CLI task\n");
	}
	xReturned = xTaskCreate(buzzer_onoff,"",2048,NULL,5,NULL);
	if( xReturned != pdPASS )
	{
		printf("Failed to create CLI task\n");
	}

	 /* -------- File System & Logging -------- */
	if(event_flags.bootupcount==1)
	{
		creat_folder();
		save_payload=1;
	}

	open_templog();
	debug_dump_open_fds("boot_fs_init_done");
	Shutdown_timer_init();

	/* Reset RTC_Invalid every boot — only an explicit failed RTC check should set it */
	event_flags.RTC_Invalid = 0;

    /* -------- Power / Boot Condition Check -------- */
	if(battery_per <=15 || Battery_CHG == 1 || Input_Voltage >=(float)4.7)
	{
		uint8_t payload[100]={0};

		Statemachine_Init();
		transitionToState(machine,stateidle);
		event_flags.shutdown_screen_active=1;

		log_bootupstatus.battery_percentage=battery_per;
		log_bootupstatus.charging_status=(uint8_t)Battery_CHG;
		memcpy(payload,&log_bootupstatus,sizeof(logging_status));
		devicetemp_log(1,payload,10);

		event_flags.bootup_event=1;
		if(gpio_get_level(ESP_STM_GPIO)==0)
		{
			if(event_flags.Poweron_self_test==0)
			{
				/* See the RTC VALIDATION block earlier in this file for why
				 * this flush and the last_response_cmd check are needed. */
				stm32_uart_flush_rx();
				clean_struct();
				g_get_time_reply_seen = false;
				stm32_get_time();
				while(1)
				{
					if(g_get_time_reply_seen)
					{
						if(g_get_time_reply_rtc == 0)
						{
							event_flags.RTC_Invalid=1;
							printf("RTC_invalid\n");
							event_flags.rtc_set=0;
						}
						else
						{
							printf("RTC_valid\n");
							event_flags.RTC_Invalid=0;
							event_flags.rtc_set=1;
						}
						event_flags.commmand_timeouton=0;
						break;
					}
					if(button_flags.cap_int)
					{
						button_flags.cap_int=0;
						event_flags.commmand_timeouton=0;
						Command_timeout=0;
						event_flags.rtc_set=0;
						break;
					}
					checkcommaderror();
					vTaskDelay(pdMS_TO_TICKS(10));
				}
				printf("idle.. %d %d\n",event_flags.bootupcount,event_flags.postfail_count);
			}
		}
	}
	else
	{
//		splashScreen();
		bootscreen();
		Statemachine_Init();
		event_flags.bootup_event=0;
		Power_On_Check();
		printf("wait..\n");
	}
}
/******************************************************************************/
/*
 * @brief Main Function
 */
void app_main(void)
{
	system_init();
	while(1)
	{
		/* =========================================================
		 *                      BYPASS MODE
		 * ========================================================= */
		if(Bypass_mode)
		{
			 /* Runs only in bypass mode */
			static uint8_t count=0;
			static bool ok_press=0;
			if(button_flags.cap_int)
			{
				if(ok_press==0)
				{
					shutdown_screen_appear();
					event_flags.shutdown_count=240;
					ok_press=1;
					button_flags.cap_int=0;
				}
				else
				{
					shutdown();
				}
			}
			if(ok_press || count>=9)
			{
				if(event_flags.shutdown_count>=300 || count>=8)
				{
					shutdown();
				}
			}
			if(Battery_CHG==0)
			{
				count++;
			}
			else
			{
				count=0;
			}
			vTaskDelay(500/portTICK_PERIOD_MS);
		}
        /* =========================================================
         *                    NORMAL OPERATION
         * ========================================================= */
		else
		{
			if(event_flags.unplugged_screen)
			{
				run(machine);
			}
			/* Low battery + no charger: power off after a few seconds even if
			 * Poweron_self_test/Fatal_error would otherwise hold the device in
			 * the 60 s self-test wait below. */
			low_battery_shutdown_check();
			/* -------- Power-on self test / Fatal error handling -------- */
			if(event_flags.Poweron_self_test==1 ||event_flags.Fatal_error==1)
			{
				if((button_flags.cap_int && event_flags.shutdown_screen_active==0) || event_flags.shutdown_count>=60)
				{
					if(Battery_CHG==1 )
					{
						if(run_test_log)
						{
							run_test_log=0;
							fileclose_full_data();
						}
						event_flags.Poweron_self_test=0;
						event_flags.shutdown_count=0;
						Count_clear=0;
						//						event_flags.Fatal_error=0;
						update_battery =0;
						transitionToState(machine,stateidle);
						event_flags.shutdown_screen_active=1;
						charging_enable();
						idlestate=0;
						button_flags.cap_int=0;
						event_flags.Device_turn=1;
						event_flags.cartridge_screen_active=0;
						event_flags.cartridge_remove =0;

					}
					else
					{
						if(run_test_log)
						{
							run_test_log=0;
							fileclose_full_data();
						}
						shutdown();
					}
				}
				if(event_flags.shutdown_screen_active==1)
				{
					run(machine);
				}
			}
			/* -------- Low battery handling -------- */
			else if(battery_per>=10 && battery_per<=15 && Battery_CHG ==0  && event_flags.Device_turn==0)
			{
				update_battery =0;
				transitionToState(machine,stateidle);
				event_flags.shutdown_screen_active=1;
				charging_enable();
				idlestate=0;
			}
			else if(battery_per<10 && Battery_CHG ==0)
			{
				shutdown();
			}
			else
				run(machine);

			/* -------- Periodic checks -------- */
			checkcommaderror();
			UpdateandCheck();

			/* NOTE: was vTaskDelay(6/portTICK_PERIOD_MS). With
			 * CONFIG_FREERTOS_HZ=100, portTICK_PERIOD_MS=10, so
			 * 6/10 truncated to 0 -- this was silently a no-op
			 * vTaskDelay(0), which only yields to same-priority
			 * ready tasks and never guarantees the idle task (and
			 * therefore the task watchdog) gets scheduled. That
			 * let this top-level loop starve IDLE1 whenever its
			 * body took real time, tripping the task watchdog.
			 * Use a literal minimum 1-tick delay instead. */
			vTaskDelay(1);
		}
	}
}
