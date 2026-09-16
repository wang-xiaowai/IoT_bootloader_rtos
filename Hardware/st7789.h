#ifndef ST7789_H_
#define ST7789_H_

#include "stm32f10x.h"
/*st7789屏幕参数*/
#define ST7789_WIDTH  240
#define ST7789_HEIGHT 320

#define     RED          0XF800	  
#define     GREEN        0X07E0	  
#define     BLUE         0X001F	  
#define     WHITE        0XFFFF	  

typedef struct{
	const uint8_t *data;	
	uint8_t       width;	
	uint8_t      height;	
	char 					start;	
	uint8_t      format;	
}font_t;

extern const font_t font_8x16;
extern const font_t font_16x32;

void st7789_init(void);
void st7789_set_color(uint16_t x0,uint16_t y0,uint16_t x1,uint16_t y1,uint16_t color);
void st7789_show_char(uint16_t x,uint16_t y,char ch,uint16_t color,uint16_t bg_color,const font_t *font);
void st7789_show_string(uint16_t x,uint16_t y,const char *string,uint16_t color,uint16_t bg_color,const font_t *font);
void st7789_show_char_scaled(uint16_t x,uint16_t y,char ch,uint8_t scale,uint16_t color,uint16_t bg_color,const font_t *font);
void st7789_show_string_scaled(uint16_t x,uint16_t y,const char *string,uint8_t scale,uint16_t color,uint16_t bg_color,const font_t *font);
void st7789_show_bitmap_16x16(uint16_t x,uint16_t y,const uint8_t *bitmap,uint16_t color,uint16_t bg_color);
void st7789_show_num(uint16_t x,uint16_t y,uint16_t num,uint16_t color,uint16_t bg_color,const font_t *font);
void st7789_draw_image(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t color,const uint8_t *mask);

#endif
