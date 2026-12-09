/*****************************************************************************
 *  Copyright Statement:
 *  --------------------
 *  This software is protected by Copyright and the information and source code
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
#include <stdint.h>

#define MXC4XX5XC_ADDRESS			0x15	

#define MXC4XX5XC_REG_DATA			0x03
#define MXC4XX5XC_REG_CTRL			0x0D
#define MXC4XX5XC_REG_DEVICE_ID		0x0E
#define MXC4XX5XC_REG_PASSWORD		0x0E
#define MXC4XX5XC_REG_AOZL			0x23
#define MXC4XX5XC_REG_AOZH			0x24
#define MXC4XX5XC_REG_AGZL			0x25
#define MXC4XX5XC_REG_AGZH			0x26

#define MXC4XX5XC_REG_INT_SRC0		0x00
#define MXC4XX5XC_REG_INT_SRC1		0x01
#define MXC4XX5XC_REG_INT_CLR0		0x00
#define MXC4XX5XC_REG_INT_CLR1		0x01
#define MXC4XX5XC_REG_INT_MASK0		0x0A
#define MXC4XX5XC_REG_INT_MASK1		0x0B
#define MXC4XX5XC_REG_DETECTION		0x0C

#define MXC4XX5XC_CMD_8G_POWER_ON	0x40
#define MXC4XX5XC_CMD_4G_POWER_ON	0x20
#define MXC4XX5XC_CMD_2G_POWER_ON	0x00	
#define MXC4XX5XC_CMD_POWER_DOWN	0x01
#define MXC4XX5XC_CMD_PASSWORD		0x93

#define MXC4XX5XC_DEVICE_ID_1		0x02
#define MXC4XX5XC_DEVICE_ID_2		0x03

#define MXC4XX5XC_2G_SENSITIVITY	1024
#define MXC4XX5XC_4G_SENSITIVITY	512
#define MXC4XX5XC_8G_SENSITIVITY	256
#define MXC4XX5XC_T_ZERO			25
#define MXC4XX5XC_T_SENSITIVITY		0.586

/**
 * @brief Enable the sensor
 *
 * @param scale
 */
int MXC4XX5XC_Enable(uint8_t scale);

/**
 * @brief Disable the sensor
 */
int MXC4XX5XC_Disable(void);

/**
 * @brief handle the aoz register
 */
int AccAozHandle(float tmpr,float zoff, int z_dir);

/**
 * @brief Offset compensation for z-axis
 */
void SetAozPara(float offset);

/**
 * @brief Get sensor data
 * @param acc_out is the accelerometer sensor vector, unit is g
 * @param acc_out is the temperature output, unit is degree Celsius 
 * @param sensitivity   is X,Y,Z sensitivity
 */
void MXC4XX5XC_GetData(float *acc_out, float *t_out,uint16_t sensitivity);

/**
 * @brief: Clear XY shake interrupt
 */
void MXC4XX5XC_Clear_XY_Shake_INT(void);

/**
 * @brief: XY axis shake interrupt disable
 */
void MXC4XX5XC_XY_Shake_INT_Disable(void);

/*
 * @brief: XY axis shake interrupt enable
 */
void MXC4XX5XC_XY_Shake_INT_Enable(void);

/*
 * decription: data ready interrupt enable
 */
void MXC4XX5XC_DataReady_INT_Enable(void);

/*
 * decription: data ready interrupt disable
 */
void MXC4XX5XC_DataReady_INT_Disable(void);

/*
 * decription: Clear data ready interrupt
 */
void MXC4XX5XC_Clear_DataReady_INT(void);

/*
 * decription: XY axis orientation interrupt enable
 */
void MXC4XX5XC_XY_Orientaion_INT_Enable(void);

/*
 * decription: XY axis orientation interrupt disable
 */
void MXC4XX5XC_XY_Orientaion_INT_Disable(void);

/**
 * @brief: Clear XY orientation interrupt
 */
void MXC4XX5XC_Clear_XY_Ori_INT(void);

/*
 * decription: Z axis orientation(tilt) interrupt enable
 */
void MXC4XX5XC_Z_Orientaion_INT_Enable(void);

/*
 * decription: Z axis orientation(tilt) interrupt disable
 */
void MXC4XX5XC_Z_Orientaion_INT_Disable(void);

/*
 * decription: Clear Z orientation interrupt
 */
void MXC4XX5XC_Clear_Z_Ori_INT(void);


