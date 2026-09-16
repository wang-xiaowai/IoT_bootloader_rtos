#ifndef __OLED_H
#define __OLED_H

#include "stdint.h"
#include "stdio.h"
#include "stdbool.h"

void oled_init(void);
void oled_clear(void);
bool oled_show_char(uint16_t page,uint16_t col,char ch);
void oled_show_string(uint16_t page,uint16_t col,char *string);
bool oled_show_string_batch(uint16_t page,uint16_t col,const char *string);
void oled_show_num(uint16_t page,uint16_t col,uint32_t num);
//void OLED_ShowSignedNum(uint8_t Line, uint8_t Column, int32_t Number, uint8_t Length);
//void OLED_ShowHexNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length);
//void OLED_ShowBinNum(uint8_t Line, uint8_t Column, uint32_t Number, uint8_t Length);
//void Oled_Show_Image(unsigned char *image);

#endif
