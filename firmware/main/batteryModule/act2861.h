/**********************************************************************************************************************
* @file     ACT2861.h
* @author   Pritesh Soni
* @date     2 June 2023
* @brief    ACT2861.h contains all APIs declaration and respective Driver layers required header files for necessary
*           declarations and references.
*           TODO:Add file URL here.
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
#ifndef VOLANSYS_ESP32_FW_MAIN_BATTERYMODULE_ACT2861_H_
#define VOLANSYS_ESP32_FW_MAIN_BATTERYMODULE_ACT2861_H_

/**********************************************************************************************************************
* Includes section
*********************************************************************************************************************/
#include <stdio.h>
#include <stdbool.h>
#include "batteryModule/act2861.h"

#include "battery.h"
#include "driver/i2c.h"
#include "common_config.h"
/**********************************************************************************************************************
* Defines section
*********************************************************************************************************************/

/**********************************************************************************************************************
* Macro section, defines with operation and function
*********************************************************************************************************************/
#define ACT2861_SENSOR_ADDR                     (0x24)

#define ACT2861_MASTER_CONTROL_1                (0x00)
#define ACT2861_MASTER_CONTROL_2                (0x01)
#define ACT2861_GENERAL_STATUS                  (0x02)
#define ACT2861_CHARGER_STATUS                  (0x03)
#define ACT2861_FAULT_1                         (0x05)
#define ACT2861_FAULT_2                         (0x06)
#define ACT2861_ADC_OUTPUT_1                    (0x07)
#define ACT2861_ADC_OUTPUT_2                    (0x08)
#define ACT2861_ADC_CONFIG_1                    (0x09)
#define ACT2861_ADC_CONFIG_2                    (0x0A)
#define ACT2861_CHARGER_CONTROL_1               (0x0B)
#define ACT2861_CHARGER_CONTROL_2               (0x0C)
#define ACT2861_CHARGER_CONTROL_3               (0x0D)
#define ACT2861_BATTERY_REGULATION_VOLTAGE_1    (0x11)
#define ACT2861_BATTERY_REGULATION_VOLTAGE_2    (0x12)

#define ACT2861_FAST_CHARGE_CURRENT             (0x18)
#define ACT2861_PRE_TERM_CHARGE_CURRENT         (0x19)
#define ACT2861_BATTERY_LOW_VOLTAGE             (0x1A)

#define ACT2861_INTERRUPT_AND_OTG_STATUS        (0x20)

#define ACT2861_WRITE_SUCCESS 0
#define ACT2861_WRITE_FAIL   -1
#define ACT2861_READ_SUCCESS  0
#define ACT2861_READ_FAIL    -1
#define ACT2861_INVALID_DATA  2      

#define bitset(byte,nbit)   ((byte) |=  (1<<(nbit)))
#define bitclear(byte,nbit) ((byte) &= ~(1<<(nbit)))
#define bitcheck(byte,nbit) ((byte) &   (1<<(nbit)))
/**********************************************************************************************************************
* Typedef section
*********************************************************************************************************************/

/**********************************************************************************************************************
* Enum section
*********************************************************************************************************************/
/**
 * @brief ATC2861_System_Parameters_t: Enum to select the system parameter of ACT2861.
 */
typedef enum                                                               //Channel number as per the ACT2861 datasheet.
{
    INPUT_CURRENT = 0,
    INPUT_VOLTAGE,
    OUTPUT_VOLTAGE,
    OUTPUT_CURRENT,
    TH_PIN,
    DIE_TEMPERATURE,
    ADC_INPUT,
    AGND
}ATC2861_System_Parameters_t;

typedef enum
{
    RESET,
    SCOND,
    SCSUSPEND,
    PCOND,
    PCSUSPEND,
    FASTCHG,
    FCSUSPEND,
    CHGFULL,
    CFSUSPEND,
    CHGTERM,
    CTSUSPEND,
    FAULT
}ATC2861_Charge_State_e;

/**
 * @brief ATC2861_ADC_Mode_t: Enum to select the ADC Conversion Mode of ACT2861 to read the system parameters.
 */
typedef enum
{
    SCAN_SPECIFIC_CHANNEL_REPEATEDLY = 0,
    SCAN_ALL_CHANNELS_REPEATEDLY,
    SCAN_SPECIFIC_CHANNEL_ONESHOT,
    SCAN_ALL_CHANNELS_ONESHOT,
    SCAN_MAX
}ATC2861_ADC_Mode_t;

/**
 * @brief ATC2861_FET_LIMIT_t: Enum to select current limit setting for ALL FETS in any operating mode.
 */
typedef enum
{
    FET_CURRENT_LIMIT_8_5A = 0,
    FET_CURRENT_LIMIT_10A,
    FET_CURRENT_LIMIT_MAX
}ATC2861_FET_LIMIT_t;

/**
 * @brief ATC2861_VIN_OV_RESTART_DELAY_t: Enum to select the delay time to restart in charger mode after Input OV fault has been removed.
 */
typedef enum
{
    VIN_OV_RESTART_DELAY_40_MS = 0,
    VIN_OV_RESTART_DELAY_100_US,
    VIN_OV_RESTART_DELAY_MAX
}ATC2861_VIN_OV_RESTART_DELAY_t;

/**
 * @brief ACT2861_Watchdog_selection_t: Enum to select the I2C Wathdog timer setting. 
 */
typedef enum
{
    Timer_Disable = 0,
    Timer_80_second,
    Timer_160_second,
    Timer_320_second,
    Timer_MAX
}ACT2861_Watchdog_selection_t;

/**
 * @brief ACT2861_VBAT_SHORT_t: Enum to select the Battery Short voltage threshold.
 */
typedef enum
{
    Voltage_4 = 0,      //(2x2V)
    Voltage_5,          //(2x2.5V)    
    Voltage_6,          //(3x2V)
    Voltage_7_5,        //(3x2.5V)    
    Voltage_8,          //(4x2V)
    Voltage_10,         //(4x2.5V)
    Voltage_10_2,       //(5x2V)
    Voltage_12_5,       //(5x2.5V)
    Voltage_Max
}ACT2861_VBAT_SHORT_t;

/**
 * @brief ACT2861_VBAT_SHORT_CURRENT_t: Enum to select the Battery charge current when VBAT less than VBAT Short Voltage.
 */
typedef enum
{
    Percentage_1 = 0,
    Percentage_2,
    Percentage_4,
    Percentage_8,
    Percentage_Max
}ACT2861_VBAT_SHORT_CURRENT_t;

/**
 * @brief ACT2861_BAT_PATH_COMP_VCLAMP_t: Enum to select the Battery path impedance compensation voltage clamp.
 */
typedef enum
{
    Impedance_Disable = 0,
    Impedance_VBAT_plus_60mv,
    Impedance_VBAT_plus_120mv,
    Impedance_VBAT_plus_180mv,
    Impedance_VBAT_plus_240mv,
    Impedance_VBAT_plus_300mv,
    Impedance_VBAT_plus_360mv,
    Impedance_VBAT_plus_420mv,
    Impedance_MAX
}ACT2861_BAT_PATH_COMP_VCLAMP_t;

/**
 * @brief ACT2861_BAT_PATH_COMP_t: Enum to select the Battery Charging path impedance compensation.
 */
typedef enum
{
    Charging_Path_Impedance_Disable = 0,
    Charging_Path_Impedance_20miliohm,
    Charging_Path_Impedance_40miliohm,
    Charging_Path_Impedance_60miliohm,
    Charging_Path_Impedance_80miliohm,
    Charging_Path_Impedance_100miliohm,
    Charging_Path_Impedance_1220miliohm,
    Charging_Path_Impedance_140miliohm,
    Charging_Path_Impedance_MAX
}ACT2861_BAT_PATH_COMP_t;

/**
 * @brief ACT2861_RECHARGE_VOLTAGE_t: Enum to select the battery voltage below VTERM restarts charging.
 */
typedef enum
{
    Voltage_200mv = 0,
    Voltage_300mv,
    Voltage_400mv,
    Voltage_450mv,
    Voltage_500mv,
    Voltage_600mv,
    Voltage_750mv,
    Voltage_800mv,
    Voltage_MAX
}ACT2861_RECHARGE_VOLTAGE_t;

/**
 * @brief ACT2861_STARTUP_DELAY_TIMER_t: Enum to select the Delay time to start the charger.
 */
typedef enum
{
    Time_NO_Delay = 0,
    Time_220ms,
    Time_500ms,
    Time_1_3_s,
    Time_MAX
}ACT2861_STARTUP_DELAY_TIMER_t;

/**
 * @brief ACT2861_GOOD_INDICATOR_VOLTAGE_t: Enum to select the Battery good threshold reference to VBAT_LOW.
 */
typedef enum
{
    VBAT_LOW_Plus_0_4V = 0,
    VBAT_LOW_Plus_0_6V,
    VBAT_LOW_Plus_0_8V,
    VBAT_LOW_Plus_1_0V,
    VBAT_LOW_PLUS_MAX
}ACT2861_GOOD_INDICATOR_VOLTAGE_t;

/**
 * @brief ACT2861_VREG_OUTPUT_VOLTAGE_t: Enum to select the VREG LDO Output Voltage.
 */
typedef enum
{
    VREG_1600mv = 1600,
    VREG_800mv  = 800,
    VREG_400mv  = 400,
    VREG_200mv  = 200,
    VREG_100mv  = 100,
    VREG_MAX
}ACT2861_VREG_OUTPUT_VOLTAGE_t;

/**
 * @brief ACT2861_VTERM_CHARGE_VOLTAGE_t: Enum to select the Charge Voltage.
 */
typedef enum
{
    VTERM_10240mv   = 10240,
    VTERM_5120mv    = 5120,
    VTERM_2560mv    = 2560,
    VTERM_1280mv    = 1280,
    VTERM_640mv     = 640,
    VTERM_320mv     = 320,
    VTERM_160mv     = 160,
    VTERM_80mv      = 80,
    VTERM_40mv      = 40,
    VTERM_20mv      = 20,
    VTERM_10mv      = 10,
    VTERM_MAX
}ACT2861_VTERM_CHARGE_VOLTAGE_t;

/**
 * @brief ACT2861_BATTERY_LOW_VOLTAGE_t: Enum to select the Battery low voltage.
 */
typedef enum
{
    VBAT_LOW_6400mv = 6400,
    VBAT_LOW_3200mv = 3200,
    VBAT_LOW_1600mv = 1600,
    VBAT_LOW_800mv  = 800,
    VBAT_LOW_400mv  = 400,
    VBAT_LOW_200mv  = 200,
    VBAT_LOW_100mv  = 100,
    VBAT_LOW_MAX
}ACT2861_BATTERY_LOW_VOLTAGE_t;

/**********************************************************************************************************************
* Local variable section
*********************************************************************************************************************/

/**********************************************************************************************************************
* Global variable section
*********************************************************************************************************************/

/**********************************************************************************************************************
* Local function declaration section
*********************************************************************************************************************/
/**************************************************************************************************************
 * @fn      ACT2861_Read_Main_Control_1
 * 
 * @brief   This function will read value of Main Control 1 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Main_Control_1(uint8_t *data);

/******************************************************************************
 * @fn      ACT2861_Read_General_Status
 * 
 * @brief   This function will read the general status register(0x02) of ACT2861.
 *
 * @return  ACT2861_READ_SUCCESS, if read data successfully.
 *          ACT2861_READ_FAIL, if error in reading.
******************************************************************************/
int8_t ACT2861_Read_General_Status(uint8_t *ptr);

/******************************************************************************
 * @fn      ACT2861_Read_HIZ_mode
 * 
 * @brief   This function will read the HIZ mode status of OVERRIDE_EN_CHG bit of Main Control 1 register.
 *
 * @return  false(0): Not in HIZ mode
 *          true(1) : In HIZ mode
******************************************************************************/
int8_t ACT2861_Read_HIZ_mode(void);

/******************************************************************************
 * @fn      ACT2861_Read_OVERRIDE_EN_CHG
 * 
 * @brief   This function will read the status of OVERRIDE_EN_CHG bit of Main Control 1 register.
 *
 * @return  false(0): No Effect
 *          true(1) : Override EN_CHG Input
******************************************************************************/
int8_t ACT2861_Read_OVERRIDE_EN_CHG(void);

/******************************************************************************
 * @fn      ACT2861_Read_SHIPM_ENTER
 * 
 * @brief   This function will read the status of SHIPM_ENTER bit of Main Control 1 register.
 *
 * @return  false(0): No Change
 *          true(1) : Device enters ship mode
******************************************************************************/
int8_t ACT2861_Read_SHIPM_ENTER(void);

/******************************************************************************
 * @fn      ACT2861_Read_GPIO_OUT
 * 
 * @brief   This function will read the status of GPIO_OUT bit of Main Control 1 register.
 *
 * @return  false(0): Output in HIZ
 *          true(1) : Output pulled low
******************************************************************************/
int8_t ACT2861_Read_GPIO_OUT(void);

/******************************************************************************
 * @fn      ACT2861_Read_DIS_nCHG_CHG
 * 
 * @brief   This function will read the status of DIS_nCHG_CHG bit of Main Control 1 register.
 *
 * @return  false(0): Enable
 *          true(1) : Disable
******************************************************************************/
int8_t ACT2861_Read_DIS_nCHG_CHG(void);

/******************************************************************************
 * @fn      ACT2861_Read_WATCHDOG_RESET
 * 
 * @brief   This function will read the status of WATCHDOG_RESET bit of Main Control 1 register.
 *
 * @return  false(0): Enable
 *          true(1) : Disable
******************************************************************************/
int8_t ACT2861_Read_WATCHDOG_RESET(void);

/******************************************************************************
 * @fn      ACT2861_Read_Audio_Frequency_Limit
 * 
 * @brief   This function will read the status of Audio_Frequency_Limit bit of Main Control 1 register.
 *
 * @return  false(0): No limit
 *          true(1) : Minimum 31.25kHz
******************************************************************************/
int8_t ACT2861_Read_Audio_Frequency_Limit(void);

/******************************************************************************
 * @fn      ACT2861_Read_REGISTER_RESET
 * 
 * @brief   This function will read the status of REGISTER_RESET bit of Main Control 1 register.
 *
 * @return  false(0): Enable
 *          true(1) : Disable
******************************************************************************/
int8_t ACT2861_Read_REGISTER_RESET(void);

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
int8_t ACT2861_Write_HIZ_mode(uint8_t Value);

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
int8_t ACT2861_Write_OVERRIDE_EN_CHG(uint8_t Value);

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
int8_t ACT2861_Write_SHIPM_ENTER(uint8_t Value);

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
int8_t ACT2861_Write_DIS_nCHG_CHG(uint8_t Value);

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
int8_t ACT2861_Write_WATCHDOG_RESET(uint8_t Value);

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
int8_t ACT2861_Write_Audio_Frequency_Limit(uint8_t Value);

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
int8_t ACT2861_Write_REGISTER_RESET(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Main_Control_2
 * 
 * @brief   This function will read value of Main Control 2 register of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Main_Control_2(uint8_t *data);

/******************************************************************************
 * @fn      ACT2861_Read_DIS_TH
 * 
 * @brief   This function will read TH output and the JEITA Control status.
 *
 * @return  0:Enable
 *          1:Disable.
******************************************************************************/
int8_t ACT2861_Read_DIS_TH(void);

/******************************************************************************
 * @fn      ACT2861_Read_DIS_OCP_SHUTDOWN
 * 
 * @brief   This function will read status of OCP register.
 *
 * @return  0:Enable
 *          1:Disable.
******************************************************************************/
int8_t ACT2861_Read_DIS_OCP_SHUTDOWN(void);

/******************************************************************************
 * @fn      ACT2861_Read_DIS_VBAT_OVP
 * 
 * @brief   This function will read status of DIS_VBAT_OVP register.
 *
 * @return  0:Enable
 *          1:Disable.
******************************************************************************/
int8_t ACT2861_Read_DIS_VBAT_OVP(void);

/******************************************************************************
 * @fn      ACT2861_Read_FET_ILIMIT
 * 
 * @brief   This function will read status of FET_ILIMIT register.
 *
 * @return  0:Enable
 *          1:Disable.
******************************************************************************/
int8_t ACT2861_Read_FET_ILIMIT(void);

/******************************************************************************
 * @fn      ACT2861_Read_VIN_OV_RESTART_DELAY
 * 
 * @brief   This function will read value of delay time to restart in charger mode.
 *
 * @return  0:VIN_OV_RESTART_DELAY_40_MS
 *          1:VIN_OV_RESTART_DELAY_100_US
******************************************************************************/
int8_t ACT2861_Read_VIN_OV_RESTART_DELAY(void);

/******************************************************************************
 * @fn      ACT2861_Read_VREG_EN
 * 
 * @brief   This function will read value of VREG_EN.
 *
 * @return  0:Turn off VREG
 *          1:Turn on VREG
******************************************************************************/
int8_t ACT2861_Read_VREG_EN(void);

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
int8_t ACT2861_Read_WATCHDOG(void);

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
int8_t ACT2861_Write_DIS_TH(uint8_t Value);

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
int8_t ACT2861_Write_DIS_OCP_SHUTDOWN(uint8_t Value);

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
int8_t ACT2861_Write_DIS_VBAT_OVP(uint8_t Value);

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
int8_t ACT2861_Write_FET_ILIMIT(ATC2861_FET_LIMIT_t ATC2861_FET_LIMIT);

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
int8_t ACT2861_Write_VIN_OV_RESTART_DELAY(ATC2861_VIN_OV_RESTART_DELAY_t ATC2861_VIN_OV_RESTART_DELAY);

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
int8_t ACT2861_Write_VREG_EN(uint8_t Value);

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
int8_t ACT2861_Write_WATCHDOG(ACT2861_Watchdog_selection_t ACT2861_Watchdog_selection);

/******************************************************************************
 * @fn      ACT2861_Read_nVBAT_GOOD
 * 
 * @brief   This function will read battery voltage.
 *
 * @return  0:Battery voltage is good
 *          1:Battery voltage is lower than VBAT_GOOD
******************************************************************************/
int8_t ACT2861_Read_nVBAT_GOOD(void);

/******************************************************************************
 * @fn      ACT2861_Read_nIRQ_PIN_Status
 * 
 * @brief   This function will read Device status of IRQ output.
 *
 * @return  0: Our device output drive HIZ
 *          1: Our device output asserted Low
******************************************************************************/
int8_t ACT2861_Read_nIRQ_PIN_Status(void);

/******************************************************************************
 * @fn      ACT2861_Read_nOTG_PIN_STATUS
 * 
 * @brief   This function will read Real time status of the nOTG input pin
 *
 * @return  0: nOTG Pin Low
 *          1: nOTG Pin High
******************************************************************************/
int8_t ACT2861_Read_nOTG_PIN_STATUS(void);

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_UVLO_CHG
 * 
 * @brief   This function will read status of INPUT_UVLO_CHG
 *
 * @return  0: Input above UVLO
 *          1: Input below UVLO
******************************************************************************/
int8_t ACT2861_Read_INPUT_UVLO_CHG(void);

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_OV_CHG
 * 
 * @brief   This function will read status of INPUT_OV_CHG.
 *
 * @return  0: Input below OV
 *          1: Input above OV
******************************************************************************/
int8_t ACT2861_Read_INPUT_OV_CHG(void);

/******************************************************************************
 * @fn      ACT2861_Read_GPIO_IN
 * 
 * @brief   This function will read Real Time status of GPIO Pin.
 *
 * @return  0: GPIO Input Low
 *          1: GPIO Input HI
******************************************************************************/
int8_t ACT2861_Read_GPIO_IN(void);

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
int8_t ACT2861_Read_Operation_Mode(void);

/******************************************************************************
 * @fn      ACT2861_Read_EN_CHG_PIN_STAT
 * 
 * @brief   This function will read Real time status of the EN_CHG Input PIN.
 *
 * @return  0: EN < 0.8V
 *          1: EN > 0.8V
******************************************************************************/
int8_t ACT2861_Read_EN_CHG_PIN_STAT(void);

/******************************************************************************
 * @fn      ACT2861_Read_THERMAL_ACTIVE
 * 
 * @brief   This function will read Thermal Regulation.
 *
 * @return  0: Not in thermal regulation
 *          1: Thermal regulation Active
******************************************************************************/
int8_t ACT2861_Read_THERMAL_ACTIVE(void);

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_IINLIM_STATUS
 * 
 * @brief   This function will read INPUT_IINLIM_STATUS.
 *
 * @return  0: Not in IINLIM
 *          1: In IINLIM
******************************************************************************/
int8_t ACT2861_Read_INPUT_IINLIM_STATUS(void);

/******************************************************************************
 * @fn      ACT2861_Read_INPUT_VINLIM_STATUS
 * 
 * @brief   This function will read INPUT_VINLIM_STATUS.
 *
 * @return  0: Not in VINLIM
 *          1: In VINLIM
******************************************************************************/
int8_t ACT2861_Read_INPUT_VINLIM_STATUS(void);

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
int8_t ACT2861_Read_Charger_Status_SM(uint8_t *data);

/******************************************************************************
 * @fn      Configure_ADC_Mode
 * 
 * @brief   This function will configure the Mode of the ADC of ACT2861 to read input voltage, output voltage, input current, output current, TH pin, die temperature, and the external ADC input pin.
 * 
 * @param   ATC2861_ADC_Mode_t ATC2861_ADC_Mode - Enum to select the ADC Conversion Mode of ACT2861 to read the system parameters.
 *
******************************************************************************/
uint8_t Configure_ADC_Mode(ATC2861_ADC_Mode_t ATC2861_ADC_Mode);

/******************************************************************************
 * @fn      Configure_ADC_Channel
 * 
 * @brief   This function will configure the ADC of ACT2861 to read input voltage, output voltage, input current, output current, TH pin, die temperature, and the external ADC input pin.
 * 
 * @param   ATC2861_ADC_Mode_t ATC2861_ADC_Mode - Enum to select the system parameter of ACT2861.
 *
******************************************************************************/
uint8_t Configure_ADC_Channel(ATC2861_System_Parameters_t ATC2861_System_Parameter);

/******************************************************************************
 * @fn      Enable_ADC
 * 
 * @brief   This function to start the ADC.
 *
******************************************************************************/
uint8_t Enable_ADC(void);

/******************************************************************************
 * @fn      ADC_Data_Ready
 * 
 * @brief   This function to read the ADC Data ready bit to read the ADC Value.
 * 
 * @return  int8_t - The value of Data_Ready bit.
 *
******************************************************************************/
int8_t ADC_Data_Ready(void);

/******************************************************************************
 * @fn      Read_ADC
 * 
 * @brief   This function to read the ADC Value.
 * 
 * @return  uint16_t - ADC Value of selected channel.
 *
******************************************************************************/
uint16_t Read_ADC(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Input_Current
 * 
 * @brief   This function will read Input current of ACT2861.
 *          The variable "Input_Current_Value" will be updated with the input current value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Input_Current(float *Input_Current_Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Input_Voltage
 * 
 * @brief   This function will read Input voltage of ACT2861.
 *          The variable "Input_Voltage_Value" will be updated with the input current value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Input_Voltage(float *Input_Voltage_Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Output_Voltage
 * 
 * @brief   This function will read Output voltage of ACT2861.
 *          The variable "Output_Voltage_Value" will be updated with the output current value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Output_Voltage(float *Output_Voltage_Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Output_Current
 * 
 * @brief   This function will read Output Current of ACT2861.
 *          The variable "Output_Current_Value" will be updated with the output current value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Output_Current(float *Output_Current_Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_TH_Pin
 * 
 * @brief   This function will read value TH Pin of ACT2861.
 *          The variable "TH_Pin_Value" will be updated with the TH Pin value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_TH_Pin(float *TH_Pin_Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Die_Temperature
 * 
 * @brief   This function will read value Die Temperature of ACT2861.
 *          The variable "Die_Temperature_Value" will be updated with the Die temperature value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Die_Temperature(float *Die_Temperature_Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_ADC_Pin
 * 
 * @brief   This function will read value of ADC Pin of ACT2861.
 *          The variable "ADC_Pin_Value" will be updated with the ADC Pin value read from ACT2861.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_ADC_Pin(float *ADC_Pin_data);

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
int8_t ACT2861_Read_Charger_Control_1(uint8_t *data);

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
int8_t ACT2861_Read_Deglitch(uint8_t *data);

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
int8_t ACT2861_Read_Battery_Short_Voltage_threshold(uint8_t *data);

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
int8_t ACT2861_Read_Battery_Short_Current(uint8_t *data);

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
int8_t ACT2861_Read_Regulation_Voltage_Override(uint8_t *data);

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
int8_t ACT2861_Read_Regulation_Voltage_Select(uint8_t *data);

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
int8_t ACT2861_Write_Charger_Control_1(uint8_t Value);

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
int8_t ACT2861_Write_Deglitch(uint8_t Value);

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
int8_t ACT2861_Write_Battery_Short_Voltage_threshold(ACT2861_VBAT_SHORT_t ACT2861_VBAT_SHORT);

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
int8_t ACT2861_Write_Battery_Short_Current(ACT2861_VBAT_SHORT_CURRENT_t ACT2861_VBAT_SHORT_CURRENT);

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
int8_t ACT2861_Write_Regulation_Voltage_Override(uint8_t Value);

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
int8_t ACT2861_Write_Regulation_Voltage_Select(uint8_t Value);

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
int8_t ACT2861_Read_Charger_Control_2(uint8_t *data);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Lower_Current_Limit_Setting
 * 
 * @brief   This function will read value of Lower Current Limit Setting of ACT2861.
 *
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will be the bit status of Lower Current Limit Setting.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Lower_Current_Limit_Setting(uint8_t *data);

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
int8_t ACT2861_Read_Converter_Enable(uint8_t *data);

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
int8_t ACT2861_Read_Btr_Path_Imp_Comp_Voltage(uint8_t *data);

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
int8_t ACT2861_Read_Btr_Chrg_Path_Imp_Voltage(uint8_t *data);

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
int8_t ACT2861_Write_Charger_Control_2(uint8_t Value);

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
int8_t ACT2861_Write_Lower_Current_Limit_Setting(uint8_t Value);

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
int8_t ACT2861_Write_Converter_Enable(uint8_t Value);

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
int8_t ACT2861_Write_Btr_Path_Imp_Comp_Voltage(ACT2861_BAT_PATH_COMP_VCLAMP_t ACT2861_BAT_PATH_COMP_VCLAMP);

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
int8_t ACT2861_Write_Btr_Chrg_Path_Imp_Voltage(ACT2861_BAT_PATH_COMP_t ACT2861_BAT_PATH_COMP);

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
int8_t ACT2861_Read_Charger_Control_3(uint8_t *data);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Recharge_Voltage
 * 
 * @brief   The variable "ACT2861_I2C_Registers.Charger_Control_2" will be updated with the value read from ACT2861.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Recharge_Voltage(uint8_t *Recharge_voltage_value_Val);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Startup_Delay_Timer
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will return the value of Startup Delay Timer of ACT2861
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Startup_Delay_Timer(uint8_t *data);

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
int8_t ACT2861_Read_Disable_Charge_VREG_On_Fault(uint8_t *data);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Good_Indicator_Voltage
 * 
 * @brief   This function will read value of Battery good threshold of ACT2861.
 * 
 * @param   uint8_t *data - Pointer to the variable in which the value needs to be updated.
 *          It will value of Battery good threshold of ACT2861.
 * 
 * @return Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Good_Indicator_Voltage(uint8_t *data);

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
int8_t ACT2861_Write_Charger_Control_3(uint8_t Value);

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
int8_t ACT2861_Write_Recharge_Voltage(ACT2861_RECHARGE_VOLTAGE_t ACT2861_RECHARGE_VOLTAGE);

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
int8_t ACT2861_Write_Startup_Delay_Timer(ACT2861_STARTUP_DELAY_TIMER_t ACT2861_STARTUP_DELAY_TIMER);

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
int8_t ACT2861_Write_Disable_Charge_VREG_On_Fault(uint8_t Value);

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
int8_t ACT2861_Write_Good_Indicator_Voltage(ACT2861_GOOD_INDICATOR_VOLTAGE_t ACT2861_GOOD_INDICATOR_VOLTAGE);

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
int8_t ACT2861_Read_Fast_Charge_Current(uint8_t *data);

/**************************************************************************************************************
 * @fn      ACT2861_Write_Fast_Charge_Current
 * 
 * @brief   This function will Write the Fast charge current value of ACT2861.
 * 
 * @param   uint8_t Percentage: Percentage value to set Fast charge current of ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Write_Fast_Charge_Current(uint8_t Percentage);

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
int8_t ACT2861_Write_Battery_Regulation_Voltage_1(uint8_t Value);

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
int8_t ACT2861_Read_Battery_Regulation_Voltage_1(uint8_t *data);

/**************************************************************************************************************
 * @fn      ACT2861_Read_VREG_Output_Voltage
 * 
 * @brief   This function will read the VREG Output Voltage of ACT2861.
 * 
 * @param   float *VREG_Output_Voltage: Pointer to the variable in which value needs to be updated.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VREG_Output_Voltage(float *VREG_Output_Voltage_Val);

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
int8_t ACT2861_Write_VREG_Output_Voltage(float VREG_Output_Voltage);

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
int8_t ACT2861_Write_Battery_Regulation_Voltage_2(uint8_t Value);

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
int8_t ACT2861_Read_Battery_Regulation_Voltage_2(uint8_t *data);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Termination_Voltage
 * 
 * @brief   This function will read the Termination Voltage of ACT2861.
 *          The variable "Termination_Voltage_Value" will be updated with the value read from ACT2861.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Termination_Voltage(float *Termination_Voltage_Value);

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
int8_t ACT2861_Write_Termination_Voltage(float Charge_Voltage);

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
int8_t ACT2861_Write_Battery_Low_Voltage(float Low_voltage);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Battery_Low_Voltage
 * 
 * @brief   This function will read the Battery Low Voltage of ACT2861.
 *          The variable "Battery_Low_Voltage" will be updated with the value read from ACT2861.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Battery_Low_Voltage(float *Battery_Low_Voltage_Val);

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
int8_t ACT2861_Write_Precharge_and_Termination_Current(uint8_t Value);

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
int8_t ACT2861_Read_Precharge_and_Termination_Current(uint8_t * data);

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
int8_t ACT2861_Write_Precharge_Current(uint8_t Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Precharge_Current
 * 
 * @brief   This function will read the value of Precharge Current of ACT2861.
 *          The variable "Precharge_Current" will be updated with the value read from ACT2861.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Precharge_Current(uint8_t *Precharge_Current_Val);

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
int8_t ACT2861_Write_Termination_Current(uint8_t Value);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Termination_Current
 * 
 * @brief   This function will read the value of Termination Current of ACT2861.
 *          The variable "Termination_Current" will be updated with the value read from ACT2861.
 * 
 * @return  Status of the operation - ACT2861_READ_FAIL/ACT2861_READ_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Termination_Current(uint8_t *Termination_Current_Val);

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
int8_t ACT2861_Write_Interrupt_and_OTG_Status(uint8_t Value);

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
int8_t ACT2861_Read_Interrupt_and_OTG_Status(uint8_t *data);

/**************************************************************************************************************
 * @fn      ACT2861_Set_I2C_Fault_Interrupt
 * 
 * @brief   This function is used to Set I2C Fault Interrupt in ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Set_I2C_Fault_Interrupt(void);

/**************************************************************************************************************
 * @fn      ACT2861_Mask_I2C_Fault_Interrupt
 * 
 * @brief   This function is used to Mask the I2C Fault Interrupt in ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Mask_I2C_Fault_Interrupt(void);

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
int8_t ACT2861_Read_Faults_1_Register(uint8_t *data);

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
int8_t ACT2861_Write_Faults_1_Register(uint8_t Value);

/**************************************************************************************************************
 * @fn      ACT2861_Mask_nIRQ_Fault
 * 
 * @brief   This function is used to Mask the nIRQ Fault of ACT2861.
 * 
 * @return  Status of the operation - ACT2861_WRITE_FAIL/ACT2861_WRITE_SUCCESS.
 * 
**************************************************************************************************************/
int8_t ACT2861_Mask_nIRQ_Fault(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Charge_Timer_Expired_Fault
 * 
 * @brief   This function will read the VBAT LOW or Fast Charge Safety timer has expired.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Timer Expired
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Charge_Timer_Expired_Fault(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_VBAT_Overvoltage_Fault
 * 
 * @brief   This function will read the VBAT Overvoltage Protection Charge Mode of ACT2861.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: VBAT OV
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VBAT_Overvoltage_Fault(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_VREG_Overcurrent_Fault
 * 
 * @brief   This function will read the Overcurrent fault of ACT2861.ated with the value read from ACT2861.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: VREG OC or UVLO 
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VREG_Overcurrent_Fault(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_Die_thermal_Shutdown_Fault
 * 
 * @brief   This function will read the fault of Die Thermal Shutdown in Charge modealue read from ACT2861.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Over Temperature
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_Die_thermal_Shutdown_Fault(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_FET_Overcurrent_Shutdown_Fault
 * 
 * @brief   This function will read the fault of FET Overcurrent Shutdown in Charge mode.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Input OC
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_FET_Overcurrent_Shutdown_Fault(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_VIN_Overvoltage_Fault
 * 
 * @brief   This function will read the fault of VIN OV in Charge Mode.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Input Over Voltage
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VIN_Overvoltage_Fault(void);

/**************************************************************************************************************
 * @fn      ACT2861_Read_VIN_Undervoltage_Fault
 * 
 * @brief   This function will read the fault of VIN UV in Charge Mode.
 * 
 * @return  uint8_t -   0: No Fault
 *                      1: Charge VIN Under Voltage
 * 
**************************************************************************************************************/
int8_t ACT2861_Read_VIN_Undervoltage_Fault(void);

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
int8_t ACT2861_Read_Faults_2_Register(uint8_t *data);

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
int8_t ACT2861_Write_Faults_2_Register(uint8_t Value);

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
int8_t ACT2861_Read_Watchdog_Fault(void);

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
int8_t ACT2861_Read_I2C_Fault(void);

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
int8_t ACT2861_Read_Dead_Battery_Fault(void);

/**********************************************************************************************************************
* Global Function declaration section
*********************************************************************************************************************/
void ACT2861_Test_function(void);

#endif /* VOLANSYS_ESP32_FW_MAIN_BATTERYMODULE_ACT2861_H_ */
/*************************** End of file *****************************************************************************/
