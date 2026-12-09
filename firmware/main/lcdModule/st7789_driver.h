/*
 *  st7789_driver.h
 *  Created on: 09-Jun-2023
 *  Author: manav
 */

#ifndef VOLANSYS_ESP32_FW_MAIN_LCDMODULE_ST7789_DRIVER_H_
#define VOLANSYS_ESP32_FW_MAIN_LCDMODULE_ST7789_DRIVER_H_

#include <stdint.h>
#include <stdbool.h>
#include "lcdModule/st7789.h"

uint8_t spi_master_init(TFT_t * dev, int16_t GPIO_MOSI,int16_t GPIO_MISO,int16_t GPIO_SCLK, int16_t GPIO_CS, int16_t GPIO_DC, int16_t GPIO_RESET, int16_t GPIO_BL);
bool spi_master_write_byte(spi_device_handle_t SPIHandle, const uint8_t* Data, size_t DataLength);
bool spi_master_write_command(TFT_t * dev, uint8_t cmd);
bool spi_master_write_data_byte(TFT_t * dev, uint8_t data);
bool spi_master_write_data_word(TFT_t * dev, uint16_t data);
bool spi_master_write_addr(TFT_t * dev, uint16_t addr1, uint16_t addr2);
bool spi_master_write_color(TFT_t * dev, uint16_t color, uint16_t size);
bool spi_master_write_colors(TFT_t * dev, uint16_t * colors, uint16_t size);

#endif /* VOLANSYS_ESP32_FW_MAIN_LCDMODULE_ST7789_DRIVER_H_ */
