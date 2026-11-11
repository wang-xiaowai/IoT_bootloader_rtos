#include "stm32f10x.h"
#include "stdbool.h"
#include "usart.h"
#include "log_service.h"
#include "Delay.h"
#include "OLED_Font.h"

#define IIC1_SDA   GPIO_Pin_7
#define IIC1_SCL   GPIO_Pin_6

#define OLED_ADDR  0x78

#define OLED_WIDTH             128U
#define OLED_PAGE_COUNT          8U
#define OLED_CHAR_WIDTH          8U
#define OLED_FONT_FIRST_CHAR    ' '
#define OLED_FONT_LAST_CHAR     '~'

volatile uint16_t dbg_first_cr1;
volatile uint16_t dbg_first_sr1;
volatile uint16_t dbg_first_sr2;
volatile uint16_t dbg_first_gpio;
volatile uint8_t dbg_first_valid;
volatile uint32_t dbg_first_event;

static void i2c_capture_first_error(uint32_t event)
{
    if (!dbg_first_valid)
    {
        dbg_first_cr1 = I2C1->CR1;
        dbg_first_sr1 = I2C1->SR1;
        dbg_first_sr2 = I2C1->SR2;
        dbg_first_gpio = GPIOB->IDR;
        dbg_first_valid = 1U;
			  dbg_first_event = event;
    }
		static char buf[40];
		snprintf(buf,sizeof(buf),"%u,%u,%u,%u,%u\n",dbg_first_cr1,dbg_first_sr1,dbg_first_sr2,dbg_first_gpio,dbg_first_event);
		usart_print(buf);
}

static void iic1_init(void)
{
	GPIO_InitTypeDef gpio;
	gpio.GPIO_Mode = GPIO_Mode_AF_OD;		//iic引脚要用上拉电阻加开漏模式
	gpio.GPIO_Pin = IIC1_SDA | IIC1_SCL;
	gpio.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOB,&gpio);
	
	I2C_InitTypeDef iiC;
	iiC.I2C_Ack = I2C_Ack_Enable;
	iiC.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
	iiC.I2C_ClockSpeed = 100000;		 //oled支持100khz标准模式跟400khz快速模式
	iiC.I2C_DutyCycle = I2C_DutyCycle_2;
	iiC.I2C_Mode = I2C_Mode_I2C;
	iiC.I2C_OwnAddress1 = 0x00;			//stm32的地址，这里配置为只做主机，不响应
	I2C_Init(I2C1,&iiC);
	
	I2C_Cmd(I2C1,ENABLE);
}

/*不要死等，增加超时保护*/
static bool iic_wait_ack(uint32_t ack,uint32_t timeout_ms)
{
	uint32_t start = DWT_Tick_Get();
	uint32_t target_tick = timeout_ms*(SystemCoreClock/1000);
	
	while(!I2C_CheckEvent(I2C1,ack))
	{
		if(DWT_Tick_Get()-start>target_tick)		//超时任未应答
		{
			i2c_capture_first_error(ack);
			usart_print("IIC Wait ack TIMEOUT\n");
			return false;
		}
	}
	return true;
}

static bool oled_write_cmd(uint8_t cmd)
{
	I2C_GenerateSTART(I2C1,ENABLE);
	if(!iic_wait_ack(I2C_EVENT_MASTER_MODE_SELECT,10))
	{
		//打印信息
		return false;
	}
	I2C_Send7bitAddress(I2C1,OLED_ADDR,I2C_Direction_Transmitter);
	if(!iic_wait_ack(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED,10))
	{
		//打印信息
		return false;
	}
	I2C_SendData(I2C1,0x00);		//控制字节  命令
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
	{
		//打印信息
		return false;
	}
	I2C_SendData(I2C1,cmd);			//命令内容
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
	{
		//打印信息
		return false;
	}
	I2C_GenerateSTOP(I2C1,ENABLE);
	return true;
}

static bool oled_write_cmds(const uint8_t *cmds,uint16_t len)
{
	I2C_GenerateSTART(I2C1,ENABLE);
	if(!iic_wait_ack(I2C_EVENT_MASTER_MODE_SELECT,10))
	{
		usart_print("[err]I2C_EVENT_MASTER_MODE_SELECT\n");
		goto fail;
	}
	I2C_Send7bitAddress(I2C1,OLED_ADDR,I2C_Direction_Transmitter);
	if(!iic_wait_ack(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED,10))
	{
		usart_print("[err]I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED\n");
		goto fail;
	}
	I2C_SendData(I2C1,0x00);		//控制字节  命令
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
	{
		usart_print("[err]I2C_EVENT_MASTER_BYTE_TRANSMITTED\n");
		goto fail;
	}
	for(uint16_t i=0;i<len;i++)
	{
		I2C_SendData(I2C1,cmds[i]);			//命令内容
		if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
		{
			usart_print("[err]I2C_EVENT_MASTER_BYTE_TRANSMITTED\n");
			goto fail;
		}
	}
	I2C_GenerateSTOP(I2C1,ENABLE);
	return true;

fail:
	/*
	 * 批量事务中任一步失败都主动发送 STOP，避免总线保持在忙状态，
	 * 否则下一次 OLED 刷新可能继续等待同一笔未结束的事务。
	 */
	I2C_GenerateSTOP(I2C1,ENABLE);
	return false;
}

static bool oled_set_cursor_batch(uint16_t page, uint16_t col)
{
    uint8_t cmds[3];

    cmds[0]=(uint8_t)(0xB0U | page);
    cmds[1]=(uint8_t)(col & 0x0FU);
    cmds[2]=(uint8_t)(0x10U | (col>>4));

    return oled_write_cmds(cmds,3U);
}

/*
 * 在同一次 I2C 数据事务中连续发送一整段字符串的半页字模。
 * offset 为 0 时发送每个字符的上 8 bytes，为 8 时发送下 8 bytes。
 * 直接遍历字模可以避免在 1 KB 栈中再建立临时拼接缓冲区。
 */
static bool oled_write_text_half(const char *string,uint16_t count,uint8_t offset)
{
	uint16_t i;
	uint8_t j;

	I2C_GenerateSTART(I2C1,ENABLE);
	if(!iic_wait_ack(I2C_EVENT_MASTER_MODE_SELECT,10))
		goto fail;

	I2C_Send7bitAddress(I2C1,OLED_ADDR,I2C_Direction_Transmitter);
	if(!iic_wait_ack(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED,10))
		goto fail;

	I2C_SendData(I2C1,0x40);            /* 后续字节全部写入 OLED 显存。 */
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
		goto fail;

	for(i=0U;i<count;i++)
	{
		uint8_t font_index=(uint8_t)string[i]-(uint8_t)OLED_FONT_FIRST_CHAR;
		for(j=0U;j<OLED_CHAR_WIDTH;j++)
		{
			I2C_SendData(I2C1,OLED_F8x16[font_index][offset+j]);
			if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
				goto fail;
		}
	}

	I2C_GenerateSTOP(I2C1,ENABLE);
	return true;

fail:
	/* 失败时也结束当前事务，使下一次变化检测仍能正常重试。 */
	I2C_GenerateSTOP(I2C1,ENABLE);
	return false;
}

static bool oled_write_cmd2(uint8_t cmd,uint8_t arg)
{
	I2C_GenerateSTART(I2C1,ENABLE);
	if(!iic_wait_ack(I2C_EVENT_MASTER_MODE_SELECT,10))
	{
		//打印信息
		return false;
	}
	I2C_Send7bitAddress(I2C1,OLED_ADDR,I2C_Direction_Transmitter);
	if(!iic_wait_ack(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED,10))
	{
		//打印信息
		return false;
	}
	I2C_SendData(I2C1,0x00);		//控制字节  命令
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
	{
		//打印信息
		return false;
	}
	I2C_SendData(I2C1,cmd);			//命令内容
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
	{
		//打印信息
		return false;
	}
	I2C_SendData(I2C1,arg);			//命令内容
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
	{
		//打印信息
		return false;
	}
	I2C_GenerateSTOP(I2C1,ENABLE);
	return true;
}

static bool oled_write_datas(const uint8_t *data,uint16_t len)
{
	I2C_GenerateSTART(I2C1,ENABLE);
	if(!iic_wait_ack(I2C_EVENT_MASTER_MODE_SELECT,10))
	{
		//打印信息
		return false;
	}
	I2C_Send7bitAddress(I2C1,OLED_ADDR,I2C_Direction_Transmitter);
	if(!iic_wait_ack(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED,10))
	{
		//打印信息
		return false;
	}
	I2C_SendData(I2C1,0x40);		//控制字节  命令
	if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
	{
		//打印信息
		return false;
	}
	for(uint16_t i=0;i<len;i++)
	{
		I2C_SendData(I2C1,data[i]);			//命令内容
		if(!iic_wait_ack(I2C_EVENT_MASTER_BYTE_TRANSMITTED,10))
		{
			//打印信息
			return false;
		}
	}
	I2C_GenerateSTOP(I2C1,ENABLE);
	return true;
}

void oled_clear(void)
{
	const uint8_t data[128]={0};
	for(uint8_t page=0;page<8;page++)
	{
		oled_write_cmd(0xB0+page);			//设置页地址
		oled_write_cmd(0x00);			//设置列的低4位
		oled_write_cmd(0x10);			//设置列的高4位
		oled_write_datas(data,128);			//直接传0x00的话，因为oled_write_datas第一个参数为指针，会导致访问到空指针null，直接HardFault
	}
}
/*设置光标到指定要写的位置*/
static void oled_set_cursor(uint16_t page,uint16_t col)
{
	oled_write_cmd(0xB0 | page);
	oled_write_cmd(0x00 | (col & 0x0F));		//地位数据
	oled_write_cmd(0x10 | (col>>4));				//高位
}
/*字体为8*16（宽8，高16），所以会占用两页的显示，所以要分页写入
上一页写字体的上半部分，下一页写下半部分。
*/
bool oled_show_char(uint16_t page,uint16_t col,char ch)
{
	oled_set_cursor(page,col);			//上一页						
	if(!oled_write_datas(&OLED_F8x16[ch-' '][0],8))			//上半部分
	{
		//打印信息
		return false;
	}
	
	oled_set_cursor(page+1,col);		//下一页
	if(!oled_write_datas(&OLED_F8x16[ch-' '][8],8))			//下半部分
	{
		//打印信息
		return false;
	}
	return true;
}

bool oled_show_string_batch(uint16_t page,uint16_t col,const char *string)
{
	uint16_t count=0U;
	uint16_t max_count;

	/* 8x16 字符会同时占用当前页和下一页，因此最后一页不能作为起始页。 */
	if(string==NULL || page>=(OLED_PAGE_COUNT-1U) || col>=OLED_WIDTH)
		return false;

	max_count=(OLED_WIDTH-col)/OLED_CHAR_WIDTH;
	while(string[count]!='\0')
	{
		uint8_t ch=(uint8_t)string[count];

		/* 在通信前完成边界检查，防止部分内容已经写入后才发现越界。 */
		if(count>=max_count || ch<(uint8_t)OLED_FONT_FIRST_CHAR
			|| ch>(uint8_t)OLED_FONT_LAST_CHAR)
			return false;
		count++;
	}

	if(count==0U)
		return true;

	/*
	 * 每一页只设置一次光标、只发送一次连续数据。字符串越长，
	 * 相比逐字符重复 START/地址/STOP，节省的事务固定开销越明显。
	 */
	if(!oled_set_cursor_batch(page,col))
		return false;
	if(!oled_write_text_half(string,count,0U))
		return false;
	if(!oled_set_cursor_batch(page+1U,col))
		return false;
	if(!oled_write_text_half(string,count,8U))
		return false;

	return true;
}

void oled_show_string(uint16_t page,uint16_t col,char *string)
{
	for(uint16_t i=0;string[i]!='\0';i++)					//这里主要是在循环的结束条件怎么找,不能用sizeof求长度，因为string是
	{																							//一个指向char类型的指针，长度永远为4，
		oled_show_char(page,(col+i*8),string[i]);		//ai提供两种方法，1.用string库里面的strlen可直接获取长度
	}																						//2.根据字符串的结束标志位'\0'，该方法同样可应用于指针变量的结束判断，指向内容为null
}

void oled_show_num(uint16_t page,uint16_t col,uint32_t num)
{
	uint32_t divisor = 1;		
	while(num/divisor>=10)
	{
		divisor*=10;			//算num是几位数
	}
	while(divisor>0)
	{
		oled_show_char(page,col,'0'+num/divisor);
		col+=8;
		num%=divisor;
		divisor/=10;
	}
}

void oled_init(void)
{
	iic1_init();
	DWT_Delay_ms(100);		//上电延时
	
	  /* ---- 基本配置 ---- */
  oled_write_cmd(0xAE);        /* 关闭显示 */

  oled_write_cmd2(0xD5, 0x80); /* 设置显示时钟分频比/振荡器频率 */
  oled_write_cmd2(0xA8, 0x3F); /* 设置多路复用率 (64) */

  oled_write_cmd2(0xD3, 0x00); /* 设置显示偏移 = 0 */
  oled_write_cmd(0x40);        /* 设置显示开始行 = 0 */

  /* ---- 扫描方向 ---- */
  oled_write_cmd(0xA1);        /* 段重映射: 列127=SEG0 (左右方向) */
  oled_write_cmd(0xC8);        /* COM扫描方向: 重映射模式 (上下方向) */

  /* ---- 硬件配置 ---- */
  oled_write_cmd2(0xDA, 0x12); /* COM引脚硬件配置 (备选模式, 关闭左右反置) */
  oled_write_cmd2(0x81, 0xCF); /* 对比度控制 */
  oled_write_cmd2(0xD9, 0xF1); /* 预充电周期 */
  oled_write_cmd2(0xDB, 0x30); /* VCOMH取消选择级别 (0x30=~0.77×VCC, 参考代码值) */

  oled_write_cmd(0xA4);        /* 恢复RAM内容显示 (0xA5=忽略RAM全屏点亮) */
  oled_write_cmd(0xA6);        /* 正常显示 (非反转) */

  oled_write_cmd2(0x8D, 0x14); /* 使能电荷泵 (3.3V供电必须) */

  oled_write_cmd(0xAF);        /* 开启显示 */
	oled_clear();
}
