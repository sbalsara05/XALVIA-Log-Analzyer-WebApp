/**********************************************************************************************************************
* @file     ACT2861.h
* @author   Pritesh Soni
* @date     2 June 2023
* @brief    ACT2861.h contains all APIs declaration and respective Driver layers required header files for necessary
*           declarations and references.
*
*Copyright 2023 Volansys. All rights reserved.
*
*IMPORTANT: Your use of this Software is limited to those specific rights granted under the terms of a software
*license agreement between the user who downloaded the software, his/her employer (which must be your employer)
*and Volansys (the "License").  You may not use this Software unless you agree to abide by the terms of the License.
*The License limits your use, and you acknowledge, that the Software may not be modified, copied or distributed
*unless embedded on a Volansys devices. Other than for the foregoing purpose, you may not use, reproduce, copy,
*prepare derivative works of, modify, distribute, perform, display or sell this Software and/or its documentation
*for any purpose.
*********************************************************************************************************************/

/**********************************************************************************************************************
* Includes section
*********************************************************************************************************************/
#include "act2861.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/**********************************************************************************************************************
* Defines section
*********************************************************************************************************************/
/* Bounds for waiting on the ADC "data ready" bit. Without a limit, a missing/unresponsive
 * ACT2861 (e.g. bench USB-UART programming setup with no battery-controller circuit attached)
 * causes this to spin forever, livelocking whichever task calls it.
 *
 * NOTE: this used to be 20 * 5ms = 100ms, which turned out to be shorter than a real
 * ACT2861's oneshot ADC conversion can take on production hardware -- every read timed out,
 * Output_BatteryVoltage()/Input_ChargingVoltage() kept hitting "Register Read Error!", and
 * battery_per was never updated from its startup value of 0 (always-0% regression). The
 * "no controller attached" case is already detected independently and much faster via
 * battery_init()'s Main_Control_2 read (a plain register read, not gated by this loop), so
 * this bound only needs to protect against a genuinely stuck ADC on a present controller --
 * 200 * 5ms = 1s gives real conversions plenty of room while still not spinning forever. */
#define ADC_DATA_READY_MAX_RETRY      200
#define ADC_DATA_READY_RETRY_DELAY_MS 5

/**********************************************************************************************************************
* Macro section, defines with operation and function
*********************************************************************************************************************/
#define MAIN_CONTROL_1_TEST
#define MAIN_CONTROL_2_TEST
#define GENERAL_STATUS_REGISTER_TEST
#define CHARGER_STATUS_REGISTER_TEST
#define ACT2861_SYSTEM_PARAMETERS_TEST
#define CHARGE_CONTROL_1_REGISTER_TEST
#define CHARGE_CONTROL_2_REGISTER_TEST
#define CHARGE_CONTROL_3_REGISTER_TEST
#define FAST_CHARGE_CURRENT_REGISTER_TEST
#define BATTERY_REGULATION_VOLTAGE_TEST
#define BATTERY_LOW_VOLTAGE_TEST
#define PRECHARGE_AND_TERMINATION_CURRENT_TEST
#define INTERRUPT_AND_OTG_STATUS_TEST

#define RCS_IN  0.01        //10 mili ohm
#define RlLIM   49900       //33 kilo ohm
#define RCS_OUT 0.018        //10 mili ohm
#define ROLIM   49900 //33100      //33 kilo ohm
#define klim    1           //Default as not applicable in charge mode.

#define BIT_0 0
#define BIT_1 1
#define BIT_2 2
#define BIT_3 3
#define BIT_4 4
#define BIT_5 5
#define BIT_6 6
#define BIT_7 7
#define BIT_8 8
#define BIT_9 9
#define BIT_10 10

#define WATCHDOG_BITS_READ                  0x03
#define OPERATION_MODE_READ_BITS            0x03
#define CHARGER_STATUS_READ_BITS            0x0f
#define ENABLE_ADC_BIT                      0x80
#define BATTERY_SHORT_VOLTAGE_TH_READ_BITS  0x70
#define BATTERY_SHORT_VOLTAGE_TH_WRITE_BITS 0x8f
#define BATTERY_SHORT_CURRENT_READ_BITS     0x0C
#define BATTERY_SHORT_CURRENT_WRITE_BITS    0xf3 
#define VREG_OVERRIDE                       0x02
#define VREG_SELECT                         0x01
#define BAT_PATH_COMP_VCLAMP_READ_BITS      0x38
#define BAT_PATH_COMP_VCLAMP_WRITE_BITS     0xC7
#define BAT_PATH_COMP_READ_BITS             0x07
#define BAT_PATH_COMP_WRITE_BITS            0xF8

#define RECHARGE_VOLTAGE_READ_BITS              0xE0
#define STARTUP_DELAY_TIMER_READ_BITS           0x18
#define DISABLE_CHARGE_MODE_ON_FAULT_READ_BITS  0x04
#define GOOD_INDICATOR_VOLTAGE_READ_BITS        0x03    
#define RECHARGE_VOLTAGE_WRITE_BITS             0x1F
#define STARTUP_DELAY_TIMER_WRITE_BITS          0xE7
#define GOOD_INDICATOR_VOLTAGE_WRITE_BITS       0xFC

#define VREG_OUTPUT_VOLTAGE_READ_BITS           0xF8
#define VREG_OUTPUT_VOLTAGE_WRITE_BITS          0x07
#define PRECHARGE_CURRENT_WRITE_BITS            0x0F
#define PRECHARGE_CURRENT_READ_BITS             0xF0
#define TERMINATION_CURRENT_WRITE_BITS          0xF0
#define TERMINATION_CURRENT_READ_BITS           0x0F

#define ADC_ACTUAL_BITS             0x0FFF
#define DEFAULT_MASTER_CONTROL2_REG 0x34
#define MV_TO_COUNT_MULTIPLIER      0.803149606//1.245098039

#define OFFSET_5    5
#define RANGE_5     5
#define OFFSET_2    2
#define RANGE_2     2

#define WDT_DISABLE 0
#define WDT_80_SEC  1
#define WDT_160_SEC 2
#define WDT_320_SEC 3 

#define ADC_MAX_VALUE 4096
/**
 * @brief Read a sequence of bytes from a act2861 sensor registers
 */
/******************************************************************************/
uint8_t act2861_register_read(uint8_t i2c_addr,uint8_t reg_addr, uint8_t *data, size_t len)
{
    return i2c_master_write_read_device(I2C_MASTER_NUM, i2c_addr, &reg_addr, 1, data, len, I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS);
}

/******************************************************************************/
/**
 * @brief Write a byte to a act2861 sensor register
 */
/******************************************************************************/
uint8_t act2861_register_write_byte(uint8_t i2c_addr,uint8_t reg_addr, uint8_t data)
{
    int ret;
    uint8_t write_buf[2] = {reg_addr, data};

    ret = i2c_master_write_to_device(I2C_MASTER_NUM, i2c_addr, write_buf, sizeof(write_buf), I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS);

    return ret;
}


/******************************************************************************
 * @fn      ACT2861_Read_General_Status
 * 
 * @brief   This function will read the general status register(0x02) of ACT2861.
 * 
 * @param   uint8_t *ptr - Pointer to the variable to save the data in.
 *
 * @return  ACT2861_READ_SUCCESS, if read data successfully.
 *          ACT2861_READ_FAIL, if error in reading.
******************************************************************************/
int8_t ACT2861_Read_General_Status(uint8_t *ptr)
{
    uint8_t data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_GENERAL_STATUS, &data, 1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    *ptr = data & 0x0F;

    return ACT2861_READ_SUCCESS;
}

/************************* Functions to Read/Write Main Control 1 Register of ACT2861 ******************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Main_Control_1
 * 
 * @brief   This function will read value of Main Control 1 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Main_Control_1(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_MASTER_CONTROL_1, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Main Control 1 register.\n");        
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Read_HIZ_mode
 * 
 * @brief   This function will read the HIZ mode status of OVERRIDE_EN_CHG bit of Main Control 1 register.
 *
 * @return  false(0): Not in HIZ mode
 *          true(1) : In HIZ mode
******************************************************************************/
int8_t ACT2861_Read_HIZ_mode(void)
{    
    uint8_t ACT2861_I2C_Registers_Main_Control_1;

    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_7))                                               //Check HIZ Mode status(7th bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_OVERRIDE_EN_CHG
 * 
 * @brief   This function will read the status of OVERRIDE_EN_CHG bit of Main Control 1 register.
 *
 * @return  false(0): No Effect
 *          true(1) : Override EN_CHG Input
******************************************************************************/
int8_t ACT2861_Read_OVERRIDE_EN_CHG(void)
{
    uint8_t ACT2861_I2C_Registers_Main_Control_1;

    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_6))                         //Check OVERRIDE_EN_CHG status(6th bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_SHIPM_ENTER
 * 
 * @brief   This function will read the status of SHIPM_ENTER bit of Main Control 1 register.
 *
 * @return  false(0): No Change
 *          true(1) : Device enters ship mode
******************************************************************************/
int8_t ACT2861_Read_SHIPM_ENTER(void)
{
    uint8_t ACT2861_I2C_Registers_Main_Control_1;
    
    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_5))                         //Check SHIPM_ENTER status(5th bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_GPIO_OUT
 * 
 * @brief   This function will read the status of GPIO_OUT bit of Main Control 1 register.
 *
 * @return  false(0): Output in HIZ
 *          true(1) : Output pulled low
******************************************************************************/
int8_t ACT2861_Read_GPIO_OUT(void)
{
    uint8_t ACT2861_I2C_Registers_Main_Control_1;

    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_4))                         //Check GPIO_OUT status(4th bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_DIS_nCHG_CHG
 * 
 * @brief   This function will read the status of DIS_nCHG_CHG bit of Main Control 1 register.
 *
 * @return  false(0): Enable
 *          true(1) : Disable
******************************************************************************/
int8_t ACT2861_Read_DIS_nCHG_CHG(void)
{
    uint8_t ACT2861_I2C_Registers_Main_Control_1;

    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_3))                         //Check DIS_nCHG_CHG status(3rd bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_WATCHDOG_RESET
 * 
 * @brief   This function will read the status of WATCHDOG_RESET bit of Main Control 1 register.
 *
 * @return  false(0): Enable
 *          true(1) : Disable
******************************************************************************/
int8_t ACT2861_Read_WATCHDOG_RESET(void)
{
    uint8_t ACT2861_I2C_Registers_Main_Control_1;

    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_2))                         //Check WATCHDOG_RESET status(2nd bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_Audio_Frequency_Limit
 * 
 * @brief   This function will read the status of Audio_Frequency_Limit bit of Main Control 1 register.
 *
 * @return  false(0): No limit
 *          true(1) : Minimum 31.25kHz
******************************************************************************/
int8_t ACT2861_Read_Audio_Frequency_Limit(void)
{
    uint8_t ACT2861_I2C_Registers_Main_Control_1;

    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_1))                         //Check Audio_Frequency_Limit status(1st bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_REGISTER_RESET
 * 
 * @brief   This function will read the status of REGISTER_RESET bit of Main Control 1 register.
 *
 * @return  false(0): Enable
 *          true(1) : Disable
******************************************************************************/
int8_t ACT2861_Read_REGISTER_RESET(void)
{
    uint8_t ACT2861_I2C_Registers_Main_Control_1;

    if(ACT2861_Read_Main_Control_1(&ACT2861_I2C_Registers_Main_Control_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_1, BIT_0))                         //Check Audio_Frequency_Limit status(1st bit)
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Main_Control_1
 * 
 * @brief   This function will write the value to the Write Main Control 1 register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the Main Control 1 register of ACT2861 with.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Main_Control_1(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_HIZ_mode
 * 
 * @brief   This function will control if IC is in HIZ mode.
 *
 * @param   Value - 0 : Not in HIZ mode
 *                  1 : In HIZ mode
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_HIZ_mode(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }
    
    uint8_t Write_Data = 0;
    
    if(ACT2861_Read_Main_Control_1(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_7);
    }
    else
    {
        bitclear(Write_Data,BIT_7);
    }
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_OVERRIDE_EN_CHG
 * 
 * @brief   This will override the EN_CHG pin and allow the charging to start, even if the EN pin is low.
 *
 * @param   Value - 0 : No Effect.
 *                  1 : Override EN_CHG Input
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_OVERRIDE_EN_CHG(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    
    if(ACT2861_Read_Main_Control_1(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_6);
    }
    else
    {
        bitclear(Write_Data,BIT_6);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }

    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_SHIPM_ENTER
 * 
 * @brief   This function will modify the state of device either normal mode or ship mode.
 *
 * @param   Value - 0 : Normal Mode.
 *                  1 : Disables everything and device enters Ship Mode after a 1 second delay.
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_SHIPM_ENTER(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    
    if(ACT2861_Read_Main_Control_1(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_5);
    }
    else
    {
        bitclear(Write_Data,BIT_5);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }

    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_DIS_nCHG_CHG
 * 
 * @brief   This function will modify the state of nCHG Charge pin.
 *
 * @param   Value - 0 : Enable.
 *                  1 : Disable. If set to 1, nCHG Charge pin is always HIZ in Charger mode.
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_DIS_nCHG_CHG(uint8_t Value)
{
    if(Value > 1)
	{
    	return ACT2861_INVALID_DATA;
	}

    uint8_t Write_Data = 0;
    
    if(ACT2861_Read_Main_Control_1(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_3);
    }
    else
    {
        bitclear(Write_Data,BIT_3);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_WATCHDOG_RESET
 * 
 * @brief   This function will update the I2C Watchdog timer.
 *
 * @param   Value - 0 : Normal.
 *                  1 : Reset. This must be written to 1 before Watchdog timer expires, if Watchdog timer is enabled.
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_WATCHDOG_RESET(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    
    if(ACT2861_Read_Main_Control_1(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_2);
    }
    else
    {
        bitclear(Write_Data,BIT_2);
    }
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_Audio_Frequency_Limit
 * 
 * @brief   This function will modify the switching frequency.
 *
 * @param   Value - 0 : Normal.
 *                  1 : Minimum 31.25kHz.
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_Audio_Frequency_Limit(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    
    if(ACT2861_Read_Main_Control_1(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_1);
    }
    else
    {
        bitclear(Write_Data,BIT_1);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_REGISTER_RESET
 * 
 * @brief   This function will modify the switching frequency.
 *
 * @param   Value - 1: Reset Registers to Default
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_REGISTER_RESET(void)
{
    uint8_t Write_Data = 0;
    
    if(ACT2861_Read_Main_Control_1(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }

    bitset(Write_Data,BIT_0);

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }

    return ACT2861_WRITE_SUCCESS;
}

/************************* Functions to Read/Write Main Control 2 Register of ACT2861 ******************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Main_Control_2
 * 
 * @brief   This function will read value of Main Control 2 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Main_Control_2(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Main Control 2 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Read_DIS_TH
 * 
 * @brief   This function will read TH output and the JEITA Control status.
 *
 * @return  0:Enable
 *          1:Disable.
******************************************************************************/
int8_t ACT2861_Read_DIS_TH(void)
{    
    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;
    if(ACT2861_Read_Main_Control_2(&ACT2861_I2C_Registers_Main_Control_2) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_2, BIT_7))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_DIS_OCP_SHUTDOWN
 * 
 * @brief   This function will read status of OCP register.
 *
 * @return  0:Enable
 *          1:Disable.
******************************************************************************/
int8_t ACT2861_Read_DIS_OCP_SHUTDOWN(void)
{    
    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;
    if(ACT2861_Read_Main_Control_2(&ACT2861_I2C_Registers_Main_Control_2) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_2,BIT_6))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_DIS_VBAT_OVP
 * 
 * @brief   This function will read status of DIS_VBAT_OVP register.
 *
 * @return  0:Enable
 *          1:Disable.
******************************************************************************/
int8_t ACT2861_Read_DIS_VBAT_OVP(void)
{    
    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;
    if(ACT2861_Read_Main_Control_2(&ACT2861_I2C_Registers_Main_Control_2) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_2,BIT_5))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_FET_ILIMIT
 * 
 * @brief   This function will read status of FET_ILIMIT register.
 *
 * @return  0:FET_CURRENT_LIMIT_8_5A
 *          1:FET_CURRENT_LIMIT_10A
******************************************************************************/
int8_t ACT2861_Read_FET_ILIMIT(void)
{    
    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;
    if(ACT2861_Read_Main_Control_2(&ACT2861_I2C_Registers_Main_Control_2) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    else
    {
        if(bitcheck(ACT2861_I2C_Registers_Main_Control_2, BIT_4))
        {
            return true;
        }
        else
        {
            return false;
        }
    }    
}

/******************************************************************************
 * @fn      ACT2861_Read_VIN_OV_RESTART_DELAY
 * 
 * @brief   This function will read value of delay time to restart in charger mode.
 *
 * @return  0:VIN_OV_RESTART_DELAY_40_MS
 *          1:VIN_OV_RESTART_DELAY_100_US
******************************************************************************/
int8_t ACT2861_Read_VIN_OV_RESTART_DELAY(void)
{    
    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;
    if(ACT2861_Read_Main_Control_2(&ACT2861_I2C_Registers_Main_Control_2) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_2, BIT_3))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_VREG_EN
 * 
 * @brief   This function will read value of VREG_EN.
 *
 * @return  0:Turn off VREG
 *          1:Turn on VREG
******************************************************************************/
int8_t ACT2861_Read_VREG_EN(void)
{    
    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;
    if(ACT2861_Read_Main_Control_2(&ACT2861_I2C_Registers_Main_Control_2) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Main_Control_2, BIT_2))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_WATCHDOG
 * 
 * @brief   This function will read value of watchdog.
 *
 * @return  00: Disable timer
 *          01: 80s
 *          10: 160s
 *          11: 320s
******************************************************************************/
int8_t ACT2861_Read_WATCHDOG(void)
{
    uint16_t Watchdog_value = 0, Watchdog_reg = 0;
    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;

    if(ACT2861_Read_Main_Control_2(&ACT2861_I2C_Registers_Main_Control_2) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    Watchdog_reg = (ACT2861_I2C_Registers_Main_Control_2 & WATCHDOG_BITS_READ);                       //Last 2 bits contains total watchdog value.
    
    switch(Watchdog_reg)
    {
        case BIT_0:
            Watchdog_value = WDT_DISABLE;               //Disable Timer.
            break;
        case BIT_1:
            Watchdog_value = WDT_80_SEC;                //80Seconds
            break;
        case BIT_2:
            Watchdog_value = WDT_160_SEC;               //160Seconds
            break;
        case BIT_3:
            Watchdog_value = WDT_320_SEC;               //320Seconds
            break;
        default:
            Watchdog_value = WDT_DISABLE;
            break;
    }
    return Watchdog_value; 
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Main_Control_2
 * 
 * @brief   This function will write the value to the Write Main Control 2 register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the Main Control 2 register of ACT2861 with.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Main_Control_2(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_DIS_TH
 * 
 * @brief   This function will control TH output and the JEITA Control status.
 *
 * @param   Value - 0 : Enable
 *                  1 : Disable. Set 1 to disable TH output and the JEITA Control.
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_DIS_TH(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(ACT2861_Read_Main_Control_2(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_2 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_7);
    }
    else
    {
        bitclear(Write_Data,BIT_7);
    }
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_DIS_OCP_SHUTDOWN
 * 
 * @brief   This function will control DIS_OCP_SHUTDOWN register.
 *
 * @param   Value - 0 : Enable. If set to 0, the device will be disabled if FET cycle by cycle current limit is detected for 8 (or 16) continuous cycles.
 *                  1 : Disable
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_DIS_OCP_SHUTDOWN(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(ACT2861_Read_Main_Control_2(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_2 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_6);
    }
    else
    {
        bitclear(Write_Data,BIT_6);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_DIS_VBAT_OVP
 * 
 * @brief   This function will control DIS_VBAT_OVP register.
 *
 * @param   Value - 0 : Enable. 
 *                  1 : Disable. When set to 1, a BAT_OVP fault does not latch off the charger in a fault mode
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_DIS_VBAT_OVP(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(ACT2861_Read_Main_Control_2(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_2 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_5);
    }
    else
    {
        bitclear(Write_Data,BIT_5);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_FET_ILIMIT
 * 
 * @brief   This function will control FET_ILIMIT register.
 *
 * @param   ATC2861_FET_LIMIT_t: Enum to select current limit setting for ALL FETS in any operating mode.
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_FET_ILIMIT(ATC2861_FET_LIMIT_t ATC2861_FET_Limit_Value)
{
    if(ATC2861_FET_Limit_Value >= FET_CURRENT_LIMIT_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(ACT2861_Read_Main_Control_2(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_2 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(ATC2861_FET_Limit_Value == FET_CURRENT_LIMIT_10A)
    {
        bitset(Write_Data,BIT_4);
    }
    else if(ATC2861_FET_Limit_Value == FET_CURRENT_LIMIT_8_5A)
    {
        bitclear(Write_Data,BIT_4);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_VIN_OV_RESTART_DELAY
 * 
 * @brief   This function will control VIN_OV_RESTART_DELAY register.
 *
 * @param   ATC2861_VIN_OV_RESTART_DELAY_t Enum to select the delay time to restart in charger mode after Input OV fault has been removed.
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_VIN_OV_RESTART_DELAY(ATC2861_VIN_OV_RESTART_DELAY_t ATC2861_VIN_OV_Restart_Delay_Value)
{
    if(ATC2861_VIN_OV_Restart_Delay_Value >= VIN_OV_RESTART_DELAY_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(ACT2861_Read_Main_Control_2(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(ATC2861_VIN_OV_Restart_Delay_Value == VIN_OV_RESTART_DELAY_100_US)
    {
        bitset(Write_Data,BIT_3);
    }
    else if(ATC2861_VIN_OV_Restart_Delay_Value == VIN_OV_RESTART_DELAY_40_MS)
    {
        bitclear(Write_Data,BIT_3);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_VREG_EN
 * 
 * @brief   This function will control VREG_EN register.
 *
 * @param   Value - 0: Turn OFF VREG 
 *                  1: Turn ON VREG
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_VREG_EN(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(ACT2861_Read_Main_Control_2(&Write_Data) == ACT2861_READ_FAIL)                    //First read the existing value of Main_Control_1 register and modify HIZ bit.
    {
        return ACT2861_READ_FAIL;
    }
    if(Value == true)
    {
        bitset(Write_Data,BIT_2);
    }
    else
    {
        bitclear(Write_Data,BIT_2);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Write_WATCHDOG
 * 
 * @brief   This function will write the value of watchdog.
 *
 * @param   ACT2861_Watchdog_selection_t - Enum to select the I2C Wathdog timer setting
 * 
 * @return  ACT2861_WRITE_SUCCESS - If successfully written data to the register,
 *          ACT2861_WRITE_FAIL - If fails to write data successfully to the register.
******************************************************************************/
int8_t ACT2861_Write_WATCHDOG(ACT2861_Watchdog_selection_t ACT2861_Watchdog_selection)
{
    if(ACT2861_Watchdog_selection > Timer_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t ACT2861_I2C_Registers_Main_Control_2 = 0;
    ACT2861_Read_WATCHDOG();    
    
    switch(ACT2861_Watchdog_selection)
    {
        case BIT_0:
            bitclear(ACT2861_I2C_Registers_Main_Control_2,0);          //Disable Timer.
            bitclear(ACT2861_I2C_Registers_Main_Control_2,1);
            break;
        case BIT_1:
            bitset(ACT2861_I2C_Registers_Main_Control_2,0);            //80Seconds
            break;
        case BIT_2:
            bitset(ACT2861_I2C_Registers_Main_Control_2,1);            //160Seconds
            break;
        case BIT_3:
            bitset(ACT2861_I2C_Registers_Main_Control_2,0);            //320Seconds
            bitset(ACT2861_I2C_Registers_Main_Control_2,1);
            break;
        default:
            break;
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_MASTER_CONTROL_2, ACT2861_I2C_Registers_Main_Control_2) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/************************* Functions to Read General Status Register of ACT2861 ******************************************/

/******************************************************************************
 * @fn      ACT2861_Read_nVBAT_GOOD
 * 
 * @brief   This function will read battery voltage.
 *
 * @return  0:Battery voltage is good
 *          1:Battery voltage is lower than VBAT_GOOD
 *          -1: Read Operation Failed
******************************************************************************/
int8_t ACT2861_Read_nVBAT_GOOD(void)
{
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(ACT2861_Read_General_Status(&ACT2861_I2C_Registers_General_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_7))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_nIRQ_PIN_Status
 * 
 * @brief   This function will read Device status of IRQ output.
 *
 * @return  0: Our device output drive HIZ
 *          1: Our device output asserted Low
******************************************************************************/
int8_t ACT2861_Read_nIRQ_PIN_Status(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(ACT2861_Read_General_Status(&ACT2861_I2C_Registers_General_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_6))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_nOTG_PIN_STATUS
 * 
 * @brief   This function will read Real time status of the nOTG input pin
 *
 * @return  0: nOTG Pin Low
 *          1: nOTG Pin High
******************************************************************************/
int8_t ACT2861_Read_nOTG_PIN_STATUS(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
	if(ACT2861_Read_General_Status(&ACT2861_I2C_Registers_General_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_5))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_UVLO_CHG
 * 
 * @brief   This function will read status of INPUT_UVLO_CHG
 *
 * @return  0: Input above UVLO
 *          1: Input below UVLO
******************************************************************************/
int8_t ACT2861_Read_INPUT_UVLO_CHG(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(ACT2861_Read_General_Status(&ACT2861_I2C_Registers_General_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_4))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_OV_CHG
 * 
 * @brief   This function will read status of INPUT_OV_CHG.
 *
 * @return  0: Input below OV
 *          1: Input above OV
******************************************************************************/
int8_t ACT2861_Read_INPUT_OV_CHG(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(ACT2861_Read_General_Status(&ACT2861_I2C_Registers_General_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_3))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_GPIO_IN
 * 
 * @brief   This function will read Real Time status of GPIO Pin.
 *
 * @return  0: GPIO Input Low
 *          1: GPIO Input HI
******************************************************************************/
int8_t ACT2861_Read_GPIO_IN(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(ACT2861_Read_General_Status(&ACT2861_I2C_Registers_General_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_2))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_Operation_Mode
 * 
 * @brief   This function will read Current state machine status for overall system
 *
 * @return  0: HIZ Mode
 *          1: Charger Mode
 *          2: OTG Mode
 *          3: not valid
******************************************************************************/
int8_t ACT2861_Read_Operation_Mode(void)
{   
    uint8_t Operation_Mode = 0; 
	uint8_t ACT2861_I2C_Registers_General_Status = 0;

    if(ACT2861_Read_General_Status(&ACT2861_I2C_Registers_General_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    Operation_Mode = (ACT2861_I2C_Registers_General_Status & OPERATION_MODE_READ_BITS);
    
    return Operation_Mode;
}

/************************* Functions to Read Charger Status Register of ACT2861 ******************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Charger_Status
 * @brief   This function will read value of Charger Status register of ACT2861.
 *          The variable "ACT2861_I2C_Registers.Charger_Status" will be updated with the value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Charger_Status(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_STATUS, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading General Status register.\n");        
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/******************************************************************************
 * @fn      ACT2861_Read_EN_CHG_PIN_STAT
 * 
 * @brief   This function will read Real time status of the EN_CHG Input PIN.
 *
 * @return  0: EN < 0.8V
 *          1: EN > 0.8V
******************************************************************************/
int8_t ACT2861_Read_EN_CHG_PIN_STAT(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_STATUS, &ACT2861_I2C_Registers_General_Status, 1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_7))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_THERMAL_ACTIVE
 * 
 * @brief   This function will read Thermal Regulation.
 *
 * @return  0: Not in thermal regulation
 *          1: Thermal regulation Active
******************************************************************************/
int8_t ACT2861_Read_THERMAL_ACTIVE(void)
{
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_STATUS, &ACT2861_I2C_Registers_General_Status, 1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_6))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_IINLIM_STATUS
 * 
 * @brief   This function will read INPUT_IINLIM_STATUS.
 *
 * @return  0: Not in IINLIM
 *          1: In IINLIM
******************************************************************************/
int8_t ACT2861_Read_INPUT_IINLIM_STATUS(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_STATUS, &ACT2861_I2C_Registers_General_Status, 1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_5))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_VINLIM_STATUS
 * 
 * @brief   This function will read INPUT_VINLIM_STATUS.
 *
 * @return  0: Not in VINLIM
 *          1: In VINLIM
******************************************************************************/
int8_t ACT2861_Read_INPUT_VINLIM_STATUS(void)
{    
	uint8_t ACT2861_I2C_Registers_General_Status = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_STATUS, &ACT2861_I2C_Registers_General_Status, 1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_General_Status, BIT_4))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/******************************************************************************
 * @fn      ACT2861_Read_Charger_Status_SM
 * 
 * @brief   This function will read State machine for charger status.
 *
 * @return  Status of charger from below-
 *          0: RESET
 *          1: SCOND
 *          2: SCSUSPEND
 *          3: PCOND
 *          4: PCSUSPEND
 *          5: FASTCHG
 *          6: FCSUSPEND
 *          7: CHGFULL
 *          8: CFSUSPEND
 *          9: CHGTERM
 *          10:CTSUSPEND
 *          11:FAULT
******************************************************************************/
int8_t ACT2861_Read_Charger_Status_SM(uint8_t *data)
{    
	uint8_t ACT2861_I2C_Registers_Charger_Status = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_STATUS, &ACT2861_I2C_Registers_Charger_Status, 1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }

    *data = (ACT2861_I2C_Registers_Charger_Status & CHARGER_STATUS_READ_BITS);

    return ACT2861_READ_SUCCESS;
}

/************************** Generic ADC Functions *****************************************************************************/
/******************************************************************************
 * @fn      Configure_ADC_Mode
 * 
 * @brief   This function will configure the Mode of the ADC of ACT2861 to read input voltage, output voltage, input current, output current, TH pin, die temperature, and the external ADC input pin.
 * 
 * @param   ATC2861_ADC_Mode_t ATC2861_ADC_Mode - Enum to select the ADC Conversion Mode of ACT2861 to read the system parameters.
 *
******************************************************************************/
uint8_t Configure_ADC_Mode(ATC2861_ADC_Mode_t ATC2861_ADC_Mode)
{
    uint8_t Write_data = false;

    Write_data |= (ATC2861_ADC_Mode << BIT_5);                                                            //Set 5th and 6th bits to select mode.
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_ADC_CONFIG_1, Write_data) != ACT2861_WRITE_SUCCESS)
    {
        printf("Error in setting ADC Mode.\n");
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      Configure_ADC_Channel
 * 
 * @brief   This function will configure the ADC of ACT2861 to read input voltage, output voltage, input current, output current, TH pin, die temperature, and the external ADC input pin.
 * 
 * @param   ATC2861_ADC_Mode_t ATC2861_ADC_Mode - Enum to select the system parameter of ACT2861.
 *
******************************************************************************/
uint8_t Configure_ADC_Channel(ATC2861_System_Parameters_t ATC2861_System_Parameter)
{
    uint8_t Write_data = false;

    Write_data = ((ATC2861_System_Parameter << BIT_3) | ATC2861_System_Parameter);
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR,ACT2861_ADC_CONFIG_2, Write_data) != ACT2861_READ_SUCCESS)
    {
        printf("Error in setting ADC Channel.\n");
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/******************************************************************************
 * @fn      Enable_ADC
 * 
 * @brief   This function to start the ADC.
 *
******************************************************************************/
uint8_t Enable_ADC(void)
{
    uint8_t Write_data = false, Read_data = false;

    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_ADC_CONFIG_1, &Read_data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ADC Configuration 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    else
    {
        Write_data = (Read_data | ENABLE_ADC_BIT);                                                            //Set 7th bit to Enable ADC.
        if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_ADC_CONFIG_1, Write_data) != ACT2861_READ_SUCCESS)
        {
            printf("Error in Enabling ADC Channel.\n");
            return ACT2861_WRITE_FAIL;
        }
        return ACT2861_WRITE_SUCCESS;
    }
}

/******************************************************************************
 * @fn      ADC_Data_Ready
 * 
 * @brief   This function to read the ADC Data ready bit to read the ADC Value.
 * 
 * @return  int8_t - The value of Data_Ready bit.
 *
******************************************************************************/
int8_t ADC_Data_Ready(void)
{
    uint8_t Read_data = false, Data_ready = false;

    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_ADC_CONFIG_2, &Read_data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ADC Configuration 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if (Read_data & (1 << BIT_7))
    {
     	Data_ready = true;
    }

    return Data_ready;
}

/******************************************************************************
 * @fn      ADC_Wait_Data_Ready
 *
 * @brief   Polls ADC_Data_Ready() until the ADC conversion completes, bounded
 *          by ADC_DATA_READY_MAX_RETRY retries spaced ADC_DATA_READY_RETRY_DELAY_MS
 *          apart. Without this bound, an unresponsive/absent ACT2861 (I2C read
 *          failure) leaves the caller spinning forever instead of failing cleanly.
 *
 * @return  ACT2861_READ_SUCCESS if the ADC became ready, ACT2861_READ_FAIL if the
 *          I2C read failed or the retry budget was exhausted.
 *
******************************************************************************/
int8_t ADC_Wait_Data_Ready(void)
{
    int8_t status;
    int retry = 0;

    while((status = ADC_Data_Ready()) != true)
    {
        if(status == ACT2861_READ_FAIL || ++retry >= ADC_DATA_READY_MAX_RETRY)
        {
            return ACT2861_READ_FAIL;
        }
        vTaskDelay(ADC_DATA_READY_RETRY_DELAY_MS / portTICK_PERIOD_MS);
    }

    return ACT2861_READ_SUCCESS;
}

/******************************************************************************
 * @fn      Read_ADC
 * 
 * @brief   This function to read the ADC Value.
 * 
 * @return  uint16_t - ADC Value of selected channel.
 *
******************************************************************************/
uint16_t Read_ADC(void)
{
    uint16_t ADC_Val = 0;
    uint8_t ADC_Reg_1 = false, ADC_Reg_2 = false; 

    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_ADC_OUTPUT_1, &ADC_Reg_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ADC 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_ADC_OUTPUT_2, &ADC_Reg_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ADC 2 register.\n");
        return ACT2861_READ_FAIL;
    }

    ADC_Val = (((ADC_Reg_1 << BIT_8) | (ADC_Reg_2 << BIT_2)) >> BIT_4) & ADC_ACTUAL_BITS;    

    return ADC_Val;
}

/************************** Functions to read the system parameters of ACT2861 ************************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Input_Current
 * 
 * @brief   This function will read Input current of ACT2861.
 * 
 * @param   uint8_t *Input_Current_Value - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Input_Current(float *Input_Current_Value)
{
    uint16_t Raw_value = 0;
    if(Configure_ADC_Mode(SCAN_SPECIFIC_CHANNEL_ONESHOT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Configure_ADC_Channel(INPUT_CURRENT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Enable_ADC() != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(ADC_Wait_Data_Ready() != ACT2861_READ_SUCCESS)                                       //Wait till ADC data ready (bounded).
    {
        return ACT2861_READ_FAIL;
    }

    Raw_value = Read_ADC();
    if(Raw_value > ADC_MAX_VALUE)
    {
        return ACT2861_READ_FAIL;
    }
    *Input_Current_Value = 0.7633*(Raw_value-2048)/RCS_IN/RlLIM;                           //IIN = 0.7633*(ADC_OUT[13:2]-2048)/RCS_IN/RlLIM

    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Input_Voltage
 * 
 * @brief   This function will read Input voltage of ACT2861.
 * 
 * @param   uint8_t *Input_Voltage_Value - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Input_Voltage(float *Input_Voltage_Value)
{
    uint16_t Raw_value = 0;
    if(Configure_ADC_Mode(SCAN_SPECIFIC_CHANNEL_ONESHOT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Configure_ADC_Channel(INPUT_VOLTAGE) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Enable_ADC() != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(ADC_Wait_Data_Ready() != ACT2861_READ_SUCCESS)                                        //Wait till ADC data ready (bounded).
    {
        return ACT2861_READ_FAIL;
    }

    Raw_value = Read_ADC();
    if(Raw_value > ADC_MAX_VALUE)
    {
        return ACT2861_READ_FAIL;
    }
    *Input_Voltage_Value = 0.02035*(Raw_value-2048);                                       //VIN = 0.02035*(ADC_OUT[13:2]-2048)
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Output_Voltage
 * 
 * @brief   This function will read Output voltage of ACT2861.
 * 
 * @param   uint8_t *Output_Voltage_Value - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Output_Voltage(float *Output_Voltage_Value)
{
    uint16_t Raw_value = 0;
    if(Configure_ADC_Mode(SCAN_SPECIFIC_CHANNEL_ONESHOT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Configure_ADC_Channel(OUTPUT_VOLTAGE) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Enable_ADC() != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(ADC_Wait_Data_Ready() != ACT2861_READ_SUCCESS)                                        //Wait till ADC data ready (bounded).
    {
        return ACT2861_READ_FAIL;
    }

    Raw_value = Read_ADC();
    if(Raw_value > ADC_MAX_VALUE)
    {
        return ACT2861_READ_FAIL;
    }
    *Output_Voltage_Value = 0.01527*(Raw_value-2048);                                       //VBAT = 0.01527*(ADC_OUT[13:2]-2048)
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Output_Current
 * 
 * @brief   This function will read Output Current of ACT2861.
 * 
 * @param   uint8_t *Output_Current_Value - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Output_Current(float *Output_Current_Value)
{
    uint16_t Raw_value = 0;
    if(Configure_ADC_Mode(SCAN_SPECIFIC_CHANNEL_ONESHOT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Configure_ADC_Channel(OUTPUT_CURRENT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Enable_ADC() != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(ADC_Wait_Data_Ready() != ACT2861_READ_SUCCESS)                                        //Wait till ADC data ready (bounded).
    {
        return ACT2861_READ_FAIL;
    }

    Raw_value = Read_ADC();
    if(Raw_value > ADC_MAX_VALUE)
    {
        return ACT2861_READ_FAIL;
    }
    *Output_Current_Value = klim*0.7633*(Raw_value-2048)/RCS_OUT/ROLIM;                      //IBAT = klim*0.7633*( ADC_OUT[13:2]-2048)/RCS_OUT/ROLIM
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_TH_Pin
 * 
 * @brief   This function will read value TH Pin of ACT2861.
 * 
 * @param   uint8_t *TH_Pin_Value - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_TH_Pin(float *TH_Pin_Value)
{
    uint16_t Raw_value = 0;
    if(Configure_ADC_Mode(SCAN_SPECIFIC_CHANNEL_ONESHOT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Configure_ADC_Channel(TH_PIN) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Enable_ADC() != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(ADC_Wait_Data_Ready() != ACT2861_READ_SUCCESS)                                //Wait till ADC data ready (bounded).
    {
        return ACT2861_READ_FAIL;
    }

    Raw_value = Read_ADC();
    if(Raw_value > ADC_MAX_VALUE)
    {
        return ACT2861_READ_FAIL;
    }
    *TH_Pin_Value = 0.003053*(Raw_value-2048);                                       //VTH = 0.003053*( ADC_OUT[13:2]-2048)
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Die_Temperature
 * 
 * @brief   This function will read value Die Temperature of ACT2861.
 * 
 * @param   uint8_t *ADC_Pin_data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Die_Temperature(float *Die_Temperature_Value)
{
    uint16_t Raw_value = 0;
    if(Configure_ADC_Mode(SCAN_SPECIFIC_CHANNEL_ONESHOT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Configure_ADC_Channel(DIE_TEMPERATURE) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Enable_ADC() != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(ADC_Wait_Data_Ready() != ACT2861_READ_SUCCESS)                                         //Wait till ADC data ready (bounded).
    {
        return ACT2861_READ_FAIL;
    }

    Raw_value = Read_ADC();
    if(Raw_value > ADC_MAX_VALUE)
    {
        return ACT2861_READ_FAIL;
    }
    *Die_Temperature_Value = 0.2707* Raw_value - 809.49;                                      //TJ = 0.2707* ADC_OUT[13:2] - 809.49    
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_ADC_Pin
 * 
 * @brief   This function will read value of ADC Pin of ACT2861.
 * 
 * @param   uint8_t *ADC_Pin_data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_ADC_Pin(float *ADC_Pin_data)
{
    uint16_t Raw_value = 0;
    if(Configure_ADC_Mode(SCAN_SPECIFIC_CHANNEL_ONESHOT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Configure_ADC_Channel(ADC_INPUT) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(Enable_ADC() != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    if(ADC_Wait_Data_Ready() != ACT2861_READ_SUCCESS)                                         //Wait till ADC data ready (bounded).
    {
        return ACT2861_READ_FAIL;
    }

    Raw_value = Read_ADC();
    if(Raw_value > ADC_MAX_VALUE)
    {
        return ACT2861_READ_FAIL;
    }
    *ADC_Pin_data = 0.01527*(Raw_value-2048);                                               //VADC = 0.001527*(ADC_OUT[13:2]-2048)
    return ACT2861_READ_SUCCESS;
}

/************************* Functions to Read/Write Charger Control 1 Register of ACT2861 ******************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Charger_Control_1
 * 
 * @brief   This function will read value of ACT2861_Read_Charger_Control_1 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Charger_Control_1(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");        
        return ACT2861_READ_FAIL;
    }

    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Deglitch
 * 
 * @brief   This function will read value of Deglitch of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *                          0: No Deglitch on OV
 *                          1: Deglitch of 40msec 
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Deglitch(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &ACT2861_I2C_Registers_Charger_Control_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Charger_Control_1, BIT_7))
    {
        *data = true;
    }
    else
    {
        *data = false;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Battery_Short_Voltage_threshold
 * 
 * @brief   This function will read value of Battery Short voltage threshold of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          000: 4V     ( 2X2V )
 *          001: 5V     ( 2X2.5V )
 *          010: 6V     ( 3X2V)
 *          011: 7.5V   ( 3X2.5V)
 *          100: 8V     ( 4X2V )
 *          101: 10V    ( 4X2.5V )
 *          110: 10V    ( 5X2V )
 *          111: 12.5V  ( 5X2.5V)
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Battery_Short_Voltage_threshold(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &ACT2861_I2C_Registers_Charger_Control_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = (ACT2861_I2C_Registers_Charger_Control_1 & BATTERY_SHORT_VOLTAGE_TH_READ_BITS)>>BIT_4;
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Battery_Short_Current
 * 
 * @brief   This function will read value of Battery charge current of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          00: 1%
 *          01: 2%
 *          10: 4%
 *          11: 8%
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Battery_Short_Current(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &ACT2861_I2C_Registers_Charger_Control_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = (ACT2861_I2C_Registers_Charger_Control_1 & BATTERY_SHORT_CURRENT_READ_BITS)>>BIT_2;
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Regulation_Voltage_Override
 * 
 * @brief   This function will read value of VREG Override setting of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Regulation_Voltage_Override(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &ACT2861_I2C_Registers_Charger_Control_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    
    *data = (ACT2861_I2C_Registers_Charger_Control_1 & VREG_OVERRIDE)>>BIT_1;
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Regulation_Voltage_Select
 * 
 * @brief   This function will read value of the VREG input power source of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          0: VIN Supply
 *          1: VBAT Supply
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Regulation_Voltage_Select(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &ACT2861_I2C_Registers_Charger_Control_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = (ACT2861_I2C_Registers_Charger_Control_1 & VREG_SELECT);
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Charger_Control_1
 * 
 * @brief   This function will write the value to the Write Charger Control 1 register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the Write Charger Control 1 register of ACT2861 with.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Charger_Control_1(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Deglitch
 * 
 * @brief   This function will write the value of Deglitch of ACT2861.
 * 
 * @param   uint8_t Value:
 *          0: No Deglitch on OV
 *          1: Deglitch of 40msec
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Deglitch(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }

    if(Value == true)
    {
        bitset(Write_Data,BIT_7);
    }
    else
    {
        bitclear(Write_Data,BIT_7);
    }
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }

    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Battery_Short_Voltage_threshold
 * 
 * @brief   This function will write the value of Battery Short voltage threshold of ACT2861.
 * 
 * @param   ACT2861_VBAT_SHORT_t:  Enum to select the Battery Short voltage threshold.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Battery_Short_Voltage_threshold(ACT2861_VBAT_SHORT_t ACT2861_VBAT_SHORT)
{
    if(ACT2861_VBAT_SHORT > Voltage_Max)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }

    Write_Data = (Write_Data & BATTERY_SHORT_VOLTAGE_TH_WRITE_BITS) | (ACT2861_VBAT_SHORT << BIT_4);
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Battery_Short_Current
 * 
 * @brief   This function will write the value of Battery Short voltage threshold of ACT2861.
 * 
 * @param   ACT2861_VBAT_SHORT_CURRENT_t: Enum to select the Battery charge current when VBAT less than VBAT Short Voltage.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Battery_Short_Current(ACT2861_VBAT_SHORT_CURRENT_t ACT2861_VBAT_SHORT_CURRENT)
{
    if(ACT2861_VBAT_SHORT_CURRENT > Percentage_Max)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }

    Write_Data = (Write_Data & BATTERY_SHORT_CURRENT_WRITE_BITS) | (ACT2861_VBAT_SHORT_CURRENT << BIT_2);
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Regulation_Voltage_Override
 * 
 * @brief   This function will write value of VREG Override setting of ACT2861.
 * 
 * @return  uint8_t Value:
 *          0: Automatic Control
 *          1: Manual Control
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Regulation_Voltage_Override(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }

    if(Value == true)
    {
        bitset(Write_Data,BIT_1);
    }
    else
    {
        bitclear(Write_Data,BIT_1);
    }
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Regulation_Voltage_Select
 * 
 * @brief   This function will write the value of the VREG input power source of ACT2861.
 * 
 * @param   uint8_t Value:
 *          0: VIN Supply
 *          1: VBAT Supply
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Regulation_Voltage_Select(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_1, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }


    if(Value == true)
    {
        bitset(Write_Data,BIT_0);
    }
    else
    {
        bitclear(Write_Data,BIT_0);
    }
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_1, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/************************* Functions to Read/Write Charger Control 2 Register of ACT2861 ******************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Charger_Control_2
 * 
 * @brief   This function will read value of ACT2861_Read_Charger_Control_1 register of ACT2861.
 *
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Charger_Control_2(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_2, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Lower_Current_Limit_Setting
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will be the bit status of Lower Current Limit Setting.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Lower_Current_Limit_Setting(uint8_t *data)
{    
	uint8_t ACT2861_I2C_Registers_Charger_Control_2 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, &ACT2861_I2C_Registers_Charger_Control_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Charger_Control_2, BIT_7))
    {
        *data = true;
    }
    else
    {
        *data = false;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Converter_Enable
 * 
 * @brief   This function will read value of Converter Enable of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will be the bit status of Converter Enable.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Converter_Enable(uint8_t *data)
{    
	uint8_t ACT2861_I2C_Registers_Charger_Control_2 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, &ACT2861_I2C_Registers_Charger_Control_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Charger_Control_2, BIT_6))
    {
        *data = true;
    }
    else
    {
        *data = false;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Btr_Path_Imp_Comp_Voltage
 * 
 * @brief   This function will read value of Battery path impedance compensation voltage clamp.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will return the value of Battery path impedance compensation voltage.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Btr_Path_Imp_Comp_Voltage(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_2 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_2, &ACT2861_I2C_Registers_Charger_Control_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = (ACT2861_I2C_Registers_Charger_Control_2 & BAT_PATH_COMP_VCLAMP_READ_BITS)>>BIT_3;
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Btr_Chrg_Path_Imp_Voltage
 * 
 * @brief   This function will read value of Battery Charging path impedance compensation.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will be the value of Battery Charging path impedance compensation.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Btr_Chrg_Path_Imp_Voltage(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_2 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_2, &ACT2861_I2C_Registers_Charger_Control_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = (ACT2861_I2C_Registers_Charger_Control_2 & BAT_PATH_COMP_READ_BITS);
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Charger_Control_2
 * 
 * @brief   This function will write the value to the Write Charger Control 2 register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the Write Charger Control 2 register of ACT2861 with.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Charger_Control_2(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Lower_Current_Limit_Setting
 * 
 * @brief   This function will write value of Lower Current Limit Setting of ACT2861.
 * 
 * @param   uint8_t Value - Value of the Lower Current Limit Setting of ACT2861.
 * 
 * @return  This will return
 *          -ACT2861_WRITE_SUCCESS - If written successfully.
 *          -ACT2861_WRITE_FAIL    - If write fail.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Lower_Current_Limit_Setting(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }

    if(Value == true)
    {
        bitset(Write_Data, BIT_7);
    }
    else
    {
        bitclear(Write_Data, BIT_7);
    }

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Converter_Enable
 * 
 * @brief   This function will write value of Converter to be enabled or not.
 * 
 * @param   uint8_t Value - True/False - Converter to be enabled or not.
 * 
 * @return  This will return
 *          -ACT2861_WRITE_SUCCESS - If written successfully.
 *          -ACT2861_WRITE_FAIL    - If write fail.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Converter_Enable(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }

    if(Value == true)
    {
        bitset(Write_Data,BIT_6);
    }
    else
    {
        bitclear(Write_Data,BIT_6);
    }
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Btr_Path_Imp_Comp_Voltage
 * 
 * @brief   This function will write the value of Battery path impedance compensation voltage clamp.
 * 
 * @param   ACT2861_BAT_PATH_COMP_VCLAMP_t: Enum to select the Battery path impedance compensation voltage clamp.
 * 
 * @return  This will return
 *          -ACT2861_WRITE_SUCCESS - If written successfully.
 *          -ACT2861_WRITE_FAIL    - If write fail.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Btr_Path_Imp_Comp_Voltage(ACT2861_BAT_PATH_COMP_VCLAMP_t ACT2861_BAT_PATH_COMP_VCLAMP)
{
    if(ACT2861_BAT_PATH_COMP_VCLAMP > Impedance_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    Write_Data = (Write_Data & BAT_PATH_COMP_VCLAMP_WRITE_BITS) | (ACT2861_BAT_PATH_COMP_VCLAMP<<BIT_3);
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Btr_Chrg_Path_Imp_Voltage
 * 
 * @brief   This function will write the value of Battery Charging path impedance compensation.
 * 
 * @param   ACT2861_BAT_PATH_COMP_t: Enum to select the Battery Charging path impedance compensation.
 * 
 * @return  This will return
 *          -ACT2861_WRITE_SUCCESS - If written successfully.
 *          -ACT2861_WRITE_FAIL    - If write fail.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Btr_Chrg_Path_Imp_Voltage(ACT2861_BAT_PATH_COMP_t ACT2861_BAT_PATH_COMP)
{
    if(ACT2861_BAT_PATH_COMP > Charging_Path_Impedance_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

	uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, &Write_Data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_1 register.\n");
        return ACT2861_READ_FAIL;
    }

    Write_Data = (Write_Data & BAT_PATH_COMP_WRITE_BITS) | (ACT2861_BAT_PATH_COMP);
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_2, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/************************* Functions to Read/Write Charger Control 3 Register of ACT2861 ******************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Charger_Control_3
 * 
 * @brief   This function will read the Charger Control 3 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Charger_Control_3(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_3, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_3 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Recharge_Voltage
 * 
 * @brief   This function will read the value of Recharge Voltage of ACT2861.
 * 
 * @param   uint8_t *Recharge_voltage_value_Val - Pointer to the variable in which the value needs to be updated.
 *          000: 200mV
 *          001: 300mV
 *          010: 400mV
 *          011: 450mV
 *          100: 500mV
 *          101: 600mV
 *          110: 750mV
 *          111: 800mV
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Recharge_Voltage(uint8_t *Recharge_voltage_value_Val)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_3 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, &ACT2861_I2C_Registers_Charger_Control_3, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_3 register.\n");
        return ACT2861_READ_FAIL;
    }    
    *Recharge_voltage_value_Val = ((ACT2861_I2C_Registers_Charger_Control_3 & RECHARGE_VOLTAGE_READ_BITS) >> BIT_5);

    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Startup_Delay_Timer
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          00: No delay
 *          01: 220ms
 *          10: 500ms
 *          11: 1.3s
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Startup_Delay_Timer(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_3 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, &ACT2861_I2C_Registers_Charger_Control_3, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_3 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = ((ACT2861_I2C_Registers_Charger_Control_3 & STARTUP_DELAY_TIMER_READ_BITS)>>BIT_3);
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Disable_Charge_VREG_On_Fault
 * 
 * @brief   This function will read value of Disable Charge VREG On Fault of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will return the status of Disable Charge VREG On Fault.
 *          0 - Enable
 *          1 - Disable
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Disable_Charge_VREG_On_Fault(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_3 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_3, &ACT2861_I2C_Registers_Charger_Control_3, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_3 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = ((ACT2861_I2C_Registers_Charger_Control_3 & DISABLE_CHARGE_MODE_ON_FAULT_READ_BITS)>>BIT_2);
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Good_Indicator_Voltage
 * 
 * @brief   This function will read value of Battery good threshold of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          00: VBAT_LOW + 0.4V
 *          01: VBAT_LOW + 0.6V
 *          10: VBAT_LOW + 0.8V
 *          11: VBAT_LOW + 1.0V
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Good_Indicator_Voltage(uint8_t *data)
{
	uint8_t ACT2861_I2C_Registers_Charger_Control_3 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_CHARGER_CONTROL_3, &ACT2861_I2C_Registers_Charger_Control_3, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_3 register.\n");
        return ACT2861_READ_FAIL;
    }
    *data = (ACT2861_I2C_Registers_Charger_Control_3 & GOOD_INDICATOR_VOLTAGE_READ_BITS);
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Charger_Control_3
 * 
 * @brief   This function will write the value to the Write Charger Control 3 register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the Write Charger Control 3 register of ACT2861 with.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Charger_Control_3(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Recharge_Voltage
 * 
 * @brief   This function is used to write the value to the Recharge Voltage of ACT2861.
 * 
 * @param   ACT2861_RECHARGE_VOLTAGE_t: Enum to select the battery voltage below VTERM restarts charging.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Recharge_Voltage(ACT2861_RECHARGE_VOLTAGE_t ACT2861_RECHARGE_VOLTAGE)
{
    if(ACT2861_RECHARGE_VOLTAGE > Voltage_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, &Write_Data, 1) != ACT2861_READ_SUCCESS)
	{
		printf("Error in Reading Charger_Control_3 register.\n");
		return ACT2861_READ_FAIL;
	}

    Write_Data = (Write_Data & RECHARGE_VOLTAGE_WRITE_BITS) | (ACT2861_RECHARGE_VOLTAGE<<BIT_5);

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Recharge_Voltage
 * 
 * @brief   This function is used to write the value of Startup Delay Timer of ACT2861.
 * 
 * @param   ACT2861_STARTUP_DELAY_TIMER_t: Enum to select the Delay time to start the charger.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Startup_Delay_Timer(ACT2861_STARTUP_DELAY_TIMER_t ACT2861_STARTUP_DELAY_TIMER)
{
    if(ACT2861_STARTUP_DELAY_TIMER > Time_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, &Write_Data, 1) != ACT2861_READ_SUCCESS)
	{
		printf("Error in Reading Charger_Control_3 register.\n");
		return ACT2861_READ_FAIL;
	}

    Write_Data = (Write_Data & STARTUP_DELAY_TIMER_WRITE_BITS) | (ACT2861_STARTUP_DELAY_TIMER<<BIT_3);

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Disable_Charge_VREG_On_Fault
 * 
 * @brief   This function is used to Enable/Disable Charge VREG On Fault of ACT2861.
 * 
 * @param   uint8_t Value:
 *          0 - Enable
 *          1 - Disable
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Disable_Charge_VREG_On_Fault(uint8_t Value)
{
    if(Value > 1)
    {
    	return ACT2861_INVALID_DATA;
    }
    uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, &Write_Data, 1) != ACT2861_READ_SUCCESS)
	{
		printf("Error in Reading Charger_Control_3 register.\n");
		return ACT2861_READ_FAIL;
	}

    if(Value == true)
    {
        bitset(Write_Data,BIT_2);
    }
    else
    {
        bitclear(Write_Data,BIT_2);
    }
    
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Good_Indicator_Voltage
 * 
 * @brief   This function is used to select the Battery Good threshold reference of ACT2861.
 * 
 * @param   ACT2861_GOOD_INDICATOR_VOLTAGE_t: Enum to select the Battery Good threshold reference to VBAT_LOW.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Good_Indicator_Voltage(ACT2861_GOOD_INDICATOR_VOLTAGE_t ACT2861_GOOD_INDICATOR_VOLTAGE)
{
    if(ACT2861_GOOD_INDICATOR_VOLTAGE > VBAT_LOW_PLUS_MAX)
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t Write_Data = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, &Write_Data, 1) != ACT2861_READ_SUCCESS)
	{
		printf("Error in Reading Charger_Control_3 register.\n");
		return ACT2861_READ_FAIL;
	}

    Write_Data = (Write_Data & GOOD_INDICATOR_VOLTAGE_WRITE_BITS) | (ACT2861_GOOD_INDICATOR_VOLTAGE);
    
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_CHARGER_CONTROL_3, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/************************* Functions to Read/Write Fast charge current Register of ACT2861 **************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Fast_Charge_Current
 * 
 * @brief   This function will Read the Fast charge current value of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Fast_Charge_Current(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAST_CHARGE_CURRENT, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Charger_Control_3 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Fast_Charge_Current
 * 
 * @brief   This function will Write the Fast charge current value of ACT2861.
 * 
 * @param   uint8_t Percentage: Percentage value to set Fast charge current of ACT2861.
 *          Range: 1% (000_0001) to 100% (110_0100)
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Fast_Charge_Current(uint8_t Percentage)
{
    if(Percentage > 100)
    {
    	return ACT2861_INVALID_DATA;
    }
    
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_FAST_CHARGE_CURRENT, Percentage) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/************************* Function to Read/write the Battery Regulation Voltage 1 register of ACT2861 **************************/
/**************************************************************************************************************
 * @fn      ACT2861_Write_Battery_Regulation_Voltage_1
 * 
 * @brief   This function will write the value to the Battery Regulation Voltage 1 register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the Battery Regulation Voltage 1 register of ACT2861 with.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Battery_Regulation_Voltage_1(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_BATTERY_REGULATION_VOLTAGE_1, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Battery_Regulation_Voltage_1
 * 
 * @brief   This function will read the Battery Regulation Voltage 1 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Battery_Regulation_Voltage_1(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_REGULATION_VOLTAGE_1, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ACT2861_Battery_Regulation_Voltage_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_VREG_Output_Voltage
 * 
 * @brief   This function will read the VREG Output Voltage of ACT2861.
 * 
 * @param   float *VREG_Output_Voltage: Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VREG_Output_Voltage(float *VREG_Output_Voltage_Val)
{
    uint16_t Output_Voltage = false;
    uint8_t Btr_reg_v1 = false;

    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_REGULATION_VOLTAGE_1, &Btr_reg_v1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ACT2861_Battery_Regulation_Voltage_1 register.\n");
        return ACT2861_READ_FAIL;
    }    
    Output_Voltage = (Btr_reg_v1 & VREG_OUTPUT_VOLTAGE_READ_BITS);

    if(bitcheck(Output_Voltage,BIT_8))
    	*VREG_Output_Voltage_Val += VREG_1600mv;
    if(bitcheck(Output_Voltage,BIT_7))
    	*VREG_Output_Voltage_Val += VREG_800mv;
    if(bitcheck(Output_Voltage,BIT_6))
    	*VREG_Output_Voltage_Val += VREG_400mv;
    if(bitcheck(Output_Voltage,BIT_5))
    	*VREG_Output_Voltage_Val += VREG_200mv;
    if(bitcheck(Output_Voltage,BIT_4))
    	*VREG_Output_Voltage_Val += VREG_100mv;

    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_VREG_Output_Voltage
 * 
 * @brief   This function will update the value of VREG Output Voltage of ACT2861.
 * 
 * @param   float VREG_Output_Voltage: Value of VREG Output Voltage ro set.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_VREG_Output_Voltage(float VREG_Output_Voltage)
{
    if( (VREG_Output_Voltage < RANGE_2) || (VREG_Output_Voltage > 5.1))
    	return ACT2861_INVALID_DATA;

    VREG_Output_Voltage = (VREG_Output_Voltage - OFFSET_2);

    uint16_t mv_to_Write = 0;
    mv_to_Write = (int)(VREG_Output_Voltage * 1000) + (VREG_Output_Voltage - mv_to_Write);
    uint8_t Voltage = 0;
    
    while(mv_to_Write != 0)
    {
        if(mv_to_Write >= 1600)
        {
            bitset(Voltage,BIT_7);
            mv_to_Write = (mv_to_Write-1600);
        }
        else if(mv_to_Write >= 800)
        {
            bitset(Voltage,BIT_6);
            mv_to_Write = (mv_to_Write-800);
        }
        else if(mv_to_Write >= 400)
        {
            bitset(Voltage,BIT_5);
            mv_to_Write = (mv_to_Write-400);
        }
        else if(mv_to_Write >= 200)
        {
            bitset(Voltage,BIT_4);
            mv_to_Write = (mv_to_Write-200);
        }
        else if(mv_to_Write >= 100)
        {
            bitset(Voltage,BIT_3);
            mv_to_Write = (mv_to_Write-100);
        }
        else if(mv_to_Write < 100)
        {
            mv_to_Write = 0;
        }
    }

    uint8_t ACT2861_I2C_Registers_Battery_Regulation_Voltage_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_REGULATION_VOLTAGE_1, &ACT2861_I2C_Registers_Battery_Regulation_Voltage_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ACT2861_Battery_Regulation_Voltage_1 register.\n");
        return ACT2861_READ_FAIL;
    }

    ACT2861_I2C_Registers_Battery_Regulation_Voltage_1 |= Voltage;
    if(ACT2861_Write_Battery_Regulation_Voltage_1(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;    
    }
    return ACT2861_WRITE_SUCCESS;    
}

/********************** Function to Read/write the Battery Regulation Voltage 1 register of ACT2861 *****************************/
/**************************************************************************************************************
 * @fn      ACT2861_Write_Battery_Regulation_Voltage_2
 * 
 * @brief   This function will write the value to the Battery Regulation Voltage 2 register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the Battery Regulation Voltage 2 register of ACT2861 with.
 * 
 * @return Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Battery_Regulation_Voltage_2(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_BATTERY_REGULATION_VOLTAGE_2, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Battery_Regulation_Voltage_2
 * 
 * @brief   This function will read the Battery Regulation Voltage 2 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Battery_Regulation_Voltage_2(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_REGULATION_VOLTAGE_2, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ACT2861_Read_Battery_Regulation_Voltage_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Termination_Voltage
 * 
 * @brief   This function will read the Termination Voltage of ACT2861.
 * 
 * @param   float *Termination_Voltage_Value - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Termination_Voltage(float *Termination_Voltage_Value)
{
    uint16_t Charge_Voltage = false;
    uint8_t Btr_reg_v1 = false,Btr_reg_v2 = false;

    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_REGULATION_VOLTAGE_1, &Btr_reg_v1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Battery_Regulation_Voltage_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_REGULATION_VOLTAGE_2, &Btr_reg_v2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Battery_Regulation_Voltage_2 register.\n");
        return ACT2861_READ_FAIL;
    }
    Charge_Voltage = Btr_reg_v1&VREG_OUTPUT_VOLTAGE_WRITE_BITS;
    Charge_Voltage = ((Charge_Voltage<<BIT_8) | (Btr_reg_v2));

    if(bitcheck(Charge_Voltage,BIT_10)) *Termination_Voltage_Value += VTERM_10240mv;
    if(bitcheck(Charge_Voltage,BIT_9))  *Termination_Voltage_Value += VTERM_5120mv;
    if(bitcheck(Charge_Voltage,BIT_8))  *Termination_Voltage_Value += VTERM_2560mv;
    if(bitcheck(Charge_Voltage,BIT_7))  *Termination_Voltage_Value += VTERM_1280mv;
    if(bitcheck(Charge_Voltage,BIT_6))  *Termination_Voltage_Value += VTERM_640mv;
    if(bitcheck(Charge_Voltage,BIT_5))  *Termination_Voltage_Value += VTERM_320mv;
    if(bitcheck(Charge_Voltage,BIT_4))  *Termination_Voltage_Value += VTERM_160mv;
    if(bitcheck(Charge_Voltage,BIT_3))  *Termination_Voltage_Value += VTERM_80mv;
    if(bitcheck(Charge_Voltage,BIT_2))  *Termination_Voltage_Value += VTERM_40mv;
    if(bitcheck(Charge_Voltage,BIT_1))  *Termination_Voltage_Value += VTERM_20mv;
    if(bitcheck(Charge_Voltage,BIT_0))  *Termination_Voltage_Value += VTERM_10mv;

    *Termination_Voltage_Value = (*Termination_Voltage_Value/1000)+OFFSET_5;                   //milivolt to volt converted value.
    return ACT2861_READ_SUCCESS;
}
    
/**************************************************************************************************************
 * @fn      ACT2861_Write_Termination_Voltage
 * 
 * @brief   This function will write the Termination Voltage of ACT2861.
 * 
 * @param   float Charge_Voltage: Value to update the Termination Voltage of ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Termination_Voltage(float Charge_Voltage)
{
    if( (Charge_Voltage < RANGE_5) || (Charge_Voltage > 22.5))
    {
    	return ACT2861_INVALID_DATA;
    }

    uint8_t ACT2861_I2C_Registers_Battery_Regulation_Voltage_1 = 0;
    uint8_t ACT2861_I2C_Registers_Battery_Regulation_Voltage_2 = 0;
    uint16_t mv_to_Write = 0;

    Charge_Voltage = (Charge_Voltage - OFFSET_5);              //Range: 5V to 22.5V    
    mv_to_Write = (int)(Charge_Voltage * 1000);

    //Read existing values.
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_REGULATION_VOLTAGE_1, &ACT2861_I2C_Registers_Battery_Regulation_Voltage_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ACT2861_Battery_Regulation_Voltage_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    bitclear(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1,BIT_0);
    bitclear(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1,BIT_1);
    bitclear(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1,BIT_2);

    while(mv_to_Write != 0)
    {
        if(mv_to_Write >= 10240)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1,BIT_2);
            mv_to_Write = (mv_to_Write-10240);
        }
        else if(mv_to_Write >= 5120)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1,BIT_1);
            mv_to_Write = (mv_to_Write-5120);                                            
        }
        else if(mv_to_Write >= 2560)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1,BIT_0);
            mv_to_Write = (mv_to_Write-2560);
        }
        else if(mv_to_Write >= 1280)
        {       
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_7);
            mv_to_Write = (mv_to_Write-1280);
        }
        else if(mv_to_Write >= 640)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_6);
            mv_to_Write = (mv_to_Write-640);
        }
        else if(mv_to_Write >= 320)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_5);
            mv_to_Write = (mv_to_Write-320);
        }
        else if(mv_to_Write >= 160)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_4);
            mv_to_Write = (mv_to_Write-160);
        }
        else if(mv_to_Write >= 80)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_3);
            mv_to_Write = (mv_to_Write-80);
        }
        else if(mv_to_Write >= 40)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_2);
            mv_to_Write = (mv_to_Write-40);
        }
        else if(mv_to_Write >= 20)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_1);
            mv_to_Write = (mv_to_Write-20);
        }                
        else if(mv_to_Write >= 10)
        {
            bitset(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2,BIT_0);
            mv_to_Write = (mv_to_Write-10);
        }
        else if(mv_to_Write < 10)
        {
            mv_to_Write = 0;
        }
    }
    if (ACT2861_Write_Battery_Regulation_Voltage_1(ACT2861_I2C_Registers_Battery_Regulation_Voltage_1) != ACT2861_WRITE_SUCCESS)
    {
    	return ACT2861_WRITE_FAIL;
    }
    if (ACT2861_Write_Battery_Regulation_Voltage_2(ACT2861_I2C_Registers_Battery_Regulation_Voltage_2) != ACT2861_WRITE_SUCCESS)
    {
    	return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/********************** Function to Read and write the Battery Low Voltage register of ACT2861 *********************************/
/**************************************************************************************************************
 * @fn      ACT2861_Write_Battery_Low_Voltage
 * 
 * @brief   This function will write the battery Low/Precharge Voltage of ACT2861.
 * 
 * @param   float Low_voltage: Value to update the battery Low/Precharge Voltage of ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Battery_Low_Voltage(float Low_voltage)
{
    if( (Low_voltage < RANGE_5) || (Low_voltage > 15.2))
    {
    	return ACT2861_INVALID_DATA;
    }

    Low_voltage = (Low_voltage - OFFSET_5);                                         //Range: 5V (0000000) ~ 15.2V (1111111)
    uint16_t mv_to_Write = (Low_voltage * 1000 * MV_TO_COUNT_MULTIPLIER);           //Voltage to milivoltage conversion.
    uint8_t Low_Voltage_Reg = 0;

    printf("mv_to_Write = %d\n",mv_to_Write);

    while(mv_to_Write > 100)
    {
        if(mv_to_Write >= 6400)
        {
            bitset(Low_Voltage_Reg,BIT_6);
            mv_to_Write = (mv_to_Write-6400);
        }
        else if(mv_to_Write >= 3200)
        {
            bitset(Low_Voltage_Reg,BIT_5);
            mv_to_Write = (mv_to_Write-3200);
        }
        else if(mv_to_Write >= 1600)
        {
            bitset(Low_Voltage_Reg,BIT_4);
            mv_to_Write = (mv_to_Write-1600);
        }
        else if(mv_to_Write >= 800)
        {
            bitset(Low_Voltage_Reg,BIT_3);
            mv_to_Write = (mv_to_Write-800);
        }
        else if(mv_to_Write >= 400)
        {
            bitset(Low_Voltage_Reg,BIT_2);
            mv_to_Write = (mv_to_Write-400);
        }
        else if(mv_to_Write >= 200)
        {
            bitset(Low_Voltage_Reg,BIT_1);
            mv_to_Write = (mv_to_Write-200);
        }
        else if(mv_to_Write >= 100)
        {
            bitset(Low_Voltage_Reg,BIT_0);
            mv_to_Write = (mv_to_Write-100);
        }
    }             
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_BATTERY_LOW_VOLTAGE, Low_Voltage_Reg) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Battery_Low_Voltage
 * 
 * @brief   This function will read the Battery Low Voltage of ACT2861.
 * 
 * @param   float *Battery_Low_Voltage_Val - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Battery_Low_Voltage(float *Battery_Low_Voltage_Val)
{    
    uint8_t Low_Voltage_Value = false;

    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_BATTERY_LOW_VOLTAGE, &Low_Voltage_Value, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Battery_Regulation_Voltage_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(Low_Voltage_Value,BIT_6))  *Battery_Low_Voltage_Val += VBAT_LOW_6400mv;
    if(bitcheck(Low_Voltage_Value,BIT_5))  *Battery_Low_Voltage_Val += VBAT_LOW_3200mv;
    if(bitcheck(Low_Voltage_Value,BIT_4))  *Battery_Low_Voltage_Val += VBAT_LOW_1600mv;
    if(bitcheck(Low_Voltage_Value,BIT_3))  *Battery_Low_Voltage_Val += VBAT_LOW_800mv;
    if(bitcheck(Low_Voltage_Value,BIT_2))  *Battery_Low_Voltage_Val += VBAT_LOW_400mv;
    if(bitcheck(Low_Voltage_Value,BIT_1))  *Battery_Low_Voltage_Val += VBAT_LOW_200mv;
    if(bitcheck(Low_Voltage_Value,BIT_0))  *Battery_Low_Voltage_Val += VBAT_LOW_100mv;
    
    *Battery_Low_Voltage_Val = ((*Battery_Low_Voltage_Val/MV_TO_COUNT_MULTIPLIER)/1000)+OFFSET_5;                   //milivolt to volt converted value.
    return ACT2861_READ_SUCCESS;
}

/****************** Function to Read and write the Pre-Charge & Termination Current register of ACT2861 *************************/
/**************************************************************************************************************
 * @fn      ACT2861_Write_Precharge_and_Termination_Current
 * 
 * @brief   This function will write to the Precharge and Termination Current Register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the register with.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Precharge_and_Termination_Current(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_PRE_TERM_CHARGE_CURRENT, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Precharge_and_Termination_Current
 * 
 * @brief   This function will read the value of Precharge and Termination Current Register of ACT2861.
 * 
 * @param   uint8_t * data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Precharge_and_Termination_Current(uint8_t * data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_PRE_TERM_CHARGE_CURRENT, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Battery_Regulation_Voltage_1 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Precharge_Current
 * 
 * @brief   This function is used to update the Precharge current of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the register with.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Precharge_Current(uint8_t Value)
{
    if((Value < RANGE_5) || (Value > 20))
    {
    	return ACT2861_INVALID_DATA;
    }

    Value = (Value - OFFSET_5);
    uint8_t Read_Data = 0;
    if (ACT2861_Read_Precharge_and_Termination_Current(&Read_Data) == ACT2861_READ_FAIL)
    {
    	return ACT2861_READ_FAIL;
    }
    uint8_t Write_Data = Read_Data;
    Write_Data = (Write_Data & PRECHARGE_CURRENT_WRITE_BITS) | (Value << BIT_4);

    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_PRE_TERM_CHARGE_CURRENT, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Precharge_Current
 * 
 * @brief   This function will read the value of Precharge Current of ACT2861.
 * 
 * @param   uint8_t *Precharge_Current_Val - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Precharge_Current(uint8_t *Precharge_Current_Val)
{
	uint8_t ACT2861_I2C_Registers_Pre_charge_N_Termination_current = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_PRE_TERM_CHARGE_CURRENT, &ACT2861_I2C_Registers_Pre_charge_N_Termination_current, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ACT2861_Read_Precharge_Current.\n");
        return ACT2861_READ_FAIL;
    }    
    *Precharge_Current_Val = (((ACT2861_I2C_Registers_Pre_charge_N_Termination_current & PRECHARGE_CURRENT_READ_BITS) >> BIT_4) + OFFSET_5);

    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Termination_Current
 * 
 * @brief   This function is used to update the Termination current of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the register with.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Termination_Current(uint8_t Value)
{
    if((Value < RANGE_5) || (Value > 20))
    {
    	return ACT2861_INVALID_DATA;
    }

    Value = (Value - OFFSET_5);
    uint8_t Read_Data = 0;
    if (ACT2861_Read_Precharge_and_Termination_Current(&Read_Data) == ACT2861_READ_FAIL)
    {
    	return ACT2861_READ_FAIL;
    }
    uint8_t Write_Data = Read_Data;
    Write_Data = (Write_Data & TERMINATION_CURRENT_WRITE_BITS) | (Value);
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_PRE_TERM_CHARGE_CURRENT, Write_Data) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Termination_Current
 * 
 * @brief   This function will read the value of Termination Current of ACT2861.
 * 
 * @param   uint8_t *Termination_Current_Val - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Termination_Current(uint8_t *Termination_Current_Val)
{
	uint8_t ACT2861_I2C_Registers_Pre_charge_N_Termination_current = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_PRE_TERM_CHARGE_CURRENT, &ACT2861_I2C_Registers_Pre_charge_N_Termination_current, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading ACT2861_Read_Precharge_Current.\n");
        return ACT2861_READ_FAIL;
    }
    *Termination_Current_Val = ((ACT2861_I2C_Registers_Pre_charge_N_Termination_current & TERMINATION_CURRENT_READ_BITS) + OFFSET_5);
    return ACT2861_READ_SUCCESS;
}

/********************** Function to Read/write the IRQ/OTG Status register of ACT2861 ****************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Write_Interrupt_and_OTG_Status
 * 
 * @brief   This function is used to update the IRQ / OTG Status register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the register with.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Interrupt_and_OTG_Status(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_INTERRUPT_AND_OTG_STATUS, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Interrupt_and_OTG_Status
 * 
 * @brief   This function is used to read the value of IRQ / OTG Status register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Interrupt_and_OTG_Status(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_INTERRUPT_AND_OTG_STATUS, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Interrupt and OTG Status register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Set_I2C_Fault_Interrupt
 * 
 * @brief   This function is used to Set I2C Fault Interrupt in ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Set_I2C_Fault_Interrupt(void)
{
	uint8_t ACT2861_I2C_Registers_IRQ_OTG_Status = 0;
    if(ACT2861_Read_Interrupt_and_OTG_Status(&ACT2861_I2C_Registers_IRQ_OTG_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    bitclear(ACT2861_I2C_Registers_IRQ_OTG_Status,7);
    if(ACT2861_Write_Interrupt_and_OTG_Status(ACT2861_I2C_Registers_IRQ_OTG_Status) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Mask_I2C_Fault_Interrupt
 * 
 * @brief   This function is used to Mask the I2C Fault Interrupt in ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Mask_I2C_Fault_Interrupt(void)
{
	uint8_t ACT2861_I2C_Registers_IRQ_OTG_Status = 0;
    if(ACT2861_Read_Interrupt_and_OTG_Status(&ACT2861_I2C_Registers_IRQ_OTG_Status) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    bitset(ACT2861_I2C_Registers_IRQ_OTG_Status ,7);
    if(ACT2861_Write_Interrupt_and_OTG_Status(ACT2861_I2C_Registers_IRQ_OTG_Status) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/****************** Function to Read and Write Fault 1 register of ACT2861 *********************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Faults_1_Register
 * 
 * @brief   This function will read the Faults 1 Register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Faults_1_Register(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Faults_1_Register
 * 
 * @brief   This function is used to update the Faults 1 Register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the register with.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Faults_1_Register(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_FAULT_1, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Mask_nIRQ_Fault
 * 
 * @brief   This function is used to Mask the nIRQ Fault of ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Mask_nIRQ_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(ACT2861_Read_Faults_1_Register(&ACT2861_I2C_Registers_Faults_1) != ACT2861_READ_SUCCESS)
    {
        return ACT2861_READ_FAIL;
    }
    bitset(ACT2861_I2C_Registers_Faults_1,8);
    if(ACT2861_Write_Faults_1_Register(ACT2861_I2C_Registers_Faults_1) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Charge_Timer_Expired_Fault
 * 
 * @brief   This function will read the VBAT LOW or Fast Charge Safety timer has expired.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Timer Expired
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Charge_Timer_Expired_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, &ACT2861_I2C_Registers_Faults_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_1,BIT_6))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_VBAT_Overvoltage_Fault
 * 
 * @brief   This function will read the VBAT Overvoltage Protection Charge Mode of ACT2861.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: VBAT OV
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VBAT_Overvoltage_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, &ACT2861_I2C_Registers_Faults_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_1,BIT_5))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_VREG_Overcurrent_Fault
 * 
 * @brief   This function will read the Overcurrent fault of ACT2861.ated with the value read from ACT2861.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: VREG OC or UVLO 
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VREG_Overcurrent_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, &ACT2861_I2C_Registers_Faults_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_1,BIT_4))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Die_thermal_Shutdown_Fault
 * 
 * @brief   This function will read the fault of Die Thermal Shutdown in Charge modealue read from ACT2861.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Over Temperature
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Die_thermal_Shutdown_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, &ACT2861_I2C_Registers_Faults_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_1,BIT_3))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_FET_Overcurrent_Shutdown_Fault
 * 
 * @brief   This function will read the fault of FET Overcurrent Shutdown in Charge mode.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Input OC
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_FET_Overcurrent_Shutdown_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, &ACT2861_I2C_Registers_Faults_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_1,BIT_2))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_VIN_Overvoltage_Fault
 * 
 * @brief   This function will read the fault of VIN OV in Charge Mode.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Input Over Voltage
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VIN_Overvoltage_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, &ACT2861_I2C_Registers_Faults_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_1,BIT_1))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_VIN_Undervoltage_Fault
 * 
 * @brief   This function will read the fault of VIN UV in Charge Mode.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Charge VIN Under Voltage
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VIN_Undervoltage_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_1 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_1, &ACT2861_I2C_Registers_Faults_1, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 1 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_1,BIT_0))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/****************** Function to Read and Write Fault 2 register of ACT2861 *********************************/

/**************************************************************************************************************
 * @fn      ACT2861_Read_Faults_2_Register
 * 
 * @brief   This function will read the Faults 2 Register of ACT2861.
 * 
 * @param   uint8_t * data - Pointer to the variable in which the value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Faults_2_Register(uint8_t *data)
{
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_2, data, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 2 register.\n");
        return ACT2861_READ_FAIL;
    }
    return ACT2861_READ_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Write_Faults_2_Register
 * 
 * @brief   This function is used to update the Faults 2 Register of ACT2861.
 * 
 * @param   uint8_t Value: Value to update the register with.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Faults_2_Register(uint8_t Value)
{
    if(act2861_register_write_byte(ACT2861_SENSOR_ADDR, ACT2861_FAULT_2, Value) != ACT2861_WRITE_SUCCESS)
    {
        return ACT2861_WRITE_FAIL;
    }
    return ACT2861_WRITE_SUCCESS;
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Watchdog_Fault
 * 
 * @brief   This function will read the Watchdog Fault of ACT2861.
 *          The variable "ACT2861_I2C_Registers.Faults_2" will be updated with the value read from ACT2861.
 * 
 * @return  uint8_t:    0: No Fault
 *                      1: Watchdog Fault
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Watchdog_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_2 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_2, &ACT2861_I2C_Registers_Faults_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 2 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_2,BIT_8))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_I2C_Fault
 * 
 * @brief   This function will read the I2C Fault of ACT2861.
 *          The variable "ACT2861_I2C_Registers.Faults_2" will be updated with the value read from ACT2861.
 * 
 * @return  uint8_t:    0: No Fault
 *                      1: I2C Fault
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_I2C_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_2 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_2, &ACT2861_I2C_Registers_Faults_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 2 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_2,BIT_1))
    {
        return true;
    }
    else
    {
        return false;
    }
}

/**************************************************************************************************************
 * @fn      ACT2861_Read_Dead_Battery_Fault
 * 
 * @brief   This function will read the Dead battery Fault of ACT2861.
 *          The variable "ACT2861_I2C_Registers.Faults_2" will be updated with the value read from ACT2861.
 * 
 * @return  uint8_t:    0: Battery above 3V
 *                      1: Battery below 3V
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Dead_Battery_Fault(void)
{
	uint8_t ACT2861_I2C_Registers_Faults_2 = 0;
    if(act2861_register_read(ACT2861_SENSOR_ADDR,ACT2861_FAULT_2, &ACT2861_I2C_Registers_Faults_2, 1) != ACT2861_READ_SUCCESS)
    {
        printf("Error in Reading Faults 2 register.\n");
        return ACT2861_READ_FAIL;
    }
    if(bitcheck(ACT2861_I2C_Registers_Faults_2,BIT_0))
    {
        return true;
    }
    else
    {
        return false;
    }
}
