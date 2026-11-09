#include "cloud_data_service.h"
#include "queue.h"
#include <stdio.h>
#include <string.h>
#include "log_service.h"

/*
 * 时间和天气都是“只关心最新值”的数据，因此各用长度 1 的队列作为快照邮箱。
 * 发布端覆盖旧值，读取端 peek 但不取走，允许多个消费者读取同一份最新快照。
 */
static QueueHandle_t g_time_queue=NULL;
static QueueHandle_t g_weather_queue=NULL;

void cloud_data_service_init(void)
{
	g_time_queue=xQueueCreate(1,sizeof(cloud_time_t));
	g_weather_queue=xQueueCreate(1,sizeof(cloud_weather_t));
	configASSERT(g_time_queue!=NULL);
	configASSERT(g_weather_queue!=NULL);
}

BaseType_t cloud_data_publish_time(const cloud_time_t *time)
{
	if(time==NULL || g_time_queue==NULL)
		return pdFAIL;
	return xQueueOverwrite(g_time_queue,time);
}

bool cloud_data_get_time(cloud_time_t *out)
{
	if(out==NULL || g_time_queue==NULL)
		return false;
	return (xQueuePeek(g_time_queue,out,0)==pdPASS);
}

BaseType_t cloud_data_publish_weather(const cloud_weather_t *weather)
{
	if(weather==NULL || g_weather_queue==NULL)
		return pdFAIL;
	return xQueueOverwrite(g_weather_queue,weather);
}

bool cloud_data_get_weather(cloud_weather_t *out)
{
	if(out==NULL || g_weather_queue==NULL)
		return false;
	return (xQueuePeek(g_weather_queue,out,0)==pdPASS);
}

static bool cloud_data_parse_time(const char *response, cloud_time_t *time)
{
	const char *p;
	unsigned int day,hour,minute,second,year;

	if(response==NULL || time==NULL)
		return false;

	p=strstr(response,"+CIPSNTPTIME:");
	if(p==NULL)
		return false;

	if(sscanf(p,"+CIPSNTPTIME:%3s %3s %u %u:%u:%u %u",
	          time->week,time->month,&day,&hour,&minute,&second,&year)==7)
	{
		time->day=(uint16_t)day;
		time->hour=(uint16_t)hour;
		time->minute=(uint16_t)minute;
		time->second=(uint16_t)second;
		time->year=(uint16_t)year;
		return true;
	}
	return false;
}

static bool cloud_data_parse_weather(const char *response, cloud_weather_t *weather)
{
	const char *p;
	const char *city_start;
	const char *city_end;
	const char *code_start;
	const char *temperature_start;
	unsigned int response_size=0;
	unsigned int weather_code=0;
	unsigned int temperature_value=0;
	int temperature_sign=1;
	uint8_t temperature_digits=0;
	static uint32_t update_id=0;
	cloud_weather_t result={0};

	if(response==NULL || weather==NULL)
		return false;

	p=strstr(response,"+HTTPCLIENT:");
	if(p==NULL)
		return false;
	p+=sizeof("+HTTPCLIENT:")-1;

	/* 只解析必要字段，不依赖 JSON 对象内部字段顺序。 */
	if(sscanf(p,"%u,",&response_size)!=1 || response_size>0xFFFFU)
		return false;

	city_start=strstr(p,"\"name\":\"");
	if(city_start==NULL)
	{
		usart_print("[w_err]city_start\n");
		return false;
	}
	city_start+=sizeof("\"name\":\"")-1;
	city_end=strchr(city_start,'"');
	if(city_end==NULL)
	{
		usart_print("[w_err]city_end\n");
		return false;
	}
	if((city_end-city_start)==7 && strncmp(city_start,"Maoming",7)==0)
		result.city=CLOUD_CITY_MAOMING;
	else if((city_end-city_start)==9 && strncmp(city_start,"Guangzhou",9)==0)
		result.city=CLOUD_CITY_GUANGZHOU;
	else
	{
		usart_print("[w_err]CITY_UNKNOWN\n");
		result.city=CLOUD_CITY_UNKNOWN;
	}
	code_start=strstr(city_end,"\"code\":\"");
	if(code_start==NULL)
	{
		usart_print("[w_err]code_start\n");
		return false;
	}
	code_start+=sizeof("\"code\":\"")-1;

	if(*code_start<'0' || *code_start>'9')
	{
		usart_print("[w_err]code_start_scope\n");
		return false;
	}
	while(*code_start>='0' && *code_start<='9')
	{
		weather_code=weather_code*10U+(unsigned int)(*code_start-'0');
		code_start++;
	}
	if(*code_start!='"')
	{
		usart_print("[w_err]code_start2\n");
		return false;
	}
	if(weather_code>38U && weather_code!=99U)
	{
		usart_print("[w_err]weather_code\n");
		return false;
	}

	temperature_start=strstr(code_start,"\"temperature\":\"");
	if(temperature_start==NULL)
	{
		usart_print("[w_err]temperature_start\n");
		return false;
	}
	temperature_start+=sizeof("\"temperature\":\"")-1;
	if(*temperature_start=='-')
	{
		temperature_sign=-1;
		temperature_start++;
	}
	while(*temperature_start>='0' && *temperature_start<='9')
	{
		temperature_value=temperature_value*10U+(unsigned int)(*temperature_start-'0');
		if(temperature_value>99U)
		{
			usart_print("[w_err]temperature_value\n");
			return false;
		}
		temperature_start++;
		temperature_digits++;
	}
	if(temperature_digits==0U || *temperature_start!='"' || temperature_value>99U)
	{
		usart_print("[w_err]temperature\n");
		return false;
	}

	/* 全部字段校验通过后才覆盖输出，失败时保留上一份有效快照。 */
	result.size=(uint16_t)response_size;
	result.cloud_code=(uint8_t)weather_code;
	result.temperature=(int16_t)(temperature_sign*(int)temperature_value);
	result.valid=1U;
	result.update_id=update_id++;
	*weather=result;
	return true;
}

bool cloud_data_ingest_time_response(const char *response)
{
	cloud_time_t time;

	if(!cloud_data_parse_time(response,&time))
		return false;
	return (cloud_data_publish_time(&time)==pdPASS);
}

bool cloud_data_ingest_weather_response(const char *response)
{
	cloud_weather_t weather;

	if(!cloud_data_parse_weather(response,&weather))
		return false;
	return (cloud_data_publish_weather(&weather)==pdPASS);
}
