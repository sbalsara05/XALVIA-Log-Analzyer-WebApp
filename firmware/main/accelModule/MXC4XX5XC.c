/*****************************************************************************
 *  Copyright Statement:
 *  --------------------
 *  This software is protected by Copyright, and the information and source code
 *  contained herein is confidential. The software including the source code
 *  may not be copied and the information contained herein may not be used or
 *  disclosed except with the written permission of MEMSIC Inc. (C) 2020
 *****************************************************************************/

/**
 * @brief
 * This file implement magnetic sensor driver APIs. 
 * Modified history: 
 * V1.1: Add the interrupt function on 20190214
 * V1.2: Add the DEVICE_ID_2 checking on 20190215
 * V1.3: Bug fix when converting register data on 20190821
 * V1.4: Open the API of z-axis offset compensation for user on 20200212
 */
 
#include "../accelModule/MXC4XX5XC.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "driver/i2c.h"
#include "common_config.h"
#define NOP() asm volatile ("nop")

unsigned long IRAM_ATTR micros()
{
    return (unsigned long) (esp_timer_get_time());
}

void Delay_Ms(int cnt)
{
    vTaskDelay(pdMS_TO_TICKS(cnt));
    return;
}
void Delay_Us(int cnt)
{
    uint32_t m = micros();
    if(cnt)
    {
        uint32_t e = (m + cnt);
        if(m > e)
        { //overflow
            while(micros() > e)
            {
                NOP();
            }
        }
        while(micros() < e)
        {
            NOP();
        }
    }
    return;
}

int I2C_Write_Reg(unsigned char i2c_add, unsigned char reg_add, unsigned char cmd)
{
    /* i2c_add is the 7-bit i2c address of the sensor
     * reg_add is the register address to wtite
     * cmd is the value that need to be written to the register
     * I2C operating successfully, return 1, otherwise return 0;
     */
    uint8_t write_buf[2] = {reg_add, cmd};

    if(i2c_master_write_to_device(I2C_MASTER_NUM, i2c_add, write_buf,
            sizeof(write_buf), I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS) != ESP_OK)

    {
        return 0;
    }
    return 1;
}
int I2C_Read_Reg(unsigned char i2c_add, unsigned char reg_add, unsigned char *data)
{
    /* i2c_add is the 7-bit i2c address of the sensor
     * reg_add is the register address to read
     * data is the first address of the buffer that need to store the register value
     * I2C operating successfully, return 1, otherwise return 0;
     */
    if (i2c_master_write_read_device(I2C_MASTER_NUM, i2c_add,&reg_add, 1,
             data, sizeof(data), I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS) != ESP_OK)
     {
         return 0;
     }
    return 1;
}
int I2C_MultiRead_Reg(unsigned char i2c_add, unsigned char reg_add, int num, unsigned char *data)
{
    /* i2c_add is the 7-bit i2c address of the sensor
     * reg_add is the first register address to read
     * num is the number of the register to read
     * data is the first address of the buffer that need to store the register value
     * I2C operating successfully, return 1, otherwise return 0;
     */
    if (i2c_master_write_read_device(I2C_MASTER_NUM, i2c_add,&reg_add, 1,
             data, num, I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS) != ESP_OK)
     {
         return 0;
     }
    return 1;
}

/*********************************************************************************
* decription: data ready interrupt enable
*********************************************************************************/
void MXC4XX5XC_DataReady_INT_Enable(void)
{
	/* Write reg 0x0B, set DRDYE bit high, enable data ready interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK1, 0x01);
}
/*********************************************************************************
* decription: data ready interrupt disable
*********************************************************************************/
void MXC4XX5XC_DataReady_INT_Disable(void)
{
	/* Write reg 0x0B, set DRDYE bit low, disable data ready interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK1, 0x00);	
}
/*********************************************************************************
* decription: XY axis shake interrupt enable
*********************************************************************************/
void MXC4XX5XC_XY_Shake_INT_Enable(void)
{
	/* Write reg 0x0A, set SHYME,SHYPE,SHXME,SHXPE bit high, enable XY shake interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK0, 0x0F);
	
	/* Write reg 0x0C */
	/* Set SHM high, easy to triger the interrupt */
	/* set SHTH<2:0> 000-0.25g to 111-2.0g */
	/* Set SHC<1:0> 00-8 readings, 01-16 readings, 10-32 readings, 11-64 readings. */
	/* Set ORC<1:0>, 16,32,64,128 consecutive valid new orientation readings */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_DETECTION, 0x80);		
}
/*********************************************************************************
* decription: XY axis shake interrupt disable
*********************************************************************************/
void MXC4XX5XC_XY_Shake_INT_Disable(void)
{
	/* Write reg 0x0A, set all bits low, disable XY shake interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK0, 0x00);
}
/*********************************************************************************
* decription: XY axis orientation interrupt enable
*********************************************************************************/
void MXC4XX5XC_XY_Orientaion_INT_Enable(void)
{
	/* Write reg 0x0A, set ORXYE bit high, enable XY orientaion interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK0, 0x40);
	
	/* Write reg 0x0C */
	/* Set ORC<1:0>, 16,32,64,128 consecutive valid new orientation readings */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_DETECTION, 0x00);		
}
/*********************************************************************************
* decription: XY axis orientation interrupt disable
*********************************************************************************/
void MXC4XX5XC_XY_Orientaion_INT_Disable(void)
{
	/* Write reg 0x0A, set all bits low, disable XY orientaion interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK0, 0x00);
}
/*********************************************************************************
* decription: Z axis orientation(tilt) interrupt enable
*********************************************************************************/
void MXC4XX5XC_Z_Orientaion_INT_Enable(void)
{
	/* Write reg 0x0A, set ORZE bit high, enable Z orientaion interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK0, 0x80);
	
	/* Write reg 0x0C */
	/* Set ORC<1:0>, 16,32,64,128 consecutive valid new orientation readings */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_DETECTION, 0x00);	
}
/*********************************************************************************
* decription: Z axis orientation(tilt) interrupt disable
*********************************************************************************/
void MXC4XX5XC_Z_Orientaion_INT_Disable(void)
{
	/* Write reg 0x0A, set all bits low, disable Z orientaion interrupt */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_MASK0, 0x00);
}

/*********************************************************************************
* decription: Clear data ready interrupt
*********************************************************************************/
void MXC4XX5XC_Clear_DataReady_INT(void)
{
	/* Write reg 0x01, clear the data ready interrupt flags */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_CLR1, 0x01); 
}
/*********************************************************************************
* decription: Clear XY shake interrupt
*********************************************************************************/
void MXC4XX5XC_Clear_XY_Shake_INT(void)
{
	/* Write reg 0x00, clear all the shake interrupt flags */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_CLR0, 0x0F); 
}
/*********************************************************************************
* decription: Clear XY orientation interrupt
*********************************************************************************/
void MXC4XX5XC_Clear_XY_Ori_INT(void)
{
	/* Write reg 0x00, clear XY orientation interrupt flags */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_CLR0, 0x40); 
}
/*********************************************************************************
* decription: Clear Z orientation interrupt
*********************************************************************************/
void MXC4XX5XC_Clear_Z_Ori_INT(void)
{
	/* Write reg 0x00, clear Z orientation interrupt flags */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_INT_CLR0, 0x80); 
}

/*********************************************************************************
* decription: return the absolute value
*********************************************************************************/
static float AbsValue(float value) 
{
	if(value < 0){
		return -value;
	}else{
		return value;  
	}
}
/*********************************************************************************
* decription: set aoz value
*********************************************************************************/
void SetAozPara(float offset)
{
	unsigned char reg_val[4];
	
	signed short sAGZ_value;	
	signed short sAOZ_Init,sAOZ_Delta,sAOZ_Term;	
	float fAOZ_Delta;
	
	unsigned char aoz_low, aoz_high;
	
	/* read reg 0x23-0x26 to get the initial aoz value and agz value */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_PASSWORD, MXC4XX5XC_CMD_PASSWORD);	
	I2C_MultiRead_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_AOZL, 4, reg_val);
		
	sAOZ_Init = ((reg_val[1]&0x07)<<6) | ((reg_val[0]&0xfc)>>2);
    sAGZ_value = ((reg_val[3]&0x03)<<3) | ((reg_val[2]&0xe0)>>5); 
	if (sAOZ_Init>255)
	    sAOZ_Init -= 512;

	if (sAGZ_value>15)
	    sAGZ_value -= 32;

	/* get final aoz value*/
	fAOZ_Delta = (offset*16)/((float)(1.0f + (float)sAGZ_value*0.03125f));
	
	/* fAOZ_Delta rounding */
	if(fAOZ_Delta > 0){
		sAOZ_Delta = (short)((fAOZ_Delta *10 + 5)/10);
	}else if(fAOZ_Delta < 0){
		sAOZ_Delta = (short)((fAOZ_Delta *10 - 5)/10);
	}else{
		sAOZ_Delta = 0;
	}

	sAOZ_Term = sAOZ_Init - sAOZ_Delta;
	if (sAOZ_Term < 0)
		sAOZ_Term += 512;
		
	aoz_low  = (sAOZ_Term&0x3f) << 2;
	aoz_low  = (aoz_low) | (reg_val[0]&0x03);
	aoz_high = (sAOZ_Term&0x1c0) >> 6;
	aoz_high = (reg_val[1]&0xf8) | (aoz_high);	
	
	/* write the new aoz value to register 0x23 and 0x24 */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_AOZL, aoz_low);
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_AOZH, aoz_high);

	return;	
}
/*********************************************************************************
* decription: handle the aoz register
*********************************************************************************/
int AccAozHandle(float tmpr,float zoff, int z_dir)
{
	static float preTmpr = 0.0;

	if(AbsValue(tmpr-25)>25){
		return -1;	
	}else{
		if(AbsValue(tmpr-25) > AbsValue(preTmpr-25)){
			return 0;
		}else{
			preTmpr = tmpr;
			zoff = z_dir * zoff;	
			
			SetAozPara(zoff);			
		}		
	}
	return 1;
}

/*********************************************************************************
* decription: checck sensor ID
*********************************************************************************/
int MXC4XX5XC_Check_ID(void)		
{
	uint8_t reg_val;
	
	/* check sensor id */ 
	I2C_Read_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_DEVICE_ID, &reg_val);
	if((reg_val != MXC4XX5XC_DEVICE_ID_1)&&(reg_val != MXC4XX5XC_DEVICE_ID_2)){
		return -1;
	}
	
	return 1;
}

/*********************************************************************************
* decription: disable the sensor when from pown on mode to pown down mode
*********************************************************************************/
int MXC4XX5XC_Disable(void)		
{	
	/* Write reg 0x0D, set PD bit high */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_CTRL, MXC4XX5XC_CMD_POWER_DOWN);

	return 1;
}
/*********************************************************************************
* decription: enable the sensor when from pown down mode to normal mode
*********************************************************************************/
int MXC4XX5XC_Enable(uint8_t scale)
{
	uint8_t reg_val;
	
	/* check sensor id */ 
	I2C_Read_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_DEVICE_ID, &reg_val);
	if((reg_val != MXC4XX5XC_DEVICE_ID_1)&&(reg_val != MXC4XX5XC_DEVICE_ID_2))
		return -1;
	
	/* Power On the sensor, Set the full scale 8g */
	I2C_Write_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_CTRL, scale);

	Delay_Ms(300);

	return 1;
}
/*********************************************************************************
* decription: read sensor data 
*********************************************************************************/
void MXC4XX5XC_GetData(float *acc_out, float *t_out,uint16_t sensitivity)
{
	uint8_t data_reg[7] ={0};
	int16_t data_acc[3] = {0};
	int8_t data_temp = 0;
	
	/* read the register data */
	I2C_MultiRead_Reg(MXC4XX5XC_ADDRESS, MXC4XX5XC_REG_DATA, 7, data_reg);
	
	/* the output raw data unit is "count or LSB" */
	data_acc[0]=(int16_t)(data_reg[0]<<8|data_reg[1])>>4;
	data_acc[1]=(int16_t)(data_reg[2]<<8|data_reg[3])>>4;
	data_acc[2]=(int16_t)(data_reg[4]<<8|data_reg[5])>>4;		

	data_temp = (int8_t)data_reg[6];
	
	/* convert to unit g */
	acc_out[0] = (float)data_acc[0] / sensitivity;
	acc_out[1] = (float)data_acc[1] / sensitivity;
	acc_out[2] = (float)data_acc[2] / sensitivity;
	
	/* convert to unit is degree Celsius */
	t_out[0] = (float)data_temp*MXC4XX5XC_T_SENSITIVITY + MXC4XX5XC_T_ZERO;	
	
	return;
}

