#ifndef MAIN_ST7789_H_
#define MAIN_ST7789_H_

#include "driver/spi_master.h"
#include <stdint.h>

#define RED			    0xf800
#define GREEN			0x07e0
#define BLUE			0x001f
#define BLACK			0x0000
#define WHITE			0xffff
#define GRAY			0x8c51
#define YELLOW			0xFFE0
#define CYAN			0x07FF
#define PURPLE			0xF81F


#define DIRECTION0		    0
#define DIRECTION90		    1
#define DIRECTION180		2
#define DIRECTION270		3


typedef struct {
	uint16_t _width;
	uint16_t _height;
	uint16_t _offsetx;
	uint16_t _offsety;
	uint16_t _font_direction;
	uint16_t _font_fill;
	uint16_t _font_fill_color;
	uint16_t _font_underline;
	uint16_t _font_underline_color;
	int16_t _dc;
	int16_t _bl;
	spi_device_handle_t _SPIHandle;
} TFT_t;
typedef struct { // Data stored PER GLYPH
	uint16_t bitmapOffset;     // Pointer into GFXfont->bitmap
	uint8_t  width, height;    // Bitmap dimensions in pixels
	uint8_t  xAdvance;         // Distance to advance cursor (x axis)
	int8_t   xOffset, yOffset; // Dist from cursor position to UL corner
} GFXglyph;

typedef struct { // Data stored for FONT AS A WHOLE:
	uint8_t  *bitmap;      // Glyph bitmaps, concatenated
	GFXglyph *glyph;       // Glyph array
	uint8_t   first, last; // ASCII extents
	uint8_t   yAdvance;    // Newline distance (y axis)
} GFXfont;
typedef struct TFTSTCustomFontCharData {
    int8_t left;
    int8_t top;
    uint8_t width;
    uint16_t size;
    uint8_t *compressedData;
} TFTSTCustomFontCharData;

typedef struct TFTSTCustomFontData {
    uint8_t size;
    TFTSTCustomFontCharData *charData;
} TFTSTCustomFontData;
void displayStringbold13PX(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void displayTemperature(TFT_t * dev);
void displayTimeBattery(TFT_t * dev);
void displayStringBold(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void displayStringBold19CenteredAt(TFT_t * dev, uint16_t cx, uint16_t y1, char *data, uint16_t color, uint16_t bg);
void displayStringRegularCenteredAt(TFT_t * dev, uint16_t cx, uint16_t y1, char *data, uint16_t color, uint16_t bg);
uint16_t displayStringBoldWidth(char *data);
void displayStringBoldCentered(TFT_t * dev, uint16_t y1, char *data, uint16_t color, uint16_t bg);
void displayStringBold_19(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void displayStringRegular(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void displayStringBold_13(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void displayStringBold_15(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void displayStringBold_28(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void displayStringBold_26(TFT_t * dev, uint16_t x1, uint16_t y1, char *data, uint16_t color,uint16_t bg);
void ST7789_rotation( TFT_t * dev,uint8_t rotation );
void tftstDrawTextWithFont(TFT_t * dev,TFTSTCustomFontData *font, uint16_t x, uint16_t y, char *_text, uint16_t color, uint16_t bg);
int  tftstDrawCharWithFont(TFT_t * dev,TFTSTCustomFontData *font, uint16_t x, uint16_t y, uint8_t c, uint16_t color, uint16_t bg);
void delayMS(int ms);
void lcdInit(TFT_t * dev, int width, int height, int offsetx, int offsety);
void lcdDrawPixel(TFT_t * dev, uint16_t x, uint16_t y, uint16_t color);
void lcdDrawMultiPixels(TFT_t * dev, uint16_t x, uint16_t y, uint16_t size, uint16_t * colors);
void lcdDrawFillRect(TFT_t * dev, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void lcdDisplayOff(TFT_t * dev);
void lcdDisplayOn(TFT_t * dev);
void lcdFillScreen(TFT_t * dev, uint16_t color);
void lcdDrawLine(TFT_t * dev, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void lcdDrawRect(TFT_t * dev, uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void lcdSetFontDirection(TFT_t * dev, uint16_t);
void lcdSetFontFill(TFT_t * dev, uint16_t color);
void lcdUnsetFontFill(TFT_t * dev);
void lcdSetFontUnderLine(TFT_t * dev, uint16_t color);
void lcdUnsetFontUnderLine(TFT_t * dev);
void lcdBacklightOff(TFT_t * dev);
void lcdBacklightOn(TFT_t * dev);
void lcdInversionOff(TFT_t * dev);
void lcdInversionOn(TFT_t * dev);
void lcdDrawCircle(TFT_t * dev, uint16_t x0, uint16_t y0, uint16_t r, uint16_t color);
uint16_t rgb565_conv(uint16_t r, uint16_t g, uint16_t b);
#endif /* MAIN_ST7789_H_ */

