/*
 * accelerometer.c
 *
 *  Created on: 25-Mar-2024
 *      Author: root
 */
#include "accelModule/accelerometer.h"
#include <stdio.h>
#include "esp_log.h"
#include "driver/i2c.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <inttypes.h>
#include <unistd.h>
#include "accelModule/MXC4XX5XC.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_console.h"
#include "esp_chip_info.h"
#include "esp_sleep.h"
#include "esp_flash.h"
#include "common_config.h"

static const char *TAG = "ACCEL";


#define ESP_INTR_FLAG_DEFAULT           0
#define ACCEL_TASK_STACK_SIZE           4096
#define ACCEL_TASK_PRIORITY             10
#define TEST_TIMEOUT                    500   // 500*100 = 50000MS SO TIMEOUT IS 50 SECONDS
#define TEST_DELAY                      100

static bool TEST_COMPLETE = false;
static uint8_t fullScaleValue = MXC4XX5XC_CMD_8G_POWER_ON;
static uint16_t directionSensitivity = MXC4XX5XC_8G_SENSITIVITY;

static QueueHandle_t gpio_evt_queue = NULL;
static TaskHandle_t accelTaskHandle = NULL;

static void accel_interrupt_gpio_config(void);
static void accel_deconfig(void);

/******************************************************************************/
/**
 * @brief i2c master initialization
 */
/******************************************************************************/
static esp_err_t i2c_master_init(void)
{
    int i2c_master_port = I2C_MASTER_NUM;

    i2c_config_t conf =
    {
            .mode = I2C_MODE_MASTER,
            .sda_io_num = ACCEL_I2C_MASTER_SDA_IO,
            .scl_io_num = ACCEL_I2C_MASTER_SCL_IO,
            .sda_pullup_en = GPIO_PULLUP_DISABLE,
            .scl_pullup_en = GPIO_PULLUP_DISABLE,
            .master.clk_speed = I2C_MASTER_FREQ_HZ,
    };

    i2c_param_config(i2c_master_port, &conf);

    return i2c_driver_install(i2c_master_port, conf.mode, I2C_MASTER_RX_BUF_DISABLE, I2C_MASTER_TX_BUF_DISABLE, 0);
}

/******************************************************************************/
/**
 * @brief accelerometer configuration
 */
/******************************************************************************/
void i2c_init(void)
{
		ESP_ERROR_CHECK(i2c_master_init());
}
void accel_config(void)
{
    accel_interrupt_gpio_config();
}
int accel_check(void)
{
	accel_config();
	    /* Read the mxc4005 device ID register */
	if(MXC4XX5XC_Enable(fullScaleValue) == true)
	{
		printf("\nSuccessful communication with MXC4005 module\n");
	}
	else
	{
		ESP_LOGE(TAG, "Error communicating to MXC4005 module");
		accel_deconfig();
		return ESP_FAIL;
	}
	MXC4XX5XC_Disable();
	accel_deconfig();
	return ESP_OK;
}
/******************************************************************************/
/**
 * @brief accelerometer Deconfiguration
 */
/******************************************************************************/
static void accel_deconfig(void)
{
    if(accelTaskHandle != NULL)
    {
        vTaskDelete(accelTaskHandle);
    }
    ESP_ERROR_CHECK(gpio_isr_handler_remove(ACCEL_INTERRUPT_PIN));
//    ESP_ERROR_CHECK(i2c_driver_delete(I2C_MASTER_NUM));
    vQueueDelete(gpio_evt_queue);
//    uart_flush(CONFIG_ESP_CONSOLE_UART_NUM);
}


/******************************************************************************/
/**
 * @brief Interrupt callback
 */
/******************************************************************************/
static void IRAM_ATTR accel_gpio_isr_handler(void* arg)
{
    uint32_t gpio_num = (uint32_t) arg;
    xQueueSendFromISR(gpio_evt_queue, &gpio_num, NULL);
}

/******************************************************************************/
/**
 * @brief Task to handle interrupt occur on shake event
 */
/******************************************************************************/
static void accel_gpio_read_task(void* arg)
{
    uint32_t io_num;
    float accX=0,accY=0,accZ=0;
    float acc_raw_data[3] = {0.0};
    float Tout=0;

    for(;;)
    {
        if(xQueueReceive(gpio_evt_queue, &io_num, portMAX_DELAY))
        {
            printf("\nAccelerometer[%"PRIu32"] interrupt received \n", io_num);

            MXC4XX5XC_GetData(acc_raw_data,&Tout,directionSensitivity);
            accX = acc_raw_data[0];
            accY = acc_raw_data[1];
            accZ = acc_raw_data[2];

            printf("\nXout = %fg \n", accX);
            printf("\nYout = %fg \n", accY);
            printf("\nZout = %fg \n", accZ);
            printf("\ntemperature = %f Celsius\n", Tout);

            MXC4XX5XC_Clear_XY_Shake_INT();
            TEST_COMPLETE = true;
        }
    }
}

/******************************************************************************/
/**
 * @brief This will configure the GPIO for an interrupt & create a task to
 *        handle it.
 */
/******************************************************************************/
static void accel_interrupt_gpio_config(void)
{
    gpio_config_t io_conf = {};
    io_conf.intr_type = GPIO_INTR_NEGEDGE;
    io_conf.pin_bit_mask = (1ULL<<ACCEL_INTERRUPT_PIN);
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pull_up_en = 0;
    gpio_config(&io_conf);

    gpio_evt_queue = xQueueCreate(3, sizeof(uint32_t));

    xTaskCreate(accel_gpio_read_task, "Accele gpio interrut read task", ACCEL_TASK_STACK_SIZE, NULL, ACCEL_TASK_PRIORITY, &accelTaskHandle);

    gpio_isr_handler_add(ACCEL_INTERRUPT_PIN, accel_gpio_isr_handler, (void*) ACCEL_INTERRUPT_PIN);

}

/*
 * @brief This will read the accel data for runtest
 *
 * @param accel   Pointer to store accelerometer data
 *
 * @return
 */
int accel_read_data(char *accel)
{
    float acc_raw_data[3] = {0.0};
    float accX = 0, accY = 0, accZ = 0;
    float Tout=0;

    accel_config();
    /* Read the mxc4005 device ID register */
    if(MXC4XX5XC_Enable(fullScaleValue) == true)
    {
//        printf("\nSuccessful communication with MXC4005 module\n");
    }
    else
    {
//        ESP_LOGE(TAG, "Error communicating to MXC4005 module");
        accel_deconfig();
        return -1;
    }

    MXC4XX5XC_GetData(acc_raw_data,&Tout,directionSensitivity);
    accX = acc_raw_data[0];
    accY = acc_raw_data[1];
    accZ = acc_raw_data[2];

//    printf("\nXout = %f g \n", accX);
//    printf("\nYout = %f g \n", accY);
//    printf("\nZout = %f g \n", accZ);
//    printf("\ntemperature = %f Celsius\n", Tout);

//    printf("\n Accelerometer read Test completed successfully ...\n");
    sprintf(accel,"%f,%f,%f,%f",accX,accY,accZ,Tout);
    MXC4XX5XC_Disable();
    accel_deconfig();
    return ESP_OK;
//    return data;
}

/**
 * @brief This will read temperature value.
 *
 * @param temp Store data in temp pointer
 *
 */

int accel_temp_read(float *temp)
{
    float acc_raw_data[3] = {0.0};
    float Tout=0;

//    accel_config();
    /* Read the mxc4005 device ID register */
    if(MXC4XX5XC_Enable(fullScaleValue) == true)
    {
//        printf("\nSuccessful communication with MXC4005 module\n");
    }
//    else
//    {
////        ESP_LOGE(TAG, "Error communicating to MXC4005 module");
//        accel_deconfig();
////        return ESP_FAIL;
//    }
    MXC4XX5XC_GetData(acc_raw_data,&Tout,directionSensitivity);
    printf("\nTemperature = %f Celsius\n", Tout);
    *temp=Tout;
    //printf("\n Accelerometer Temperature read Test completed successfully ...\n");
    MXC4XX5XC_Disable();
//    accel_deconfig();
    return ESP_OK;
}

/**
 * @brief This will configure scale value.
 *
 */
//static int accel_scale_config()
//{
//    full_scale_e tempValue = 0;
//
//    if (tempValue == SCALE_2G)
//    {
//        fullScaleValue = MXC4XX5XC_CMD_2G_POWER_ON;
//        directionSensitivity = MXC4XX5XC_2G_SENSITIVITY;
//    }
//    else if (tempValue == SCALE_4G)
//    {
//        fullScaleValue = MXC4XX5XC_CMD_4G_POWER_ON;
//        directionSensitivity = MXC4XX5XC_4G_SENSITIVITY;
//    }
//    else if (tempValue == SCALE_8G)
//    {
//        fullScaleValue = MXC4XX5XC_CMD_8G_POWER_ON;
//        directionSensitivity = MXC4XX5XC_8G_SENSITIVITY;
//    }
//    else
//    {
//        printf("Invalid scale input\n");
//        return ESP_FAIL;
//    }
//
//    printf("\n Accelerometer scale configured successfully ...\n");
//
//    return ESP_OK;
//}
