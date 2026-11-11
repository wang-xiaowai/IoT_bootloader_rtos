#include "mloop.h"
#include "board.h"
#include "key.h"
#include "led.h"
#include "Delay.h"
#include "dht11.h"
#include "oled.h"
#include "st7789.h"
#include "usart.h"
#include "log_service.h"
#include "esp_at.h"
#include "cloud_data_service.h"
#include "font_8x16.h"
#include "font_16x32.h"
#include "font_cn_16x16.h"
#include "image.h"
#include "weather_icons.h"
#include "debug_action.h"
#include "app_events.h"
#include "sensor_service.h"
#include "system_state.h"

#define DASH_TOP_BG       0x08A3U
#define DASH_INDOOR_BG    0x612CU
#define DASH_WEATHER_BG   0x04DFU
#define DASH_TEXT_PRIMARY WHITE
#define DASH_TEXT_ACCENT  0x3DFFU

/* MQTT 状态放在 WiFi 图标右侧、顶部天气左侧的空闲区域。 */
#define MQTT_STATUS_X          72U
#define MQTT_STATUS_Y          16U
#define MQTT_STATUS_ON_COLOR   0x07E0U
#define MQTT_STATUS_OFF_COLOR  RED

typedef struct{
	const cn_char_t *chars;
	uint8_t length;
}cn_text_t;

static const cn_char_t g_text_indoor[]={CN_SHI,CN_NEI,CN_HUAN,CN_JING};
static const cn_char_t g_text_week_mon[]={CN_XING,CN_QI,CN_YI};
static const cn_char_t g_text_week_tue[]={CN_XING,CN_QI,CN_ER};
static const cn_char_t g_text_week_wed[]={CN_XING,CN_QI,CN_SAN};
static const cn_char_t g_text_week_thu[]={CN_XING,CN_QI,CN_SI};
static const cn_char_t g_text_week_fri[]={CN_XING,CN_QI,CN_WU};
static const cn_char_t g_text_week_sat[]={CN_XING,CN_QI,CN_LIU};
static const cn_char_t g_text_week_sun[]={CN_XING,CN_QI,CN_RI};

static const cn_char_t g_weather_sunny[]={CN_QING};
static const cn_char_t g_weather_cloudy[]={CN_DUO,CN_YUN};
static const cn_char_t g_weather_overcast[]={CN_YIN};
static const cn_char_t g_weather_rain[]={CN_YU};
static const cn_char_t g_weather_thunder_rain[]={CN_LEI,CN_YU};
static const cn_char_t g_weather_unknown[]={CN_WEI,CN_ZHI};

#define CN_TEXT(value) {value,(uint8_t)(sizeof(value)/sizeof(value[0]))}
#define CN_TEXT_SET(target,value) do{\
	(target).chars=(value);\
	(target).length=(uint8_t)(sizeof(value)/sizeof(value[0]));\
}while(0)

static const cn_text_t g_cn_indoor=CN_TEXT(g_text_indoor);
static const cn_text_t g_cn_week_mon=CN_TEXT(g_text_week_mon);
static const cn_text_t g_cn_week_tue=CN_TEXT(g_text_week_tue);
static const cn_text_t g_cn_week_wed=CN_TEXT(g_text_week_wed);
static const cn_text_t g_cn_week_thu=CN_TEXT(g_text_week_thu);
static const cn_text_t g_cn_week_fri=CN_TEXT(g_text_week_fri);
static const cn_text_t g_cn_week_sat=CN_TEXT(g_text_week_sat);
static const cn_text_t g_cn_week_sun=CN_TEXT(g_text_week_sun);

static void dashboard_show_cn(uint16_t x,uint16_t y,const cn_text_t *text,
									uint8_t max_per_line,uint16_t color,uint16_t bg_color)
{
	uint8_t i;
	for(i=0;i<text->length;i++)
	{
		uint16_t draw_x=x+(uint16_t)(i%max_per_line)*CN_FONT_WIDTH;
		uint16_t draw_y=y+(uint16_t)(i/max_per_line)*(CN_FONT_HEIGHT+2U);
		st7789_show_bitmap_16x16(draw_x,draw_y,g_cn_font_16x16[text->chars[i]],color,bg_color);
	}
}

static void dashboard_show_cn_centered(uint16_t panel_x,uint16_t panel_width,uint16_t y,
											 const cn_text_t *text,uint8_t max_per_line,
											 uint16_t color,uint16_t bg_color)
{
	uint8_t offset=0;
	uint8_t row=0;
	while(offset<text->length)
	{
		uint8_t count=text->length-offset;
		cn_text_t line;
		uint16_t x;
		if(count>max_per_line)count=max_per_line;
		line.chars=&text->chars[offset];
		line.length=count;
		x=panel_x+(panel_width-(uint16_t)count*CN_FONT_WIDTH)/2U;
		dashboard_show_cn(x,y+(uint16_t)row*(CN_FONT_HEIGHT+2U),&line,max_per_line,color,bg_color);
		offset+=count;
		row++;
	}
}

static uint8_t dashboard_month_number(const char *month)
{
	static const char * const months[]={"Jan","Feb","Mar","Apr","May","Jun",
																 "Jul","Aug","Sep","Oct","Nov","Dec"};
	uint8_t i;
	for(i=0;i<12U;i++)
	{
		if(strncmp(month,months[i],3)==0)
			return i+1U;
	}
	return 0U;
}

static const cn_text_t *dashboard_week_text(const char *week)
{
	if(strncmp(week,"Mon",3)==0)return &g_cn_week_mon;
	if(strncmp(week,"Tue",3)==0)return &g_cn_week_tue;
	if(strncmp(week,"Wed",3)==0)return &g_cn_week_wed;
	if(strncmp(week,"Thu",3)==0)return &g_cn_week_thu;
	if(strncmp(week,"Fri",3)==0)return &g_cn_week_fri;
	if(strncmp(week,"Sat",3)==0)return &g_cn_week_sat;
	if(strncmp(week,"Sun",3)==0)return &g_cn_week_sun;
	return NULL;
}

static cn_text_t dashboard_weather_text(uint8_t code)
{
	cn_text_t text=CN_TEXT(g_weather_unknown);
	switch(code)
	{
		case 0:case 1:case 2:case 3: CN_TEXT_SET(text,g_weather_sunny);break;
		case 4:case 5:case 6:case 7:case 8: CN_TEXT_SET(text,g_weather_cloudy);break;
		case 9: CN_TEXT_SET(text,g_weather_overcast);break;
		case 10:case 13:case 14:case 15:case 16:case 17:case 18:case 19:case 20:
			CN_TEXT_SET(text,g_weather_rain);break;
		case 11:case 12: CN_TEXT_SET(text,g_weather_thunder_rain);break;
		default: break;
	}
	return text;
}

typedef enum{
	WEATHER_VISUAL_UNKNOWN=0,
	WEATHER_VISUAL_SUNNY,
	WEATHER_VISUAL_CLOUDY,
	WEATHER_VISUAL_OVERCAST,
	WEATHER_VISUAL_RAIN,
	WEATHER_VISUAL_THUNDER,
}weather_visual_t;

static weather_visual_t dashboard_weather_visual(uint8_t code)
{
	if(code<=3U)return WEATHER_VISUAL_SUNNY;
	if(code<=8U)return WEATHER_VISUAL_CLOUDY;
	if(code==9U)return WEATHER_VISUAL_OVERCAST;
	if(code==11U || code==12U)return WEATHER_VISUAL_THUNDER;
	if(code==10U || (code>=13U && code<=20U))return WEATHER_VISUAL_RAIN;
	return WEATHER_VISUAL_UNKNOWN;
}

static void dashboard_show_city(cloud_city_t city)
{
	cn_char_t city_name[2]={CN_WEI,CN_ZHI};
	cn_text_t province;
	cn_text_t name={city_name,2U};
	static const cn_char_t province_chars[]={CN_GUANG,CN_DONG};
	province.chars=province_chars;
	province.length=2U;

	if(city==CLOUD_CITY_MAOMING)
	{
		city_name[0]=CN_MAO;
		city_name[1]=CN_MING;
	}else if(city==CLOUD_CITY_GUANGZHOU)
	{
		city_name[0]=CN_GUANG;
		city_name[1]=CN_ZHOU;
	}

	dashboard_show_cn(142U,190U,&province,2U,WHITE,DASH_WEATHER_BG);
	dashboard_show_cn(182U,190U,&name,2U,WHITE,DASH_WEATHER_BG);
}

static void dashboard_draw_degree(uint16_t x,uint16_t y,uint16_t color,uint16_t bg_color)
{
	st7789_set_color(x,y,x+7U,y+9U,bg_color);
	st7789_set_color(x+2U,y+1U,x+5U,y+2U,color);
	st7789_set_color(x+1U,y+3U,x+2U,y+6U,color);
	st7789_set_color(x+5U,y+3U,x+6U,y+6U,color);
	st7789_set_color(x+2U,y+7U,x+5U,y+8U,color);
}

static void dashboard_show_top_weather(const cn_text_t *weather)
{
	uint16_t x=228U-(uint16_t)weather->length*CN_FONT_WIDTH;
	st7789_set_color(196U,14U,227U,29U,DASH_TOP_BG);
	dashboard_show_cn(x,14U,weather,2U,WHITE,DASH_TOP_BG);
}

static void dashboard_show_outdoor_temperature(uint8_t valid,int16_t temperature)
{
	char value[5];
	uint8_t digits;
	uint16_t x;
	uint16_t total_width;

	st7789_set_color(168U,214U,231U,245U,DASH_WEATHER_BG);
	if(valid)
		snprintf(value,sizeof(value),"%d",(int)temperature);
	else
		snprintf(value,sizeof(value),"--");
	digits=(uint8_t)strlen(value);
	total_width=(uint16_t)digits*16U+16U;
	x=168U+(64U-total_width)/2U;
	st7789_show_string(x,214U,value,WHITE,DASH_WEATHER_BG,&font_16x32);
	dashboard_draw_degree(x+(uint16_t)digits*16U,216U,WHITE,DASH_WEATHER_BG);
	st7789_show_char(x+(uint16_t)digits*16U+8U,230U,'C',WHITE,DASH_WEATHER_BG,&font_8x16);
}

static void dashboard_draw_weather_icon(uint8_t code)
{
	weather_visual_t visual=dashboard_weather_visual(code);
	st7789_set_color(180U,257U,227U,304U,DASH_WEATHER_BG);
	switch(visual)
	{
		case WEATHER_VISUAL_SUNNY:
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_SUN_COLOR,weather_sun_mask);
			break;
		case WEATHER_VISUAL_CLOUDY:
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_SUN_COLOR,weather_partly_sun_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_SHADOW_COLOR,weather_cloud_shadow_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_COLOR,weather_cloud_mask);
			break;
		case WEATHER_VISUAL_OVERCAST:
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_SHADOW_COLOR,weather_cloud_shadow_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_COLOR,weather_cloud_mask);
			break;
		case WEATHER_VISUAL_RAIN:
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_SHADOW_COLOR,weather_cloud_shadow_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_COLOR,weather_cloud_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_RAIN_COLOR,weather_rain_mask);
			break;
		case WEATHER_VISUAL_THUNDER:
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_SHADOW_COLOR,weather_cloud_shadow_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_CLOUD_COLOR,weather_cloud_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_RAIN_COLOR,weather_rain_mask);
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WEATHER_LIGHTNING_COLOR,weather_lightning_mask);
			break;
		default:
			st7789_draw_image(180U,257U,WEATHER_ICON_WIDTH,WEATHER_ICON_HEIGHT,
										WHITE,weather_unknown_mask);
			break;
	}
}

static void dashboard_draw_weather_static(void)
{
	st7789_draw_image(132U,247U,DASH_THERMOMETER_WIDTH,DASH_THERMOMETER_HEIGHT,
								WHITE,dashboard_thermometer_outline_mask);
	st7789_draw_image(132U,247U,DASH_THERMOMETER_WIDTH,DASH_THERMOMETER_HEIGHT,
								WEATHER_THERMOMETER_COLOR,dashboard_thermometer_fill_mask);
	dashboard_show_outdoor_temperature(0U,0);
	dashboard_draw_weather_icon(0xFFU);
}

void led_task(void)
{
	static uint16_t ota_led_last_state=0;
	uint16_t ota_led_state=system_state_get_ota_led();
	if(ota_led_state != ota_led_last_state)
	{
		if(ota_led_state)
		{
			led_on(&led_net);
			usart_print("OTA_LED_on\n");
		}else
		{
			led_off(&led_net);
			usart_print("OTA_LED_0ff\n");
		}
		ota_led_last_state=ota_led_state;
	}
	static uint8_t last_wifi_connected=0xFFU;		//记录上一次wifi连接状态			这样子不用每次都点灯，只有变化才会点一次
	uint8_t wifi_connected=(system_state_get_wifi() == WIFI_STATE_CONNECTED) ? 1:0;
	if(wifi_connected != last_wifi_connected)
	{
		if(wifi_connected)		//只有连接wifi，用户灯才灭
		{
			led_off(&led_sys);
		}else
		{
			led_on(&led_sys);
		}
		last_wifi_connected=wifi_connected;
	}
}		

static void key_task(void)
{
	key_t *key_user=board_key_user();
	key_t *key_ota=board_key_ota();

	if(key_press(key_user))
	{
		/* 只锁存一个“用户键按下”事件，不把 UI 状态写回按键对象。 */
		app_events_set(APP_EVT_KEY_USER_PRESS|APP_EVT_OLED_DIRTY);
	}

	if(key_press(key_ota))
	{
		/*
		 * OTA 键目前只是运行时诊断触发器，不是 OLED 数据。
		 * key_task 只负责把按下动作路由到应用层，具体打印实现不再塞在这里。
		 */
		debug_action_dump_runtime();
	}
}

static void dht11_task(void)
{
	sensor_sample_t sample={ 0 };

	sample.valid=dht11_read_frame(&sample.temperature,&sample.humidity);
	sample.sample_tick = xTaskGetTickCount();

	(void)sensor_publish(&sample);
	app_events_set(APP_EVT_OLED_DIRTY|APP_EVT_TFT_DIRTY);
}

static void oled_task(void)
{
	static int last_temp_value=0;
	static unsigned int last_humi_value=0U;
	static uint8_t last_humi_valid=0U,last_temp_valid=0U;
	static uint8_t char_flag=0;			//上电后只需刷一次显示字符
	static uint8_t clear_flag=1U;		//OLED初始化已经清屏，只有错误信息显示过后才需要清除
	static uint8_t w_err_flag=0;			//持续读取err只需刷一次显示字符
	static uint8_t last_key_user=0;
	uint8_t user=app_events_take(APP_EVT_KEY_USER_PRESS) ? 1U : 0U;

	sensor_sample_t sample = { 0 };
	BaseType_t has_sample;

	uint8_t sensor_valid;
	int temp_value = 0;
	unsigned int humi_value = 0U;

	has_sample = sensor_get_latest(&sample);

	sensor_valid = ((has_sample == pdPASS) &&(sample.valid != pdFALSE))?1U:0U;

	if(sensor_valid)
	{
			temp_value = (int)sample.temperature;
			humi_value = (sample.humidity < 0.0f)?0U:(unsigned int)sample.humidity;
	}

	/* OLED只显示整数，因此缓存最终显示值，避免小数变化却重复写相同字符。 */
	if(temp_value<-99)temp_value=-99;
	else if(temp_value>999)temp_value=999;
	if(humi_value>999U)humi_value=999U;
	/* 按键事件已在函数入口消费；若后面的 OLED 写失败，再把事件放回等待重试。 */
//	static uint32_t tick=0;
//	tick++;
//	if(tick==3)
//	{
//		/* 仅用于复现，确认总线当前空闲 */
//		while (I2C1->SR2 & I2C_SR2_BUSY)
//		{
//		}

///* 模拟错误分支在已经丢失主机身份后仍生成 STOP */
//	I2C_GenerateSTOP(I2C1, ENABLE);
//	}
	if (!sensor_valid)
	{
		if(!w_err_flag)		//没写过错误信息
		{
			/* 写入成功后才锁存状态；I2C失败时下一周期会自动重试。 */
			if(oled_show_string_batch(4U,0U,"DHT11 read err!!"))
				w_err_flag=1U;
		}
		clear_flag=0U;
	}
	else
	{
		if(!char_flag)
		{
			/* 两个标题都成功后才标记完成，避免只显示其中一行。 */
			if(oled_show_string_batch(0U,0U,"Temp:")
				&& oled_show_string_batch(2U,0U,"Humi:"))
				char_flag=1U;
		}
		if(!clear_flag)
		{
			/* 128 像素一行最多容纳 16 个 8 像素字符，不能写第 17 个空格。 */
			if(oled_show_string_batch(4U,0U,"                "))
			{
				clear_flag=1U;
				w_err_flag=0U;
			}
		}
		if(!last_temp_valid || last_temp_value!=temp_value)		//显示的温度整数变化才需重新刷新
		{
			char temp_text[4];

			/* 固定三字符宽度会用前导空格覆盖旧数字，避免 100 变 99 后残留。 */
			if(snprintf(temp_text,sizeof(temp_text),"%3d",temp_value)==3
				&& oled_show_string_batch(0U,48U,temp_text))
			{
				last_temp_value=temp_value;
				last_temp_valid=1U;
			}
		}
		if(!last_humi_valid || last_humi_value!=humi_value)		//显示的湿度整数变化才需重新刷新
		{
			char humi_text[4];

			if(snprintf(humi_text,sizeof(humi_text),"%3u",humi_value)==3
				&& oled_show_string_batch(2U,48U,humi_text))
			{
				last_humi_value=humi_value;
				last_humi_valid=1U;
			}
		}
	}
	if(last_key_user!=user)
	{
		if(oled_show_string_batch(0U,80U,user ? "Up":"  "))
			last_key_user=user;
		else if(user)
			app_events_set(APP_EVT_KEY_USER_PRESS);
	}
}

static void st7789_task(void)
{
	static cloud_time_t now={0};
	cloud_data_get_time(&now);
	static uint8_t layout_ready=0U;
	static uint8_t last_wifi_connected=0xFFU;
	static uint8_t last_mqtt_ready=0xFFU;
	static uint8_t last_time_valid=0xFFU;
	static uint8_t last_sensor_valid = 0xFFU;
	static uint16_t last_hour=0xFFFFU,last_minute=0xFFFFU;
	static uint16_t last_year=0xFFFFU,last_day=0xFFFFU;
	static uint8_t last_month=0xFFU;
	static uint16_t last_temp_value=0xFFFFU,last_humi_value=0xFFFFU;
	static uint32_t last_weather_update=0xFFFFFFFFU;
	static char last_clock_text[6]={0};  		/* 保存上次实际画到彩屏的“HH:MM” */
	uint8_t wifi_connected=(system_state_get_wifi()==WIFI_STATE_CONNECTED) ? 1U:0U;
	uint8_t mqtt_ready=system_state_get_mqtt_ready() ? 1U:0U;
	uint8_t month=dashboard_month_number(now.month);
	uint8_t time_valid=(now.year!=0U && month!=0U) ? 1U:0U;
	char text[16];
	cloud_weather_t cloud;

	sensor_sample_t sample = { 0 };
	BaseType_t has_sample;

	uint8_t sensor_valid;
	uint16_t temp_value = 0U;
	uint16_t humi_value = 0U;

	has_sample = sensor_get_latest(&sample);

	sensor_valid = ((has_sample == pdPASS)&&(sample.valid != pdFALSE))? 1U:0U;

	if(sensor_valid)
	{
			temp_value = (sample.temperature < 0.0f)? 0U:(uint16_t)sample.temperature;
			humi_value = (sample.humidity < 0.0f)? 0U:(uint16_t)sample.humidity;
	}
	/*ui分区，时间块，温湿度块，天气信息块*/
	if(!layout_ready)
	{
		st7789_set_color(6U,6U,233U,175U,DASH_TOP_BG);
		st7789_set_color(6U,182U,116U,313U,DASH_INDOOR_BG);
		st7789_set_color(123U,182U,233U,313U,DASH_WEATHER_BG);
		dashboard_show_cn_centered(6U,111U,190U,&g_cn_indoor,4U,WHITE,DASH_INDOOR_BG);
		dashboard_draw_weather_static();
		layout_ready=1U;
	}

  /* 界面只显示小时和分钟；秒仍保存在now中。 */
	if(time_valid!=last_time_valid || now.hour!=last_hour || now.minute!=last_minute)
	{
		char clock_text[6];
		uint8_t i;

		if(time_valid)
		{
			snprintf(clock_text,sizeof(clock_text),"%02u:%02u",
							(unsigned int)now.hour,
							(unsigned int)now.minute);
		}
		else
		{
			snprintf(clock_text,sizeof(clock_text),"--:--");
		}

		/*
		 * 放大字符会同时写入前景和背景像素，因此新字符自身就能覆盖旧字符。
		 * 这里只重画发生变化的字符，不再清空完整的160×64时钟区域。
		 */
		for(i=0U;i<5U;i++)
		{
			if(clock_text[i]!=last_clock_text[i])
			{
				/* 原始字模16像素宽，放大2倍后每个字符占32像素宽。 */
				st7789_show_char_scaled(40U+(uint16_t)i*32U,58U,
									 clock_text[i],2U,WHITE,DASH_TOP_BG,&font_16x32);
			}
		}

		/* 所有变化字符绘制完成后，才更新“上一次显示内容”的缓存。 */
		for(i=0U;i<sizeof(last_clock_text);i++)
		{
			last_clock_text[i]=clock_text[i];
		}

		last_hour=now.hour;
		last_minute=now.minute;
		last_time_valid=time_valid;
	}
	/* 界面显示年月日。 */
	if(time_valid!=last_time_valid || now.year!=last_year || month!=last_month || now.day!=last_day)
	{
		const cn_text_t *week_text=dashboard_week_text(now.week);
		st7789_set_color(18U,145U,97U,160U,DASH_TOP_BG);
		st7789_set_color(174U,145U,221U,160U,DASH_TOP_BG);
		if(time_valid)
		{
			snprintf(text,sizeof(text),"%04u/%02u/%02u",(unsigned int)now.year,
						(unsigned int)month,(unsigned int)now.day);
			st7789_show_string(18U,145U,text,DASH_TEXT_ACCENT,DASH_TOP_BG,&font_8x16);
			if(week_text!=NULL)
				dashboard_show_cn(174U,145U,week_text,3U,DASH_TEXT_ACCENT,DASH_TOP_BG);
		}else
		{
			st7789_show_string(18U,145U,"----/--/--",DASH_TEXT_ACCENT,DASH_TOP_BG,&font_8x16);
		}
		last_year=now.year;
		last_month=month;
		last_day=now.day;
	}
	/* 界面显示温湿度数据 */
	if(sensor_valid!=last_sensor_valid || (sensor_valid && (temp_value!=last_temp_value || humi_value!=last_humi_value)))
	{
		uint8_t digits;
		uint16_t x;
		st7789_set_color(12U,222U,110U,253U,DASH_INDOOR_BG);
		st7789_set_color(12U,270U,110U,301U,DASH_INDOOR_BG);
		if(sensor_valid)
		{
			if(temp_value>999U)temp_value=999U;
			if(humi_value>100U)humi_value=100U;
			snprintf(text,sizeof(text),"%u",(unsigned int)temp_value);
			digits=(uint8_t)strlen(text);
			x=6U+(111U-((uint16_t)digits*16U+24U))/2U;
			st7789_show_string(x,222U,text,WHITE,DASH_INDOOR_BG,&font_16x32);
			dashboard_draw_degree(x+(uint16_t)digits*16U,224U,WHITE,DASH_INDOOR_BG);
			st7789_show_char(x+(uint16_t)digits*16U+8U,222U,'C',WHITE,DASH_INDOOR_BG,&font_16x32);

			snprintf(text,sizeof(text),"%u",(unsigned int)humi_value);
			digits=(uint8_t)strlen(text);
			x=6U+(111U-((uint16_t)digits*16U+16U))/2U;
			st7789_show_string(x,270U,text,WHITE,DASH_INDOOR_BG,&font_16x32);
			st7789_show_char(x+(uint16_t)digits*16U,270U,'%',WHITE,DASH_INDOOR_BG,&font_16x32);
		}else
		{
			st7789_show_string(29U,222U,"--",WHITE,DASH_INDOOR_BG,&font_16x32);
			dashboard_draw_degree(61U,224U,WHITE,DASH_INDOOR_BG);
			st7789_show_char(69U,222U,'C',WHITE,DASH_INDOOR_BG,&font_16x32);
			st7789_show_string(37U,270U,"--%",WHITE,DASH_INDOOR_BG,&font_16x32);
		}
		last_temp_value=temp_value;
		last_humi_value=humi_value;
		last_sensor_valid=sensor_valid;
	}
	/* 通过队列，拿到天气信息，保证原子性，界面显示天气信息。 */
	if(cloud_data_get_weather(&cloud) && cloud.update_id!=last_weather_update)
	{
		cn_text_t weather=dashboard_weather_text(cloud.cloud_code);
		st7789_set_color(129U,190U,227U,205U,DASH_WEATHER_BG);
		dashboard_show_city(cloud.city);
		dashboard_show_outdoor_temperature(1U,cloud.temperature);
		dashboard_show_top_weather(&weather);
		dashboard_draw_weather_icon(cloud.cloud_code);
		last_weather_update=cloud.update_id;
	}

	/* MQTT 状态只在本帧变化时重绘，避免每秒重复写同一块区域。 */
	if(mqtt_ready!=last_mqtt_ready)
	{
		st7789_set_color(MQTT_STATUS_X,MQTT_STATUS_Y,
		                 MQTT_STATUS_X+63U,MQTT_STATUS_Y+15U,DASH_TOP_BG);
		st7789_show_string(MQTT_STATUS_X,MQTT_STATUS_Y,
		                   mqtt_ready ? "MQTT ON":"MQTT OFF",
		                   mqtt_ready ? MQTT_STATUS_ON_COLOR:MQTT_STATUS_OFF_COLOR,
		                   DASH_TOP_BG,&font_8x16);
		last_mqtt_ready=mqtt_ready;
	}

	/* 透明图标切换前使用上方区域背景色清除，避免白色方块和残影。 */
	if(wifi_connected!=last_wifi_connected)
	{
		st7789_set_color(WIFI_ICON_X,WIFI_ICON_Y,
							 WIFI_ICON_X+WIFI_ICON_WIDTH-1U,
							 WIFI_ICON_Y+WIFI_ICON_HEIGHT-1U,
							 DASH_TOP_BG);
		if(wifi_connected)
			st7789_draw_image(WIFI_ICON_X,WIFI_ICON_Y,WIFI_ICON_WIDTH,WIFI_ICON_HEIGHT,
										WIFI_ICON_COLOR,wifi_icon_mask);
		else
			st7789_draw_image(WIFI_ICON_X,WIFI_ICON_Y,WIFI_ICON_WIDTH,WIFI_ICON_HEIGHT,
										RED,wifi_off_icon_mask);
		last_wifi_connected=wifi_connected;
	}
}

task_t g_tasks[] = {
	{.func = led_task, .interval = 500, .last_tick = 0},
	/* 1 ms调用只推进状态；每秒只有一次约4 ms的同步数据位采样。 */
	{.func = dht11_task, .interval = 2000, .last_tick = 0},
	{.func = oled_task, .interval = 1000, .last_tick = 0},
	{.func = key_task, .interval = 10, .last_tick = 0},
	{.func = st7789_task, .interval = 1000, .last_tick = 0},
	{.func = AT_flow_task, .interval = 20, .last_tick = 0},
};

void mloop_init(void)
{
	board_lowlevel_init();
	board_init();
}

/*
 * 这里原来有 main_loop()，调用 System/scheduler.c 的 scheduler_run()，
 * 是裸机版的主循环入口。RTOS 版把它去掉了：scheduler_run() 现在用
 * xTaskGetTickCount() 判断到期，不启动调度器时 tick 恒为 0，留着它也
 * 只是让人以为能当退路。任务表和周期仍以 g_tasks[] 的形式保留，由
 * User/main.c 里的包装循环按同样的 interval 驱动。
 */
