/*
 * accelerometer.h
 *
 *  Created on: 25-Mar-2024
 *      Author: root
 */
#ifndef ESP_XALIVA_FW_MAIN_CMD_ACCEL_H_
#define ESP_XALIVA_FW_MAIN_CMD_ACCEL_H_

typedef enum
{
    SCALE_2G = 2,
    SCALE_4G = 4,
    SCALE_8G = 8
}full_scale_e;
void i2c_init(void);
int accel_check(void);
int accel_read_data(char * );
int accel_temp_read(float *temp);

#endif /* ESP_XALIVA_FW_MAIN_CMD_ACCEL_H_ */
