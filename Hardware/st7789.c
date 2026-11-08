#include "stm32f10x.h"
#include "st7789.h"
#include "stdbool.h"
#include "stdio.h"
#include "usart.h"
#include "log_service.h"
#include "Delay.h"

/* ST7789 pin definitions */
#define CLK_PORT     GPIOA
#define CLK_PIN      GPIO_Pin_5
#define MOSI_PORT    GPIOA
#define MOSI_PIN     GPIO_Pin_7              /* hardware SPI1 */
#define CS_PORT      GPIOB
#define CS_PIN       GPIO_Pin_0
#define DC_PORT      GPIOA
#define DC_PIN       GPIO_Pin_4
#define RST_PORT     GPIOB
#define RST_PIN      GPIO_Pin_10
#define BL_PORT      GPIOA
#define BL_PIN       GPIO_Pin_8

#define SPI_CS_0     GPIO_ResetBits(CS_PORT, CS_PIN)
#define SPI_CS_1     GPIO_SetBits(CS_PORT, CS_PIN)
#define SPI_DC_0     GPIO_ResetBits(DC_PORT, DC_PIN)
#define SPI_DC_1     GPIO_SetBits(DC_PORT, DC_PIN)
#define SPI_RST_0    GPIO_ResetBits(RST_PORT, RST_PIN)
#define SPI_RST_1    GPIO_SetBits(RST_PORT, RST_PIN)
#define SPI_BL_0     GPIO_ResetBits(BL_PORT, BL_PIN)
#define SPI_BL_1     GPIO_SetBits(BL_PORT, BL_PIN)

static void st7789_lowlevel_init(void)
{
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;       /* hardware SPI1: alternate function push-pull */
    gpio.GPIO_Pin   = CLK_PIN | MOSI_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Pin   = BL_PIN | DC_PIN;       /* GPIOA: backlight + data/command */
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Pin   = CS_PIN | RST_PIN;      /* GPIOB: chip select + reset */
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    SPI_InitTypeDef SPI_InitStruct;
    SPI_InitStruct.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_4;
    SPI_InitStruct.SPI_CPHA              = SPI_CPHA_1Edge;
    SPI_InitStruct.SPI_CPOL              = SPI_CPOL_Low;
    SPI_InitStruct.SPI_CRCPolynomial     = 0x00;
    SPI_InitStruct.SPI_DataSize          = SPI_DataSize_8b;
    SPI_InitStruct.SPI_Direction         = SPI_Direction_1Line_Tx;
    SPI_InitStruct.SPI_FirstBit          = SPI_FirstBit_MSB;
    SPI_InitStruct.SPI_Mode              = SPI_Mode_Master;
    SPI_InitStruct.SPI_NSS               = SPI_NSS_Soft;
    SPI_Init(SPI1, &SPI_InitStruct);

    SPI_Cmd(SPI1, ENABLE);
}

/* 正常情况下 TXE 很快已置位；只有未就绪时才进入带超时的慢路径。 */
static bool st7789_wait_txe_timeout(void)
{
	uint32_t start=DWT_Tick_Get();
	uint32_t target_tick=100U*(SystemCoreClock/1000U);

	while((SPI1->SR & SPI_I2S_FLAG_TXE)==0U)
	{
		if((DWT_Tick_Get()-start)>target_tick)
		{
			usart_print("[spi_flag]SPI_I2S_FLAG_TXE error\n");
			return false;
		}
	}
	return true;
}

static bool spi_wait_ack(uint16_t SPI_I2S_FLAG,FlagStatus flag,uint32_t timeout_ms)
{
	uint32_t start = DWT_Tick_Get();
	uint32_t target_tick = timeout_ms*(SystemCoreClock/1000);
	while (SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG) == flag)
	{
		if(DWT_Tick_Get()-start>target_tick)		//超时任未应答
		{
			usart_print("Spi Wait ack TIMEOUT\n");
			return false;
		}
	}
	return true;
}

static void st7789_write_cmd(uint16_t cmd)
{
    SPI_DC_0;
    SPI_CS_0;
    SPI_I2S_SendData(SPI1, cmd);
    if(!spi_wait_ack(SPI_I2S_FLAG_TXE,RESET,100))   /* wait TX empty */
		{
			usart_print("[spi_flag]SPI_I2S_FLAG_TXE error\n");
			return;
		}
    if(!spi_wait_ack(SPI_I2S_FLAG_BSY,SET,100))     /* wait shift register done */
		{
			usart_print("[spi_flag]SPI_I2S_FLAG_BSY error\n");
			return;
		}
    SPI_CS_1;
}

static void st7789_write_data(uint16_t data)
{
    SPI_DC_1;
    SPI_CS_0;
    SPI_I2S_SendData(SPI1, data);
    if(!spi_wait_ack(SPI_I2S_FLAG_TXE,RESET,100))   /* wait TX empty */
		{
			usart_print("[spi_flag]SPI_I2S_FLAG_TXE error\n");
			return;
		}
    if(!spi_wait_ack(SPI_I2S_FLAG_BSY,SET,100))     /* wait shift register done */
		{
			usart_print("[spi_flag]SPI_I2S_FLAG_BSY error\n");
			return;
		}
    SPI_CS_1;
}
/*优化函数，st7789_write_data()写数据每个字节都拉cs，还得等标志位，下面优化后是数据流的形式，全部数据写完才拉cs，才等busy位*/
/*直接操作寄存器，减少库函数的调用，减少开销*/
static void st7789_spi_write(uint8_t data)
{
	/*
	 * 大多数情况下，上一个字节发送期间 CPU 已完成循环，
	 * 此时 TXE 已经为 1；直接写 DR，避免每字节调用等待函数。
	 */
	if((SPI1->SR & SPI_I2S_FLAG_TXE)==0U)
	{
		/* 外设异常或 CPU 罕见地比 SPI 快时，才执行带超时保护的等待。 */
		if(!st7789_wait_txe_timeout())
		{
			usart_print("[spi_flag]SPI_I2S_FLAG_TXE error\n");
			return;
		}
	}

	SPI1->DR=(uint16_t)data;
}
static void st7789_spi_wait_busy(void)
{
	if(!spi_wait_ack(SPI_I2S_FLAG_BSY,SET,100))     /* wait shift register done */
	{
		usart_print("[spi_flag]SPI_I2S_FLAG_BSY error\n");
		return;
	}
}

static void st7789_begin_write(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
	 if (x1 >= ST7789_WIDTH || y1 >= ST7789_HEIGHT || x1 < x0 || y1 < y0)
        return;
	SPI_CS_0;
	
	SPI_DC_0;			//命令
	st7789_spi_write(0x2A);
	st7789_spi_wait_busy();
	
	SPI_DC_1;			//数据	
	st7789_spi_write(x0>>8);
	st7789_spi_write(x0);
	st7789_spi_write(x1>>8);
	st7789_spi_write(x1);
	st7789_spi_wait_busy();
	
	SPI_DC_0;			//命令
	st7789_spi_write(0x2B);
	st7789_spi_wait_busy();
	
	SPI_DC_1;			//数据	
	st7789_spi_write(y0>>8);
	st7789_spi_write(y0);
	st7789_spi_write(y1>>8);
	st7789_spi_write(y1);
	st7789_spi_wait_busy();
	
	SPI_DC_0;			//命令
	st7789_spi_write(0x2C);
	st7789_spi_wait_busy();
	/*后面都是像素数据*/
	SPI_DC_1;
}

static void st7789_end_write(void)
{
	/*等发完最后一个字节，拉高cs*/
	st7789_spi_wait_busy();
	SPI_CS_1;
}

/* clear screen to white */
static void st7789_clear(void)
{
    st7789_begin_write(0,0,ST7789_WIDTH-1,ST7789_HEIGHT-1);
    for (uint16_t i = 0; i < ST7789_WIDTH; i++)
    {
        for (uint16_t j = 0; j < ST7789_HEIGHT; j++)
        {
            st7789_spi_write(0xff);
            st7789_spi_write(0xff);
        }
    }
		st7789_end_write();
}

/* fill a rectangular area with solid color */
void st7789_set_color(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color)
{
    st7789_begin_write(x0,y0,x1,y1);           
    uint16_t width  = (x1 - x0 + 1);
    uint16_t height = (y1 - y0 + 1);
    for (uint16_t i = 0; i < width; i++)
    {
        for (uint16_t j = 0; j < height; j++)
        {
            st7789_spi_write(color >> 8);
            st7789_spi_write(color & 0xff);
        }
    }
		st7789_end_write();
}

/*
 * Draw a single character using row-major font (逐行式, MSB-first).
 *
 * Row-major layout: each row occupies bytes_per_row bytes, stored left-to-right.
 * bytes_per_row = (font->width + 7) / 8   (e.g. 8-wide = 1, 16-wide = 2)
 *
 * Byte index within the character:
 *   char_offset  = (ch - font->start) * font->height * bytes_per_row
 *   byte_index   = char_offset + row * bytes_per_row + col / 8
 *   bit mask     = 0x80 >> (col & 7)       (MSB = leftmost pixel)
 */
void st7789_show_char(uint16_t x, uint16_t y, char ch, uint16_t color, uint16_t bg_color,const font_t *font)
{
		if(ch < font->start || ch > font->start + 94)
			return;
    uint8_t  bytes_per_row = (font->width + 7) / 8;			//一行字节数
    uint16_t char_offset   = (ch - font->start) * font->height * bytes_per_row;		//(ch - font->start)就是ch在字模库里是第几个
				//ch在数组里面的偏移量																											//font->height * bytes_per_row每个字占几个字节
    st7789_begin_write(x, y, x - 1 + font->width, y - 1 + font->height);
		//逐行写
    for (uint16_t row = 0; row < font->height; row++)				//行
    {
        for (uint16_t col = 0; col < font->width; col++)		//列
        {
            uint16_t byte_index = char_offset + row * bytes_per_row + col/8;
            uint8_t  font_byte  = font->data[byte_index];

            if (!(font_byte & (0x80 >> (col & 7))))
            {
                st7789_spi_write(color >> 8);
                st7789_spi_write(color & 0xff);
            }
            else
            {
                st7789_spi_write(bg_color >> 8);
                st7789_spi_write(bg_color & 0xff);
            }
        }
    }
		st7789_end_write();
}

void st7789_show_string(uint16_t x, uint16_t y, const char *string, uint16_t color, uint16_t bg_color,const font_t *font)
{
    for (uint8_t i = 0; string[i] != '\0'; i++)
    {
        st7789_show_char(x + i * font->width, y, string[i], color, bg_color, font);
    }
}

/*
 * 按整数倍放大现有ASCII字模。一次设置完整窗口并连续写像素，
 * 用于时钟等需要更大字号、但不值得再保存一套字模的区域。
 */
void st7789_show_char_scaled(uint16_t x,uint16_t y,char ch,uint8_t scale,
								 uint16_t color,uint16_t bg_color,const font_t *font)
{
	uint8_t bytes_per_row;
	uint16_t char_offset;
	uint16_t row,col;
	uint8_t repeat_x,repeat_y;
	uint16_t pixel_color;

	if(scale==0U || ch<font->start || ch>font->start+94)
		return;
	if(x+font->width*scale>ST7789_WIDTH || y+font->height*scale>ST7789_HEIGHT)
		return;

	bytes_per_row=(font->width+7U)/8U;		//每行字节数
	char_offset=(uint16_t)(ch-font->start)*font->height*bytes_per_row;
	st7789_begin_write(x,y,x+font->width*scale-1U,y+font->height*scale-1U);

	for(row=0;row<font->height;row++)
	{
		for(repeat_y=0;repeat_y<scale;repeat_y++)
		{
			for(col=0;col<font->width;col++)
			{
				uint8_t font_byte=font->data[char_offset+row*bytes_per_row+col/8U];
				pixel_color=(font_byte&(0x80U>>(col&7U))) ? bg_color:color;
				for(repeat_x=0;repeat_x<scale;repeat_x++)
				{
					st7789_spi_write(pixel_color>>8);
					st7789_spi_write(pixel_color&0xFFU);
				}
			}
		}
	}
	st7789_end_write();
}

void st7789_show_string_scaled(uint16_t x,uint16_t y,const char *string,uint8_t scale,
									 uint16_t color,uint16_t bg_color,const font_t *font)
{
	uint8_t i;
	for(i=0;string[i]!='\0';i++)
	{
		st7789_show_char_scaled(x+i*font->width*scale,y,string[i],scale,color,bg_color,font);
	}
}

/* 16x16逐行点阵，MSB-first，位1为前景；每个汉字固定占32字节。 */
void st7789_show_bitmap_16x16(uint16_t x,uint16_t y,const uint8_t *bitmap,
									 uint16_t color,uint16_t bg_color)
{
	uint16_t row,col;
	uint16_t pixel_color;

	if(bitmap==0 || x+16U>ST7789_WIDTH || y+16U>ST7789_HEIGHT)
		return;

	st7789_begin_write(x,y,x+15U,y+15U);
	for(row=0;row<16U;row++)
	{
		for(col=0;col<16U;col++)
		{
			pixel_color=(bitmap[row*2U+col/8U]&(0x80U>>(col&7U))) ? color:bg_color;
			st7789_spi_write(pixel_color>>8);
			st7789_spi_write(pixel_color&0xFFU);
		}
	}
	st7789_end_write();
}

void st7789_show_num(uint16_t x, uint16_t y, uint16_t num, uint16_t color, uint16_t bg_color,const font_t *font)
{
    uint16_t divisor = 1;
    while (num / divisor >= 10)
    {
        divisor *= 10;
    }
    while (divisor > 0)
    {
        st7789_show_char(x, y, num / divisor + '0', color, bg_color, font);
        x += font->width;
        num %= divisor;
        divisor /= 10;
    }
}
/*
 * 绘制 1 bit 透明蒙版图片。
 * 蒙版按行排列，每个字节的 bit7 对应最左侧像素；bit 为 0 的像素完全跳过，
 * 因此不会覆盖屏幕上已经显示的背景内容。
 */
void st7789_draw_image(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t color,const uint8_t *mask)
{
	//边界限制
	if(x>=ST7789_WIDTH || y>=ST7789_HEIGHT || x>=ST7789_WIDTH-width
		|| y>=ST7789_HEIGHT-height || width==0 || height == 0)
		return;
	//算出总共字节数
	uint16_t byte_per_row=(width+7u)/8u;			//为了能找到
	
	for(uint16_t row=0;row<height;row++)
	{
		  uint16_t col=0;
			while(col<width)
			{
				//跳过非像素点
				while(col<width && !(mask[byte_per_row*row+(col/8u)] & (0x80>>(col & 7u))))
				{
					col++;			//找下一位，找到需要填充的再跳出循环
				}
				if(col>=width)
				{
					break;//这一行，找完了都没找到填充点，直接跳出来，不找了，省时间
				}
				uint16_t start=col;
				//遍历连续像素点
				while(col<width && (mask[byte_per_row*row+(col/8u)] & (0x80>>(col & 7u))))
				{
					col++;			//找下一位，找到需要填充的再跳出循环
				}
				uint16_t end=col-1;
				st7789_begin_write(x+start,y+row,x+end,y+row);		//逐行写
				for(uint16_t i=start;i<=end;i++)
				{
					st7789_spi_write(color>>8);
					st7789_spi_write(color & 0xff);
				}
				st7789_end_write();
			}
	}
}

void st7789_init(void)
{
    st7789_lowlevel_init();

    /* hardware reset sequence */
    SPI_RST_0;
    DWT_Delay_ms(10);
    SPI_RST_1;
    DWT_Delay_ms(120);
    SPI_BL_1;                           /* turn on backlight */

    st7789_write_cmd(0x01);             /* software reset */
    DWT_Delay_ms(120);

    st7789_write_cmd(0x11);             /* sleep out */
    DWT_Delay_ms(120);

    st7789_write_cmd(0x3A);             /* 65K color mode */
    st7789_write_data(0x05);
    st7789_write_cmd(0xC5);             /* VCOM */
    st7789_write_data(0x1A);
    st7789_write_cmd(0x36);             /* display direction */
    st7789_write_data(0x00);

    st7789_write_cmd(0xb2);             /* porch setting */
    st7789_write_data(0x05);
    st7789_write_data(0x05);
    st7789_write_data(0x00);
    st7789_write_data(0x33);
    st7789_write_data(0x33);

    st7789_write_cmd(0xb7);             /* gate control */
    st7789_write_data(0x05);            /* 12.2v - 10.43v */

    st7789_write_cmd(0xBB);             /* VCOM */
    st7789_write_data(0x3F);

    st7789_write_cmd(0xC0);             /* power control */
    st7789_write_data(0x2c);

    st7789_write_cmd(0xc2);             /* VDV and VRH command enable */
    st7789_write_data(0x01);

    st7789_write_cmd(0xC3);             /* VRH set */
    st7789_write_data(0x0F);

    st7789_write_cmd(0xC4);             /* VDV set */
    st7789_write_data(0x20);

    st7789_write_cmd(0xC6);
    st7789_write_data(0x01);

    st7789_write_cmd(0xd0);
    st7789_write_data(0xa4);
    st7789_write_data(0xa1);

    st7789_write_cmd(0xE8);
    st7789_write_data(0x03);

    st7789_write_cmd(0xE9);
    st7789_write_data(0x09);
    st7789_write_data(0x09);
    st7789_write_data(0x08);

    st7789_write_cmd(0xE0);             /* positive gamma */
    st7789_write_data(0xD0);
    st7789_write_data(0x05);
    st7789_write_data(0x09);
    st7789_write_data(0x09);
    st7789_write_data(0x08);
    st7789_write_data(0x14);
    st7789_write_data(0x28);
    st7789_write_data(0x33);
    st7789_write_data(0x3F);
    st7789_write_data(0x07);
    st7789_write_data(0x13);
    st7789_write_data(0x14);
    st7789_write_data(0x28);
    st7789_write_data(0x30);

    st7789_write_cmd(0xE1);             /* negative gamma */
    st7789_write_data(0xD0);
    st7789_write_data(0x05);
    st7789_write_data(0x09);
    st7789_write_data(0x09);
    st7789_write_data(0x08);
    st7789_write_data(0x03);
    st7789_write_data(0x24);
    st7789_write_data(0x32);
    st7789_write_data(0x32);
    st7789_write_data(0x3B);
    st7789_write_data(0x14);
    st7789_write_data(0x13);
    st7789_write_data(0x28);
    st7789_write_data(0x2F);

    st7789_write_cmd(0x20);             /* invert off */
    DWT_Delay_ms(120);
    st7789_write_cmd(0x29);             /* display on */
    st7789_clear();
}
