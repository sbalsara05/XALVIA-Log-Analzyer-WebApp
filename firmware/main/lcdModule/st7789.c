#include "lcdModule/st7789.h"
#include <stdint.h>
#include <string.h>
#include <inttypes.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <driver/spi_master.h>
#include <driver/gpio.h>
#include "lcdModule/st7789_driver.h"
#include "esp_log.h"
#include "font_inter.h"
#include "batteryModule/battery.h"
#include "STM32Communication/stm_uart_comm.h"
/*==============================================================================
 * GLOBAL VARIABLES
 *============================================================================*/
uint16_t font_rotate = 0;
int TFT_X = 0;
int TFT_Y = 0;

/*==============================================================================
 * COLOR DEFINITIONS (RGB565)
 *============================================================================*/
#define ST7789_COLOR_GREEN        0x15C6
#define ST7789_COLOR_RED          0xB905
#define ST7789_COLOR_LGRAY        0xC618
#define ST7789_COLOR_WHITE        0xFFFF
#define ST778_COLOR_ORANGE        0xEB80
#define ST7789_COLOR_BLACK        0x0000
#define ST7789_COLOR_GRAY         0x8430
#define ST7789_COLOR_CELEBLUE     0x1A2F

#define TAG "ST7789"

/*==============================================================================
 * MADCTL REGISTER BITS
 *============================================================================*/
#define ST7789_MADCTL_MY   0x80
#define ST7789_MADCTL_MX   0x40
#define ST7789_MADCTL_MV   0x20
#define ST7789_MADCTL_ML   0x10
#define ST7789_MADCTL_RGB  0x00
#define ST7789_MADCTL_BGR  0x08
#define ST7789_MADCTL_MH   0x04

/*==============================================================================
 * UTILITY FUNCTIONS
 *============================================================================*/

/**
 * @brief Delay in milliseconds using FreeRTOS tick delay
 * @param ms Delay time in milliseconds
 */
void delayMS(int ms) {
	int _ms = ms + (portTICK_PERIOD_MS - 1);
	TickType_t xTicksToDelay = _ms / portTICK_PERIOD_MS;
	ESP_LOGD(TAG, "ms=%d _ms=%d portTICK_PERIOD_MS=%"PRIu32" xTicksToDelay=%"PRIu32,ms,_ms,portTICK_PERIOD_MS,xTicksToDelay);
	vTaskDelay(xTicksToDelay);
}

/**
 * @brief Initialize ST7789 LCD controller
 * @param dev TFT device structure
 * @param width Display width
 * @param height Display height
 * @param offsetx X offset
 * @param offsety Y offset
 */
void lcdInit(TFT_t * dev, int width, int height, int offsetx, int offsety) {
	dev->_width = width;
	dev->_height = height;
	dev->_offsetx = offsetx;
	dev->_offsety = offsety;
	dev->_font_direction = DIRECTION0;
	dev->_font_fill = false;
	dev->_font_underline = false;

//	spi_master_write_command(dev, 0x01);	//Software Reset
//	delayMS(100);

	spi_master_write_command(dev, 0x11);	//Sleep Out
	delayMS(15);
	
	spi_master_write_command(dev, 0x3A);	//Interface Pixel Format
	spi_master_write_data_byte(dev, 0x55);
	delayMS(5);
	
	spi_master_write_command(dev, 0x36);	//Memory Data Access Control
	spi_master_write_data_byte(dev, 0x00);

	spi_master_write_command(dev, 0x2A);	//Column Address Set
	spi_master_write_data_byte(dev, 0x00);
	spi_master_write_data_byte(dev, 0x00);
	spi_master_write_data_byte(dev, 0x00);
	spi_master_write_data_byte(dev, 0xF0);

	spi_master_write_command(dev, 0x2B);	//Row Address Set
	spi_master_write_data_byte(dev, 0x00);
	spi_master_write_data_byte(dev, 0x00);
	spi_master_write_data_byte(dev, 0x00);
	spi_master_write_data_byte(dev, 0xF0);

	spi_master_write_command(dev, 0x21);	//Display Inversion On
//	delayMS(10);

	spi_master_write_command(dev, 0x13);	//Normal Display Mode On
//	delayMS(10);

	spi_master_write_command(dev, 0x29);	//Display ON
//	delayMS(255);

}
/*==============================================================================
 * BASIC DRAWING FUNCTIONS
 *============================================================================*/

/**
 * @brief Draw a single pixel
 * @param dev TFT device
 * @param x X coordinate
 * @param y Y coordinate
 * @param color RGB565 color
 */
void lcdDrawPixel(TFT_t * dev, uint16_t x, uint16_t y, uint16_t color){
	if (x >= dev->_width) return;
	if (y >= dev->_height) return;

	uint16_t _x = x + dev->_offsetx;
	uint16_t _y = y + dev->_offsety;

	spi_master_write_command(dev, 0x2A);	// set column(x) address
	spi_master_write_addr(dev, _x, _x);
	spi_master_write_command(dev, 0x2B);	// set Page(y) address
	spi_master_write_addr(dev, _y, _y);
	spi_master_write_command(dev, 0x2C);	//	Memory Write
	spi_master_write_data_word(dev, color);
}


/**
 * @brief Draw a Multiple pixel
 * @param dev TFT device
 * @param x X coordinate
 * @param y Y coordinate
 * @paran size size of color array
 * @param color RGB565 color
 */
void lcdDrawMultiPixels(TFT_t * dev, uint16_t x, uint16_t y, uint16_t size, uint16_t * colors) {
	if (x+size > dev->_width) return;
	if (y >= dev->_height) return;

	uint16_t _x1 = x + dev->_offsetx;
	uint16_t _x2 = _x1 + (size-1);
	uint16_t _y1 = y + dev->_offsety;
	uint16_t _y2 = _y1;

	spi_master_write_command(dev, 0x2A);	// set column(x) address
	spi_master_write_addr(dev, _x1, _x2);
	spi_master_write_command(dev, 0x2B);	// set Page(y) address
	spi_master_write_addr(dev, _y1, _y2);
	spi_master_write_command(dev, 0x2C);	//	Memory Write
	spi_master_write_colors(dev, colors, size);
}

/**
 * @brief Draw filled rectangle
 * @param dev TFT device
 * @param x1 Start X
 * @param y1 Start Y
 * @param x2 End X
 * @param y2 End Y
 * @param color Fill color
 */
void lcdDrawFillRect(TFT_t * dev, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color) {
	if (x1 >= dev->_width) return;
	if (x2 >= dev->_width) x2=dev->_width-1;
	if (y1 >= dev->_height) return;
	if (y2 >= dev->_height) y2=dev->_height-1;

	ESP_LOGD(TAG,"offset(x)=%d offset(y)=%d",dev->_offsetx,dev->_offsety);
	uint16_t _x1 = x1 + dev->_offsetx;
	uint16_t _x2 = x2 + dev->_offsetx;
	uint16_t _y1 = y1 + dev->_offsety;
	uint16_t _y2 = y2 + dev->_offsety;

	spi_master_write_command(dev, 0x2A);	// set column(x) address
	spi_master_write_addr(dev, _x1, _x2);
	spi_master_write_command(dev, 0x2B);	// set Page(y) address
	spi_master_write_addr(dev, _y1, _y2);
	spi_master_write_command(dev, 0x2C);	//	Memory Write
	for(int i=_x1;i<=_x2;i++){
		uint16_t size = _y2-_y1+1;
		spi_master_write_color(dev, color, size);
#if 0
		for(j=y1;j<=y2;j++){
			//ESP_LOGD(TAG,"i=%d j=%d",i,j);
			spi_master_write_data_word(dev, color);
		}
#endif
	}
}

/**
 * @brief Turn Display off
 */
void lcdDisplayOff(TFT_t * dev) {
	spi_master_write_command(dev, 0x28);	//Display off
}

/**
 * @brief Turn Display on
 */
void lcdDisplayOn(TFT_t * dev) {
	spi_master_write_command(dev, 0x29);	//Display on
}

/**
 * @brief Fill entire screen with color
 * @param dev TFT device
 * @param color Fill color
 */
void lcdFillScreen(TFT_t * dev, uint16_t color) {
	lcdDrawFillRect(dev, 0, 0, dev->_width-1, dev->_height-1, color);
}

/**
 * @brief Draw a straight line between two points using Bresenham algorithm
 * @param dev TFT device handle
 * @param x1 Start X coordinate
 * @param y1 Start Y coordinate
 * @param x2 End X coordinate
 * @param y2 End Y coordinate
 * @param color Line color (RGB565)
 */
void lcdDrawLine(TFT_t * dev, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color) {
	int i;
	int dx,dy;
	int sx,sy;
	int E;

	/* distance between two points */
	dx = ( x2 > x1 ) ? x2 - x1 : x1 - x2;
	dy = ( y2 > y1 ) ? y2 - y1 : y1 - y2;

	/* direction of two point */
	sx = ( x2 > x1 ) ? 1 : -1;
	sy = ( y2 > y1 ) ? 1 : -1;

	/* inclination < 1 */
	if ( dx > dy ) {
		E = -dx;

		for ( i = 0 ; i <= dx ; i++ ) {
//			lcdDrawPixel(dev, x1, y1, color);
			spi_master_write_command(dev, 0x2A);	// set column(x) address
			spi_master_write_addr(dev, x1, x1);
			spi_master_write_command(dev, 0x2B);	// set Page(y) address
			spi_master_write_addr(dev, y1, y1);
			spi_master_write_command(dev, 0x2C);	//	Memory Write
			spi_master_write_data_word(dev, color);
			x1 += sx;
			E += 2 * dy;
			if ( E >= 0 ) {
			y1 += sy;
			E -= 2 * dx;
		}
	}

	/* inclination >= 1 */
	} else {
		E = -dy;
		for ( i = 0 ; i <= dy ; i++ ) {
//			lcdDrawPixel(dev, x1, y1, color);
			spi_master_write_command(dev, 0x2A);	// set column(x) address
			spi_master_write_addr(dev, x1, x1);
			spi_master_write_command(dev, 0x2B);	// set Page(y) address
			spi_master_write_addr(dev, y1, y1);
			spi_master_write_command(dev, 0x2C);	//	Memory Write
			spi_master_write_data_word(dev, color);
			y1 += sy;
			E += 2 * dx;
			if ( E >= 0 ) {
				x1 += sx;
				E -= 2 * dy;
			}
		}
	}
}

/**
 * @brief Draw an unfilled rectangle
 * @param dev TFT device handle
 * @param x1 Top-left X
 * @param y1 Top-left Y
 * @param x2 Bottom-right X
 * @param y2 Bottom-right Y
 * @param color Border color
 */
void lcdDrawRect(TFT_t * dev, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color) {
	lcdDrawLine(dev, x1, y1, x2, y1, color);
	lcdDrawLine(dev, x2, y1, x2, y2, color);
	lcdDrawLine(dev, x2, y2, x1, y2, color);
	lcdDrawLine(dev, x1, y2, x1, y1, color);
}
/**
 * @brief Draw a circle using midpoint circle algorithm
 * @param dev TFT device handle
 * @param x0 Center X coordinate
 * @param y0 Center Y coordinate
 * @param r Radius
 * @param color Circle color
 */
void lcdDrawCircle(TFT_t * dev, uint16_t x0, uint16_t y0, uint16_t r, uint16_t color) {
	int x;
	int y;
	int err;
	int old_err;

	x=0;
	y=-r;
	err=2-2*r;
	do{
		lcdDrawPixel(dev, x0-x, y0+y, color);
		lcdDrawPixel(dev, x0-y, y0-x, color);
		lcdDrawPixel(dev, x0+x, y0-y, color);
		lcdDrawPixel(dev, x0+y, y0+x, color);
		if ((old_err=err)<=x)	err+=++x*2+1;
		if (old_err>y || err>x) err+=++y*2+1;
	} while(y<0);
}

void ST7789_rotation( TFT_t * dev,uint8_t rotation ){


	spi_master_write_command(dev,0x36);

	  switch (rotation) {

		case 1:
			spi_master_write_data_byte(dev,ST7789_MADCTL_RGB);
				dev->_width = 320;
				dev->_height = 240;
//				ST7789_X_Start = 0;
//				ST7789_Y_Start = 0;
//				ST7789V_ClearScreen(0xFFFF);
		 break;

		case 2:
			spi_master_write_data_byte(dev,ST7789_MADCTL_MX | ST7789_MADCTL_MV | ST7789_MADCTL_RGB);
			dev->_width = 240;
			dev->_height = 320;
//				ST7789_X_Start =0;
//				ST7789_Y_Start =0;
////				ST7789V_ClearScreen(0xFFFF);
   	     break;

	   case 3:
		   spi_master_write_data_byte(dev,ST7789_MADCTL_MX | ST7789_MADCTL_MY | ST7789_MADCTL_RGB);
			dev->_width = 320;
			dev->_height = 240;
//				ST7789_X_Start = 0;
//				ST7789_Y_Start = 0;
//				ST7789V_ClearScreen(COLOR_WHITE);
		 break;

	   case 4:
		   spi_master_write_data_byte(dev,ST7789_MADCTL_MY | ST7789_MADCTL_MV | ST7789_MADCTL_RGB);
			dev->_width = 320;
			dev->_height = 240;
//				ST7789_X_Start =0;
//				ST7789_Y_Start = 0;
//				ST7789V_ClearScreen(COLOR_WHITE);

		 break;

	   default:
		 break;
	  }
}

uint16_t __fgColor = 0;
uint16_t __bgColor = 0;
uint16_t __blend[24];
/*
 * @brief this function blend the foreground and background color
 * @param color1 foreground color
 * @paran color2 background color
 */
void tfstPrepareBlend(uint16_t color1, uint16_t color2) {
    if (__fgColor == color1 && __bgColor == color2) {
        return;
    }
    uint8_t color1Red = color1 >> 11;
    uint8_t color1Green = (color1 >> 5) & 0b00111111;
    uint8_t color1Blue = color1 & 0b00011111;

    uint8_t color2Red = color2 >> 11;
    uint8_t color2Green = (color2 >> 5) & 0b00111111;
    uint8_t color2Blue = color2 & 0b00011111;

    for (uint8_t i = 0; i < 16; i++) {
        float alpha = i / 15.0f;
        float iAlpha = 1 - alpha;
        uint8_t blendRed = (color1Red * alpha) + (color2Red * iAlpha);
        uint8_t blendGreen = (color1Green * alpha) + (color2Green * iAlpha);
        uint8_t blendBlue = (color1Blue * alpha) + (color2Blue * iAlpha);
        __blend[i] = (blendRed << 11) + (blendGreen << 5) + blendBlue;
    }
    __fgColor = color1;
    __bgColor = color2;
}

/*
 * @brief This function draw the character
 * @param x X-cooridnate
 * @param y Y-cooridnate
 * @param c c is for character
 * @param color1 foreground color
 * @paran color2 background color
 */
int tftstDrawCharWithFont(TFT_t * dev,TFTSTCustomFontData *font, uint16_t x, uint16_t y, uint8_t c, uint16_t color, uint16_t bg) {
    tfstPrepareBlend(color, bg);
    TFTSTCustomFontCharData charData = font->charData[c - 32];
    if (charData.left >= 0){
    	spi_master_write_command(dev, 0x2A);	// set column(x) address
//    	spi_master_write_addr(dev, x - charData.size, x + charData.size -1);
    	spi_master_write_addr(dev, x + charData.left, x + charData.left +charData.width - 1);
    	spi_master_write_command(dev, 0x2B);	// set Page(y) address
//    	spi_master_write_addr(dev, y + charData.left, y + charData.left +charData.width - 1);
    	spi_master_write_addr(dev, y + charData.top, dev->_height);
    	spi_master_write_command(dev, 0x2C);	//	Memory Write
//    	printf("\n%c :- x1=%d, x2=%d, y1=%d, y2=%d\n",(char)c,x+charData.left,x + charData.left +charData.width - 1,y + charData.top,dev->_height);
//    	printf("\n%c :- x1=%d, x2=%d, y1=%d, y2=%d \n",(char)c,x+charData.top,dev->_width,y+charData.left,y+charData.left+charData.width-1);
//    	        tftstSetWindow(x + charData.left, x + charData.left + charData.width - 1, y + charData.top, TFTST_HEIGHT);
    } else {
    	spi_master_write_command(dev, 0x2A);	// set column(x) address
    	spi_master_write_addr(dev, x + charData.left, x + charData.left + charData.left + charData.width - 1);
    	spi_master_write_command(dev, 0x2B);	// set Page(y) address
    	spi_master_write_addr(dev, y + charData.top, dev->_height);
    	spi_master_write_command(dev, 0x2C);
//        tftstSetWindow(x + charData.left, x + charData.left + charData.left + charData.width - 1, y + charData.top, TFTST_HEIGHT);
    }

   for (int16_t i = 0; i < charData.size; i++) {
        uint8_t count = charData.compressedData[i] >> 4;
        uint8_t alpha = charData.compressedData[i] & 15;
        for (uint8_t j = 0; j < count; j++) {

            spi_master_write_data_word(dev,__blend[alpha]);
//        	spi_master_write_data_word(dev, color);
        }
    }
return 0;
}
/*
 * @brief This function draw the string
 * @param x X-cooridnate
 * @param y Y-cooridnate
 * @param text text is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void tftstDrawTextWithFont(TFT_t * dev,TFTSTCustomFontData *font, uint16_t x, uint16_t y, char *_text, uint16_t color, uint16_t bg) {
    uint16_t cursor_x, cursor_y,cur_yy;
    uint16_t textsize, i;
    cursor_x = x, cursor_y = y;
    textsize = strlen(_text);
    for (i = 0; i < textsize; i++) {
        TFTSTCustomFontCharData charData = font->charData[_text[i] - 32];
        uint8_t charWidth = charData.width + charData.left;
        tftstDrawCharWithFont(dev,font, cursor_x, cursor_y, _text[i], color, bg);
        cursor_x = cursor_x + charWidth;
    }
}



void displayTimeBattery(TFT_t * dev)
{
	char temp[20]="";
	uint8_t x=0;
	uint16_t color = 0;
	if(hr==12)
		sprintf(temp,"%s %02d:%02d pm",wkday,hr,mn);
	else if(hr>12)
		sprintf(temp,"%s %02d:%02d pm",wkday,hr-12,mn);
	else
		sprintf(temp,"%s %02d:%02d am",wkday,hr,mn);
	lcdDrawFillRect(dev,220,0,320,22,ST7789_COLOR_WHITE);
	tftstDrawTextWithFont(dev,&tftstFont_interBold_13, 225, 5,temp,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
//	lcdDrawRect(dev,10,7,35,17,ST7789_COLOR_GRAY);
//	lcdDrawRect(dev,35,11,37,14,ST7789_COLOR_GRAY);
	if(Battery_CHG)
	{
		uint8_t operation=battery_per/10;
		switch(operation)
		{
		 	 	 	 case 0:
					case 1:
					        x = 17;
							break;
					case 2:
					case 3:
					        x=21;
							break;
					case 4:
					case 5:
					        x=25;
							break;
					case 6:
					case 7:
						    x=29;
							break;
					case 8:
					case 9:
					       x=31;
							break;
					case 10:
					        x=32;
					        break;
							// operator doesn't match any case constant +, -, *, /
				        default:
				            printf("Error! operator is not correct");
		}
	}
	else
	{
		uint8_t operation=battery_per;
				switch(operation/10)
				{
				 	 case 0:
				 	 case 1:
				 		 x = 17;
				 		 break;
				 	 case 2:
				 	 case 3:
				 		 x=21;
				 		 break;
				 	 case 4:
				 	 case 5:
				 		 x=25;
				 		 break;
				 	 case 6:
				 	 case 7:
				 		 x=29;
				 		 break;
				 	 case 8:
				 	 case 9:
				 		 x=31;
				 		 break;
				 	 case 10:
				 		 x=33;
				 		 break;
				 		 // operator doesn't match any case constant +, -, *, /
				 	 default:
				 		 printf("Error! operator is not correct");
				}
	}
	/* Gauge fill color -- independent of the width (x) bucketing above,
	 * which only controls how far the filled rectangle extends. Thresholds
	 * per spec: 0-20% red, 21-40% orange, 41-100% green. */
	if(battery_per <= 20)
		color = ST7789_COLOR_RED;
	else if(battery_per <= 40)
		color = ST778_COLOR_ORANGE;
	else
		color = ST7789_COLOR_GREEN;

	lcdDrawFillRect(dev,13,8,x,15,color);
	lcdDrawFillRect(dev,x,8,33,15,ST7789_COLOR_WHITE);
	sprintf(temp,"%d %%",battery_per);
	lcdDrawFillRect(dev,42,5,82,20,ST7789_COLOR_WHITE);
	if(battery_per>=100)
		tftstDrawTextWithFont(dev,&tftstFont_interBold_13, 42, 5,"1 00 %",ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
	else
		tftstDrawTextWithFont(dev,&tftstFont_interBold_13, 42, 5,temp,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);

//	sprintf(temp,"%f",out_volt);
//	lcdDrawFillRect(dev,0,80,70,20,ST7789_COLOR_WHITE);
//	tftstDrawTextWithFont(dev,&tftstFont_interBold_13, 0, 80,temp,ST7789_COLOR_BLACK,ST7789_COLOR_WHITE);
}

/*
 * @brief This function draw the string in bold 17 pixel size
 * @param x1 X-cooridnate
 * @param y1 Y-cooridnate
 * @param data data is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void displayStringBold(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg)
{
	tftstDrawTextWithFont(dev,&tftstFont_interBold_17, x1, y1,data,color,bg);
}

/* Width in pixels of a string in the given font -- same per-character advance
 * (width + left bearing) that tftstDrawTextWithFont() uses. */
static uint16_t font_text_width(TFTSTCustomFontData *font, char *data)
{
	uint16_t w = 0;
	for (size_t i = 0; data[i] != '\0'; i++)
	{
		if ((uint8_t)data[i] < 32) continue;
		TFTSTCustomFontCharData cd = font->charData[(uint8_t)data[i] - 32];
		w += (uint16_t)(cd.width + cd.left);
	}
	return w;
}

/*
 * @brief Draw a string horizontally centered on column cx (bold 19 / regular 16
 *        fonts). x is clamped at 0 if the text is wider than 2*cx.
 */
void displayStringBold19CenteredAt(TFT_t * dev, uint16_t cx, uint16_t y1, char *data, uint16_t color, uint16_t bg)
{
	uint16_t w = font_text_width(&tftstFont_interBold_18, data);
	displayStringBold_19(dev, (w / 2 < cx) ? (uint16_t)(cx - w / 2) : 0, y1, data, color, bg);
}

void displayStringRegularCenteredAt(TFT_t * dev, uint16_t cx, uint16_t y1, char *data, uint16_t color, uint16_t bg)
{
	uint16_t w = font_text_width(&tftstFont_interRegular_16, data);
	displayStringRegular(dev, (w / 2 < cx) ? (uint16_t)(cx - w / 2) : 0, y1, data, color, bg);
}

/*
 * @brief Width in pixels of a string when drawn with the bold 17 px font
 *        (same per-character advance that tftstDrawTextWithFont uses).
 */
uint16_t displayStringBoldWidth(char *data)
{
	uint16_t w = 0;
	for (size_t i = 0; data[i] != '\0'; i++)
	{
		if ((uint8_t)data[i] < 32) continue;
		TFTSTCustomFontCharData cd = tftstFont_interBold_17.charData[(uint8_t)data[i] - 32];
		w += (uint16_t)(cd.width + cd.left);
	}
	return w;
}

/*
 * @brief Draw a bold 17 px string horizontally centered on the 320 px wide
 *        screen (left-aligned at x=0 if it is wider than the screen).
 */
void displayStringBoldCentered(TFT_t * dev, uint16_t y1, char *data, uint16_t color, uint16_t bg)
{
	uint16_t w = displayStringBoldWidth(data);
	uint16_t x = (w < 320) ? (uint16_t)((320 - w) / 2) : 0;
	displayStringBold(dev, x, y1, data, color, bg);
}

/*
 * @brief This function draw the string in bold 28 pixel size
 * @param x1 X-cooridnate
 * @param y1 Y-cooridnate
 * @param data data is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void displayStringBold_28(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg)
{
	tftstDrawTextWithFont(dev,&tftstFont_interBold_28, x1, y1,data,color,bg);
}

/*
 * @brief This function draw the string in bold 26 pixel size
 * @param x1 X-cooridnate
 * @param y1 Y-cooridnate
 * @param data data is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void displayStringBold_26(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg)
{
	tftstDrawTextWithFont(dev,&tftstFont_interBold_26, x1, y1,data,color,bg);
}

/*
 * @brief This function draw the string in bold 19 pixel size
 * @param x1 X-cooridnate
 * @param y1 Y-cooridnate
 * @param data data is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void displayStringBold_19(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg)
{
	tftstDrawTextWithFont(dev,&tftstFont_interBold_18, x1, y1,data,color,bg);
}

/*
 * @brief This function draw the string in Regular 16 pixel size
 * @param x1 X-cooridnate
 * @param y1 Y-cooridnate
 * @param data data is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void displayStringRegular(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg)
{
	tftstDrawTextWithFont(dev,&tftstFont_interRegular_16, x1, y1,data,color,bg);
}

/*
 * @brief This function draw the string in bold 13 pixel size
 * @param x1 X-cooridnate
 * @param y1 Y-cooridnate
 * @param data data is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void displayStringBold_13(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg)
{
	tftstDrawTextWithFont(dev,&tftstFont_interBold_13, x1, y1,data,color,bg);
}

/*
 * @brief This function draw the string in bold 15 pixel size
 * @param x1 X-cooridnate
 * @param y1 Y-cooridnate
 * @param data data is for print string
 * @param color1 foreground color
 * @paran color2 background color
 */
void displayStringBold_15(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg)
{
	tftstDrawTextWithFont(dev,&tftstFont_interBold_15, x1, y1,data,color,bg);
}


/**
 * @brief Convert 8-bit RGB values to RGB565 format
 * @param r Red component (0–255)
 * @param g Green component (0–255)
 * @param b Blue component (0–255)
 * @return 16-bit RGB565 color value
 */
uint16_t rgb565_conv(uint16_t r,uint16_t g,uint16_t b) {
	return (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/**
 * @brief Set text rendering direction
 * @param dev TFT device handle
 * @param dir Font direction (e.g., DIRECTION0, DIRECTION90)
 */
void lcdSetFontDirection(TFT_t * dev, uint16_t dir) {
	dev->_font_direction = dir;
}

/**
 * @brief Enable font background filling
 * @param dev TFT device handle
 * @param color Background fill color
 */
void lcdSetFontFill(TFT_t * dev, uint16_t color) {
	dev->_font_fill = true;
	dev->_font_fill_color = color;
}
/**
 * @brief Disable font background filling
 * @param dev TFT device handle
 */
void lcdUnsetFontFill(TFT_t * dev) {
	dev->_font_fill = false;
}
/**
 * @brief Enable font underline
 * @param dev TFT device handle
 * @param color Underline color
 */
void lcdSetFontUnderLine(TFT_t * dev, uint16_t color) {
	dev->_font_underline = true;
	dev->_font_underline_color = color;
}
/**
 * @brief Disable font underline
 * @param dev TFT device handle
 */
void lcdUnsetFontUnderLine(TFT_t * dev) {
	dev->_font_underline = false;
}

/**
 * @brief Turn OFF LCD backlight
 * @param dev TFT device handle
 */
void lcdBacklightOff(TFT_t * dev) {
	if(dev->_bl >= 0) {
		gpio_set_level( dev->_bl, 0 );
	}
}

/**
 * @brief Turn ON LCD backlight
 * @param dev TFT device handle
 */
void lcdBacklightOn(TFT_t * dev) {
	if(dev->_bl >= 0) {
		gpio_set_level( dev->_bl, 1 );
	}
}

/**
 * @brief Disable display color inversion
 * @param dev TFT device handle
 */
void lcdInversionOff(TFT_t * dev) {
	spi_master_write_command(dev, 0x20);	//Display Inversion Off
}

/**
 * @brief Enable display color inversion
 * @param dev TFT device handle
 */
void lcdInversionOn(TFT_t * dev) {
	spi_master_write_command(dev, 0x21);	//Display Inversion On
}
