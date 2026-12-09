
#include "battery.h"
#include <stdio.h>
#include "esp_log.h"
#include "driver/i2c.h"
#include "common_config.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <inttypes.h>
#include <unistd.h>
#include <stdbool.h>
#include <math.h>
#include "argtable3/argtable3.h"
#include "esp_log.h"
#include "esp_console.h"
#include "esp_chip_info.h"
#include "esp_sleep.h"
#include "esp_flash.h"
#include "act2861.h"
#include "NvsHandle/nvs_handle.h"
#include "spiFlashModule/cmd_flash.h"
#include "lcdModule/lcdModule.h"
uint8_t battery_per=0;
volatile bool Battery_CHG=0;
volatile bool Battery_Controller_Present=false;
float Output_Current = 0;
float Input_Voltage  =0;
static const char *TAG = "BATTERY";
float out_volt=0;
extern common_event_flags event_flags;
/** Arguments used by 'batteryCurrent' function */

#define ESP_INTR_FLAG_DEFAULT       0
#define GPIO_STATE_HIGH             1
#define GPIO_STATE_LOW              0

#define I2C_MASTER_NUM              0                          /*!< I2C master i2c port number, the number of i2c peripheral interfaces available will depend on the chip */
#define I2C_MASTER_FREQ_HZ          400000                     /*!< I2C master clock frequency */
#define I2C_MASTER_TX_BUF_DISABLE   0                          /*!< I2C master doesn't need buffer */
#define I2C_MASTER_RX_BUF_DISABLE   0                          /*!< I2C master doesn't need buffer */
#define I2C_MASTER_TIMEOUT_MS       2000

#define BATTERY_FAST_CURRENT_LIMIT_H        100
#define BATTERY_PRE_TERM_CURRENT_LIMIT_L    5
#define BATTERY_PRE_TERM_CURRENT_LIMIT_H    20



/******************************************************************************
*                               HELP
*   No	Operation	Command	            Argument	                                            Value
*   1	Read	    battery_test_read 	Register Address mentioned in Register Address sheet	N/A
*   2	Write	    battery_test_write	Register Address mentioned in Register Address sheet	Possible value to update individual register with.
*
*   Ex.	To read the value of Termination Voltage write command          -> battery_test_read 2
*	    To write the value of Termination Voltage to 11V write command  -> battery_test_write 2 11
*
*****************************************************************************
*       DUMMY REGISTER ADDRESS TFOR CLI COMMANDS
*****************************************************************************   
*    No CLI for the Functionality	Read/Write	Register Address
*    1	Charger Status	            Read	        1
*    2	TerminationVoltage	        Write, Read	    2
*    3	Pre-Charge Voltage 	        Write, Read	    3
*    4	Short Voltage 	            Write, Read	    4
*    5	Good Indicator Voltage	    Write, Read	    5
*    6	Recharge Voltage	        Write, Read	    6
*    7	Fast Charge Current	        Write, Read	    7
*    8	Pre-Charge Current	        Write, Read	    8
*    9	Termination Current	        Write, Read	    9
*    10	Battery Short Current	    Write, Read	    10
*    11	Startup Delay Timer	        Write, Read	    11
*    12	Operating Mode	            Read	        12
*    13	Fault 1 Register	        Read	        13
*    14	Fault 2 Register	        Read	        14
*
*******************************************************************************/

/**
 * @brief This function will initalise the I2C & configure the interrupt.
 *
 *@return None
 */
/******************************************************************************/
int battery_init(void)
{
	uint8_t data=0,batt_temp=0;
	int8_t res=0;
	if(gpio_get_level(BATTERY_CHARGING_EN)== 1)
		Battery_CHG=0;//up_int = 1;
	else
		Battery_CHG=1;

	res = ACT2861_Read_Main_Control_2(&data);
	if(res== -1)
	{
		Battery_Controller_Present = false;
		return res;
	}
	Battery_Controller_Present = true;
	Output_BatteryVoltage();
	Input_ChargingVoltage();
	batt_temp = nvs_restore_battery();
	if(Battery_CHG)
	{
		if(batt_temp >= battery_per)
		{
			if((batt_temp-battery_per)<=10)
			{
				battery_per = batt_temp;
			}
		}
	}
	if(battery_per>batt_temp && batt_temp!=0 && Battery_CHG==0)
	{
		battery_per = batt_temp;
	}
	vTaskDelay(20/portTICK_PERIOD_MS);
	printf("battery_percentage=%d\n",battery_per);
	nvs_store_battery(battery_per);
	printf("battery_percentage=%d\n",battery_per);
	ESP_LOGD(TAG, "Battery I2C initialized successfully");
	return res;
}

/******************************************************************************/
/**
 * @brief This function will Deconfigure the battery parameters.
 *
 *@return None
 */
/******************************************************************************/
void battery_deinit(void)
{
}

/******************************************************************************/
/**
 * @brief Interrut callback
 *
 * @return None
 */
/******************************************************************************/
/**
 * @brief This will set gpio level high to the SHIPM pin
 *
 * @return None
 */
/******************************************************************************/
void battery_shipm_gpio_high(void)
{
	gpio_set_level(BATTERY_SHIPM_PIN,GPIO_STATE_HIGH);
}

/******************************************************************************/
/**
 * @brief This will set gpio level low to the SHIPM pin.
 *
 * @return None
 */
/******************************************************************************/
void battery_shipm_gpio_low(void)
{
	gpio_set_level(BATTERY_SHIPM_PIN,GPIO_STATE_LOW);
}
/**
 * @brief This will read the battery voltage.
 *
 * @return None
 */

void battery_voltage(void)
{
	float ADC_Pin_Value = 0;
	if(ACT2861_Read_ADC_Pin(&ADC_Pin_Value) != ACT2861_READ_SUCCESS)
	{
		printf("Register Read Error!\n");
	//	return ESP_FAIL;
	}
	else
	{
		printf("ADC_Pin_Value = %fV\n",ADC_Pin_Value);
	}
	return;
}

/**
 * @brief This will read the input charging voltage.
 *
 * @return None
 */
void Input_chargingCurrent(void)
{
	float Input_Current = 0;
	if(ACT2861_Read_Input_Current(&Input_Current) != ACT2861_READ_SUCCESS)
	{
		printf("Register Read Error!\n");
	}
	else
	{
		printf("Input_Current = %fA\n",Input_Current);
	}
}

/**
 * @brief This will read the fast charging current setting.
 *
 * @return None
 */
void read_fastchargecurrent()
{
	uint8_t Fast_Charge_Current = 0;
	ACT2861_Read_Fast_Charge_Current(&Fast_Charge_Current);
	printf("Fast_Charge_Current = %d\n",Fast_Charge_Current);
}

/**
 * @brief This will write the fast charging current setting.
 *
 * @return None
 */

void write_fastchargecurrent()
{
	 ACT2861_Write_Fast_Charge_Current(50);
	 uint8_t ACT2861_I2C_Registers_Fast_Charge_Current = 0;
	 ACT2861_Read_Fast_Charge_Current(&ACT2861_I2C_Registers_Fast_Charge_Current);
	 printf("Fast_Charge_Current = %d\n",ACT2861_I2C_Registers_Fast_Charge_Current);
}

/**
 * @brief This will read the Fault_1 register.
 *
 * @return None
 */

void Read_FaultRegister_1()
{
	uint8_t data=0;
	if(ACT2861_Read_Faults_1_Register(&data) != ACT2861_READ_SUCCESS)
	{
		printf("Register Read Error!\n");
	}
	else
	{
		printf("ACT2861_Read_Faults_1_Register = %d\n",data);
		data = 0;
	}
}

/**
 * @brief This will read the Fault_2 register.
 *
 * @return None
 */

void Read_FaultRegister_2()
{
	uint8_t data=0;
	if(ACT2861_Read_Faults_2_Register(&data) != ACT2861_READ_SUCCESS)
	{
		printf("Register Read Error!\n");
	}
	else
	{
		printf("ACT2861_Read_Faults_2_Register 0x06 = %d\n",data);
		data = 0;
	}
}

/**
 * @brief This will read the Input charging register.
 *
 * @return None
 */
void Input_ChargingVoltage(void)
{
    if(ACT2861_Read_Input_Voltage(&Input_Voltage) != ACT2861_READ_SUCCESS)
    {
        printf("Register Read Error!\n");
    }
    else
    {
    }
}

/* Battery voltage -> percentage lookup tables (replace the old linear
 * formula + empirical correction-band approach). Each table is walked
 * top-down; the first entry is a strict ">" band matching the source
 * table's ">X" top row, every other entry is ">=". A voltage below the
 * lowest entry reads 0%. The charging table's thresholds already sit
 * higher than the discharging table's (measured terminal voltage reads
 * high under charge current), so no separate voltage offset/correction is
 * applied before the lookup - the raw ACT2861 reading goes straight in. */
typedef struct
{
	float   min_voltage;
	uint8_t percent;
} battery_lut_entry_t;

static const battery_lut_entry_t s_discharge_lut[] =
{
	{8.17f, 100}, {8.09f, 95}, {7.99f, 90}, {7.91f, 85}, {7.84f, 80},
	{7.76f, 75}, {7.67f, 70}, {7.56f, 65}, {7.47f, 60}, {7.40f, 55},
	{7.33f, 50}, {7.27f, 45}, {7.23f, 40}, {7.18f, 35}, {7.11f, 30},
	{7.04f, 25}, {6.93f, 20}, {6.79f, 15}, {6.65f, 10}, {5.85f, 5},
};

static const battery_lut_entry_t s_charge_lut[] =
{
	{8.25f, 100}, {8.20f, 95}, {8.13f, 90}, {8.05f, 85}, {7.99f, 80},
	{7.93f, 75}, {7.85f, 70}, {7.77f, 65}, {7.69f, 60}, {7.60f, 55},
	{7.53f, 50}, {7.47f, 45}, {7.41f, 40}, {7.36f, 35}, {7.32f, 30},
	{7.24f, 25}, {7.13f, 20}, {7.03f, 15}, {6.96f, 10}, {5.00f, 5},
};

/**
 * @brief Map a battery voltage to a percentage (multiple of 5) using the
 *        supplied lookup table.
 */
static uint8_t voltage_to_percent(float voltage, const battery_lut_entry_t *lut, size_t n)
{
	if (voltage > lut[0].min_voltage)
		return 100;
	for (size_t i = 0; i < n; i++)
	{
		if (voltage >= lut[i].min_voltage)
			return lut[i].percent;
	}
	return 0;
}

/**
 * @brief This will read the output battery voltage register.
 *
 * @return None
 */
void Output_BatteryVoltage(void)
{	uint8_t temp=0;
	static uint8_t old_bat=0;
	float Output_Voltage = 0;
	if(ACT2861_Read_Output_Voltage(&Output_Voltage) != ACT2861_READ_SUCCESS)
	{
		printf("Register Read Error!\n");
	}
	else
	{
		Input_ChargingVoltage();
		if(Battery_CHG)
		{
			temp = voltage_to_percent(Output_Voltage, s_charge_lut, sizeof(s_charge_lut)/sizeof(s_charge_lut[0]));
			/* Guard: percentage never decreases while charging. */
			if(temp >= battery_per)
				battery_per = temp;

		}
		else
		{
			temp = voltage_to_percent(Output_Voltage, s_discharge_lut, sizeof(s_discharge_lut)/sizeof(s_discharge_lut[0]));
			/* Guard: suppress a spurious upward jump while on battery. */
			if(Battery_CHG==0 && temp > battery_per && battery_per !=0 && Input_Voltage < 4.7)
			{

			}
			else
			{
				battery_per = temp;
			}
		}
		if(old_bat!=battery_per)
		{
			if(old_bat==0)
			{
				old_bat=battery_per;
			}
			else
			{
				old_bat=battery_per;
				uint8_t data = ((battery_per/5)<<2) | (Battery_CHG <<7) ;
				if(event_flags.tempfileopen)
					devicetemp_log(7,&data,1);
			}
		}
		out_volt = Output_Voltage;
	}
}

/**
 * @brief This will read the output battery current register.
 *
 * @return None
 */
void Output_BatteryCurrent()
{
//	float Output_Current = 0;
//	battery_init();
	if(ACT2861_Read_Output_Current(&Output_Current) != ACT2861_READ_SUCCESS)
	{
		printf("Register Read Error!\n");
//		return ESP_FAIL;
	}
	else
	{
//		printf("Output_Current = %fA\n",Output_Current);
	}
//	battery_deinit();
}

/**
 * @brief This will read the battery temperature
 *
 * @return None
 */
void Battery_Temperature(void)
{
	float TH_Pin = 0;
//	battery_init();
	if(ACT2861_Read_TH_Pin(&TH_Pin) != ACT2861_READ_SUCCESS)
	{
		printf("Register Read Error!\n");
//		return ESP_FAIL;
	}
	else
	{
		printf("TH_Pin = %fV\n",TH_Pin);
	}
//	battery_deinit();
}

/**
 * @brief This will read the read fault register.
 *
 * @return None
 */
void battery_fault(void)
{
	uint8_t state=0;
	if(ACT2861_Read_Faults_1_Register(&state) != ESP_OK)
	{
			  printf("Failed to read battery state\n");
	//		  battery_deinit();
	//		  return ESP_FAIL;
	}
	else
	{
//		printf("fault register 0x05 =%d \n",state);
	}
	state=0;
	if(ACT2861_Read_Charger_Control_3(&state) != ESP_OK)
	{
		printf("Failed to read register\n");
		//		  battery_deinit();
		//		  return ESP_FAIL;
	}
	else
	{
//		printf("Charge_control 3 register 0x0d  =%d \n",state);
	}
	state =0;
	if(ACT2861_Read_Main_Control_2(&state) != ESP_OK)
	{
		printf("Failed to read register\n");
		//		  battery_deinit();
		//		  return ESP_FAIL;
	}
	else
	{
//		printf(" main control 2 register 0x01  =%d \n",state);
	}
}
/**
 * @brief This will read the battery state register.
 *
 * @return None
 */
void Battery_state(void)
{
	uint8_t state=0;
//	  battery_init();
	  if(ACT2861_Read_Charger_Status_SM(&state) != ESP_OK)
	  {
		  printf("Failed to read battery state\n");
//		  battery_deinit();
//		  return ESP_FAIL;
	  }
	  switch(state)
	  {
	  case RESET:
		  printf("Battery state: RESET(Reset State)\n");
		  break;
	  case SCOND:
		  printf("Battery state: SCOND(Battery Short Condition State)\n");
		  break;
	  case SCSUSPEND:
		  printf("Battery state: SCSUSPEND(Battery Short Condition Temp Suspend State)\n");
		  break;
	  case PCOND:
	        printf("Battery state: PCOND(Battery Precondition state)\n");
	        break;
	  case PCSUSPEND:
	        printf("Battery state: PCSUSPEND(Battery Precondition BAT Temp Suspend State)\n");
	        break;
	  case FASTCHG:
		  printf("Battery state: FASTCHG(Battery Fast Charge State)\n");
		  break;
	  case FCSUSPEND:
		  printf("Battery state: FCSUSPEND(Fast Charge Temp Suspend State)\n");
		  break;
	  case CHGFULL:
		  printf("Battery state: CHGFULL(Charge Full State)\n");
		  break;
	  case CFSUSPEND:
		  printf("Battery state: CFSUSPEND(Charge Full Suspend State)\n");
		  break;
	  case CHGTERM:
		  printf("Battery state: CHGTERM(Battery Termination State)\n");
		  break;
	  case CTSUSPEND:
		  printf("Battery state: CTSUSPEND(Charge Termination Suspend State)\n");
		  break;
	  default:
		  printf("Battery state: FAULT(Fault Mode)\n");
		  break;
	  }
//	  battery_deinit();
}

