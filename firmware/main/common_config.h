/*
 * common_config.h
 *
 *  Created on: 04-Mar-2024
 *      Author: root
 */
#ifndef ESP_XALIVA_FW_MAIN_COMMON_CONFIG_H_
#define ESP_XALIVA_FW_MAIN_COMMON_CONFIG_H_

#include "hal/gpio_types.h"

//STM6600 interrupt pin
#define STM6600_PS_HOLD                     GPIO_NUM_1
#define STM6600_INTERRUPT_PIN               GPIO_NUM_2
#define STM6600_CAPSENSE_INTERRUPT_PIN      GPIO_NUM_42
#define GPIO_OUTPUT_PIN_SEL  				(1 <<OPT_BRD_PWR_EN)  | (1 << STM6600_PS_HOLD) | (1 << BATTERY_SHIPM_PIN) | (1<<LEDC_OUTPUT_IO_BUZZ)

#define LEFT_BUTTON                         GPIO_NUM_4
#define DOWN_BUTTON                         GPIO_NUM_5
#define RIGHT_BUTTON                        GPIO_NUM_6
#define UP_BUTTON                         	GPIO_NUM_7
#define OPT_BRD_PWR_EN                      GPIO_NUM_8
#define ESP_STM_GPIO						GPIO_NUM_14
#define GPIO_INPUT_PIN_SEL  				((1ULL << STM6600_CAPSENSE_INTERRUPT_PIN) | (1ULL << LEFT_BUTTON) | (1ULL << DOWN_BUTTON) | (1ULL << RIGHT_BUTTON) |(1ULL << UP_BUTTON) | (1ULL<<BATTERY_INTERRUPT_PIN) | (1ULL << BATTERY_CHARGING_EN )   )

#define Version_control						GPIO_NUM_16

#define TFT_RESET                         	GPIO_NUM_19

// FW version
#define FW_MAJOR_VERSION                    0
#define FW_MINOR_VERSION                    17

//internal version
#define FW_MAJOR_VERSION_INTERNAL                    0
#define FW_MINOR_VERSION_INTERNAL                    1


//HW version
#define ADC_UNIT                            ADC_UNIT_2
#define ADC_CHANNEL                         ADC_CHANNEL_5

//STM32 UART pins
#define STM32_TX_PIN                        (GPIO_NUM_17)
#define STM32_RX_PIN                        (GPIO_NUM_18)

//Buzzer pin
#define BUZZER_PIN                          GPIO_NUM_46

//BOOT & RESET Pins
#define STM32_BOOT_PIN                      GPIO_NUM_3
#define STM32_RESET_PIN                     GPIO_NUM_15

//LED pins

//#define LED_GPIO_40                         GPIO_NUM_40
#define LED_GPIO_41                         GPIO_NUM_41
#define LED_BLINK_PERIOD                    1000

//Accelerometer pins
#define I2C_MASTER_NUM                      0                          /*!< I2C master i2c port number, the number of i2c peripheral interfaces available will depend on the chip */
#define I2C_MASTER_FREQ_HZ                  400000                     /*!< I2C master clock frequency */
#define I2C_MASTER_TX_BUF_DISABLE           0                          /*!< I2C master doesn't need buffer */
#define I2C_MASTER_RX_BUF_DISABLE           0                          /*!< I2C master doesn't need buffer */
#define I2C_MASTER_TIMEOUT_MS               2000
#define ACCEL_I2C_MASTER_SCL_IO             GPIO_NUM_48                          /*!< GPIO number used for I2C master clock */
#define ACCEL_I2C_MASTER_SDA_IO             GPIO_NUM_47                          /*!< GPIO number used for I2C master data  */
#define ACCEL_INTERRUPT_PIN                 GPIO_NUM_20

//Battery charger
#define BATTERY_I2C_MASTER_SCL_IO           GPIO_NUM_48                          /*!< GPIO number used for I2C master clock */
#define BATTERY_I2C_MASTER_SDA_IO           GPIO_NUM_47                          /*!< GPIO number used for I2C master data  */
#define BATTERY_INTERRUPT_PIN               GPIO_NUM_21
#define BATTERY_SHIPM_PIN              		GPIO_NUM_41
#define BATTERY_CHARGING_EN					GPIO_NUM_40
//SPI flash
#define SPI_FLASH_HOST                      SPI2_HOST
#define SPI_FLASH_HD_PIN                    GPIO_NUM_9
#define SPI_FLASH_CS_PIN                    GPIO_NUM_10
#define SPI_FLASH_MOSI_PIN                  GPIO_NUM_11
#define SPI_FLASH_CLK_PIN                   GPIO_NUM_12
#define SPI_FLASH_MISO_PIN                  GPIO_NUM_13
//#define SPI_FLASH_WP_PIN                    GPIO_NUM_14

//LCD Display
#define LCD_HOST                            SPI3_HOST
#define SPI_FREQUENCY                       SPI_MASTER_FREQ_40M
#define LCD_MOSI                            GPIO_NUM_35
#define LCD_MISO                            GPIO_NUM_37
#define LCD_SCK                             GPIO_NUM_36
#define LCD_CS                              GPIO_NUM_39
#define LCD_DC                              GPIO_NUM_38
#define LCD_RESET                           GPIO_NUM_0
#define LCD_BKL                             GPIO_NUM_45



#define LEDC_TIMER              			LEDC_TIMER_0
#define LEDC_MODE               			LEDC_LOW_SPEED_MODE
#define LEDC_OUTPUT_IO          			(45) // Define the output GPIO
#define LEDC_OUTPUT_IO_BUZZ          		(46) // Define the output GPIO
#define LEDC_CHANNEL            			LEDC_CHANNEL_0
#define LEDC_CHANNEL1            			LEDC_CHANNEL_1
#define LEDC_DUTY_RES           			LEDC_TIMER_13_BIT // Set duty resolution to 13 bits
#define LEDC_DUTY               			(4096) // Set duty to 50%. (2 ** 13) * 50% = 4096
#define LEDC_FREQUENCY          			(5000) // Frequency in Hertz. Set frequency at 4 kHz
#define LEDC_DUTY_OFF 						0
#define LEDC_DUTY_LOW 						2048
#define LEDC_DUTY_MED 						4096
#define LEDC_DUTY_HIGH 						8192
#endif /* ESP_XALIVA_FW_MAIN_COMMON_CONFIG_H_ */
