/*
 * st7789_driver.c
 *
 *  Created on: 09-Jun-2023
 *      Author: manav
 */
#include "lcdModule/st7789_driver.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <inttypes.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <driver/spi_master.h>
#include <driver/gpio.h>
#include "lcdModule/st7789.h"
#include "esp_log.h"
#include "common_config.h"

#define TAG                         "ST7789_DRIVER"
#define _DEBUG_                      0

static const int SPI_Command_Mode = 0;
static const int SPI_Data_Mode = 1;


uint8_t spi_master_init(TFT_t * dev, int16_t GPIO_MOSI,int16_t GPIO_MISO,int16_t GPIO_SCLK, int16_t GPIO_CS, int16_t GPIO_DC, int16_t GPIO_RESET, int16_t GPIO_BL)
{
    esp_err_t ret;

    ESP_LOGI(TAG, "GPIO_CS=%d",GPIO_CS);
    if ( GPIO_CS >= 0 )
    {
        gpio_reset_pin( GPIO_CS );
        gpio_set_direction( GPIO_CS, GPIO_MODE_OUTPUT );
        gpio_set_level( GPIO_CS, 0 );
    }

    ESP_LOGI(TAG, "GPIO_DC=%d",GPIO_DC);
    gpio_reset_pin( GPIO_DC );
    gpio_set_direction( GPIO_DC, GPIO_MODE_OUTPUT );
    gpio_set_level( GPIO_DC, 0 );

    ESP_LOGI(TAG, "GPIO_RESET=%d",GPIO_RESET);
    if ( GPIO_RESET >= 0 )
    {
//        gpio_reset_pin( GPIO_RESET );
//        gpio_set_direction( GPIO_RESET, GPIO_MODE_OUTPUT );
//        gpio_set_level( GPIO_RESET, 1 );
//        delayMS(100);
//        gpio_set_level( GPIO_RESET, 0 );
//        delayMS(100);
//        gpio_set_level( GPIO_RESET, 1 );
//        delayMS(100);
    }

    ESP_LOGI(TAG, "GPIO_BL=%d",GPIO_BL);
    if ( GPIO_BL >= 0 )
    {
//        gpio_reset_pin(GPIO_BL);
//        gpio_set_direction( GPIO_BL, GPIO_MODE_OUTPUT );
//        gpio_set_level( GPIO_BL, 0 );
    }

    ESP_LOGI(TAG, "GPIO_MOSI=%d",GPIO_MOSI);
    ESP_LOGI(TAG, "GPIO_SCLK=%d",GPIO_SCLK);

    spi_bus_config_t buscfg =
    {
        .mosi_io_num = GPIO_MOSI,
        .miso_io_num = GPIO_MISO,
        .sclk_io_num = GPIO_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 0,
        .flags = 0
    };

    ret = spi_bus_initialize( LCD_HOST, &buscfg, SPI_DMA_CH_AUTO );
    ESP_LOGD(TAG, "spi_bus_initialize=%d",ret);
    if(ret != ESP_OK)
    {
        return ESP_FAIL;
    }
    spi_device_interface_config_t devcfg;
    memset(&devcfg, 0, sizeof(devcfg));
    devcfg.clock_speed_hz = SPI_MASTER_FREQ_40M;
    devcfg.queue_size = 7;
    devcfg.mode = 0;
    devcfg.flags = SPI_DEVICE_NO_DUMMY;

    if ( GPIO_CS >= 0 )
    {
        devcfg.spics_io_num = GPIO_CS;
    }
    else
    {
        devcfg.spics_io_num = -1;
    }

    spi_device_handle_t handle;
    ret = spi_bus_add_device( LCD_HOST, &devcfg, &handle);
    ESP_LOGD(TAG, "spi_bus_add_device=%d",ret);
    if(ret != ESP_OK)
    {
        return ESP_FAIL;
    }
    dev->_dc = GPIO_DC;
    dev->_bl = GPIO_BL;
    dev->_SPIHandle = handle;

    return ESP_OK;
}


bool spi_master_write_byte(spi_device_handle_t SPIHandle, const uint8_t* Data, size_t DataLength)
{
    spi_transaction_t SPITransaction;
    esp_err_t ret;

    if ( DataLength > 0 )
    {
        memset( &SPITransaction, 0, sizeof( spi_transaction_t ) );
        SPITransaction.length = DataLength * 8;
        SPITransaction.tx_buffer = Data;
#if 1
        ret = spi_device_transmit( SPIHandle, &SPITransaction );
#else
        ret = spi_device_polling_transmit( SPIHandle, &SPITransaction );
#endif
        assert(ret==ESP_OK);
    }

    return true;
}

bool spi_master_write_command(TFT_t * dev, uint8_t cmd)
{
    static uint8_t Byte = 0;
    Byte = cmd;
    gpio_set_level( dev->_dc, SPI_Command_Mode );
    return spi_master_write_byte( dev->_SPIHandle, &Byte, 1 );
}

bool spi_master_write_data_byte(TFT_t * dev, uint8_t data)
{
    static uint8_t Byte = 0;
    Byte = data;
    gpio_set_level( dev->_dc, SPI_Data_Mode );
    return spi_master_write_byte( dev->_SPIHandle, &Byte, 1 );
}


bool spi_master_write_data_word(TFT_t * dev, uint16_t data)
{
    static uint8_t Byte[2];
    Byte[0] = (data >> 8) & 0xFF;
    Byte[1] = data & 0xFF;
    gpio_set_level( dev->_dc, SPI_Data_Mode );
    return spi_master_write_byte( dev->_SPIHandle, Byte, 2);
}

bool spi_master_write_addr(TFT_t * dev, uint16_t addr1, uint16_t addr2)
{
    static uint8_t Byte[4];
    Byte[0] = (addr1 >> 8) & 0xFF;
    Byte[1] = addr1 & 0xFF;
    Byte[2] = (addr2 >> 8) & 0xFF;
    Byte[3] = addr2 & 0xFF;
    gpio_set_level( dev->_dc, SPI_Data_Mode );
    return spi_master_write_byte( dev->_SPIHandle, Byte, 4);
}

bool spi_master_write_color(TFT_t * dev, uint16_t color, uint16_t size)
{
    static uint8_t Byte[4096];
    int index = 0;
    for(int i=0;i<size;i++)
    {
        Byte[index++] = (color >> 8) & 0xFF;
        Byte[index++] = color & 0xFF;
    }
    gpio_set_level( dev->_dc, SPI_Data_Mode );
    return spi_master_write_byte( dev->_SPIHandle, Byte, size*2);
}

// Add 202001
bool spi_master_write_colors(TFT_t * dev, uint16_t * colors, uint16_t size)
{
    static uint8_t Byte[4096];
    int index = 0;
    for(int i=0;i<size;i++)
    {
        Byte[index++] = (colors[i] >> 8) & 0xFF;
        Byte[index++] = colors[i] & 0xFF;
    }
    gpio_set_level( dev->_dc, SPI_Data_Mode );
    return spi_master_write_byte( dev->_SPIHandle, Byte, size*2);
}

