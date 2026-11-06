#include "esp_at.h"
#include "Delay.h"
#include "led.h"
#include "usart.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "secrets.h"
#include "app_events.h"

#define ESP_EVT_MQTT_DISCONNECTED  "+MQTTDISCONNECTED"

#define AT_RESPONSE_MAX 1024U
#define AT_LINE_MAX 1024U
#define MQTT_EVENT_BUF_SIZE 256U
#define AT_EVT_ACK       ((uint32_t)0x00000001UL)
#define AT_EVT_ERROR     ((uint32_t)0x00000002UL)
#define AT_EVT_PROMPT    ((uint32_t)0x00000004UL)

//at命令步骤
typedef enum {
	AT_SEND,
	AT_WAIT_ACK,
}at_step_t;

//espAT消息响应类型
typedef enum{
	AT_ACK_OK,
	AT_ACK_TIME,						//时间查询
	AT_ACK_CLOUD,						//天气信息查询
	AT_ACK_WIFI_STATE,			//用于查询wifi连接状态
	AT_ACK_PROMPT,					//等待长数据输入提示符 >
	AT_ACK_MQTT_CONNECT,		//确认MQTT已经连接
	AT_ACK_OK_OR_ERR,
}at_ack_t;

//启动流程，一次性命令,具体发一行命令所需参数：命令，超时时间，响应
typedef struct{
	const char* cmd;
	uint32_t timeout_ms;
	at_ack_t ack;
}boot_command_t;

wifi_state_t g_wifi_sate=WIFI_STATE_NONE;		

static void esp_at_set_wifi_state(wifi_state_t state)
{
	if(g_wifi_sate!=state)
	{
		g_wifi_sate=state;
		app_events_set(APP_EVT_TFT_DIRTY);
	}
}

static QueueHandle_t g_cloud_queue=NULL;
static QueueHandle_t g_time_queue=NULL;
static QueueHandle_t g_event_queue=NULL;

/* The AT task owns all of the following state; the USART ISR never touches it. */
static uint32_t g_at_events=0;
static char g_at_response[AT_RESPONSE_MAX];
static uint16_t g_at_response_len=0;
static char g_at_line[AT_LINE_MAX];
static uint16_t g_at_line_len=0;
static char g_mqtt_event_buf[MQTT_EVENT_BUF_SIZE];
static uint8_t g_mqtt_event_ready=0U;

static void clear_at_response_events(void);

//项目表
//matt_token: see bsp/secrets.h (not committed)
static const boot_command_t g_flow[]={
	{"AT\r\n",    															 200, AT_ACK_OK},
	{"AT+CWQAP\r\n",                             500, AT_ACK_OK},
	{"AT+CWMODE=1\r\n",                         1000, AT_ACK_OK },
  {"AT+CWJAP=\"" SECRET_WIFI_SSID "\",\"" SECRET_WIFI_PASS "\"\r\n",  8000, AT_ACK_OK },		//连接wifi
	
	{"AT+CIPSNTPCFG=1,8,\"ntp1.aliyun.com\",\"cn.ntp.org.cn\",\"pool.ntp.org\"\r\n", 3000, AT_ACK_OK },		//配置时区
	{"AT+MQTTCLEAN=0\r\n",                        2000, AT_ACK_OK_OR_ERR},	//清理ESP未断电时残留的MQTT会话
	{"AT+MQTTUSERCFG=0,1,\"" SECRET_ONENET_DEVICE "\",\"" SECRET_ONENET_PRODUCT "\",\"\",0,0,\"\"\r\n",
																				  5000,  AT_ACK_OK},
	{"AT+MQTTLONGPASSWORD=0,120\r\n",  					5000,  AT_ACK_PROMPT},
	{SECRET_ONENET_TOKEN,
																				8000,  AT_ACK_OK},
	{"AT+MQTTCONN=0,\"mqtts.heclouds.com\",1883,1\r\n",  
																			 20000,  AT_ACK_MQTT_CONNECT},
	{"AT+MQTTSUB=0,\"$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/set\",0\r\n", 5000, AT_ACK_OK},	//若已订阅过该 topic，则返回：ALREADY SUBSCRIBE
	{NULL    ,      0,         AT_ACK_OK},	//结束标志，ack字段不会被使用
};
//周期命令类型：固定命令直接发送，MQTT上报命令需要先拼接最新传感器数据
typedef enum{
	PERIODIC_FIXED,						//配置命令
	PERIODIC_MQTT_REPORT,			//上报命令，等数据更新
}periodic_type_t;

/* 周期任务表下标。恢复逻辑需要区分 Wi-Fi 查询和 MQTT 上报结果。 */
#define PERIODIC_WIFI_STATE_INDEX   0U
#define PERIODIC_MQTT_REPORT_INDEX  1U

/* 启动表中 MQTT 配置段的下标，完整兜底恢复时直接复用原命令和超时时间。 */
#define BOOT_STEP_MQTT_CLEAN        5U
#define BOOT_STEP_MQTT_SUBSCRIBE   10U

#define MQTT_AUTO_RECONNECT_GRACE_MS 10000U				//等待mqtt自动重连（10s）
#define MQTT_QUERY_RETRY_MS           5000U
#define MQTT_REBUILD_RETRY_MIN_MS     5000U
#define MQTT_REBUILD_RETRY_MID_MS    10000U
#define MQTT_REBUILD_RETRY_MAX_MS    30000U
#define MQTT_QUERY_MAX_FAILURES          2U

#define WIFI_AUTO_RECONNECT_GRACE_MS 20000U
#define WIFI_PARSE_STATE_DELAY			 2000U

typedef enum{
	MQTT_REC_IDLE,             // MQTT可用，没有恢复任务
	MQTT_REC_QUERY_DELAY,      // 等待查询或自动重连窗口，不占用AT调度器
	MQTT_REC_QUERY_ACK,        // 等待AT+MQTTCONN?结果
	MQTT_REC_SUBSCRIBE_ACK,    // 等待补订阅结果
	MQTT_REC_REBUILD_DELAY,    // 等待发送下一条重建命令或退避时间
	MQTT_REC_REBUILD_ACK,      // 等待重建命令结果
}mqtt_recovery_state_t;
//周期性查询命令
typedef struct{
	const char* cmd;			  //命令
	uint32_t timeout_ms;		//响应超时保护
	uint32_t interval_ms;		//命令查询周期
	at_ack_t ack;						//期望响应
	uint32_t last_run;			//上次运行时间
	uint8_t  need_wifi;			//是否需要联网
	periodic_type_t type;		//固定命令或动态MQTT上报
}periodic_command_t;

#define MQTT_REPORT_COMMAND_SIZE 256U

static char g_mqtt_report_cmd[MQTT_REPORT_COMMAND_SIZE];
static int16_t g_mqtt_temperature=0;
static uint16_t g_mqtt_humidity=0;
static uint8_t g_mqtt_sensor_valid=0;
uint16_t g_matt_set_ota_led_state;
static uint8_t g_mqtt_disc_evt=0U;
static uint32_t g_wifi_evt_at=0U;      /* 最近一条 WiFi 异步事件到达的时刻 */
/*
 * DHT11任务只更新最新数据，不直接发送串口，避免和时间、天气命令争用USART2。
 */
void esp_at_mqtt_update_sensor(uint8_t valid,int16_t temperature,uint16_t humidity)
{
	if(!valid || temperature<-40 || temperature>80 || humidity>100U)
	{
		g_mqtt_sensor_valid=0U;
		return;
	}
	g_mqtt_temperature=temperature;
	g_mqtt_humidity=humidity;
	g_mqtt_sensor_valid=1U;
}

/* 将最新温湿度拼成OneNET OneJSON属性上报命令。 */
static bool esp_at_build_mqtt_report(void)
{
	static uint32_t g_mqtt_message_id=1U;
	int length;
	uint32_t message_id;
	if(!g_mqtt_sensor_valid)return false;

	message_id=g_mqtt_message_id++;
	if(g_mqtt_message_id==0U)g_mqtt_message_id=1U;
	length=snprintf(g_mqtt_report_cmd,sizeof(g_mqtt_report_cmd),
		"AT+MQTTPUB=0,\"$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/post\","
		"\"{\\\"id\\\":\\\"%lu\\\"\\,\\\"version\\\":\\\"1.0\\\"\\,"
		"\\\"params\\\":{\\\"temperature\\\":{\\\"value\\\":%d.0}\\,"
		"\\\"humidi\\\":{\\\"value\\\":%u.0}}}\",0,0\r\n",
		(unsigned long)message_id,(int)g_mqtt_temperature,(unsigned int)g_mqtt_humidity);
	return length>0 && (uint32_t)length<sizeof(g_mqtt_report_cmd);
}

//查询状态
static periodic_command_t g_periodic_check_flow[]={
	{"AT+CWSTATE?\r\n",    					2000,   8000, AT_ACK_WIFI_STATE,  0,  0, PERIODIC_FIXED},	//查询wifi状态
	{g_mqtt_report_cmd,                         5000, 			30000,
															 AT_ACK_OK, 0, 1, PERIODIC_MQTT_REPORT},					//上报室内温湿度
	{"AT+CIPSNTPTIME?\r\n", 				5000,  20000,       AT_ACK_TIME,  0,  1, PERIODIC_FIXED},	//获取时间（年月日周）
	{"AT+HTTPCLIENT=2,1,\"https://api.seniverse.com/v3/weather/now.json?key=" SECRET_WEATHER_KEY "&location=guangzhou&language=en&unit=c\",,,2\r\n",
														     15000, 300000,      AT_ACK_CLOUD,  0,  1, PERIODIC_FIXED},	//获取天气数据
};

#define PERIOIDC_COUNT (sizeof(g_periodic_check_flow)/sizeof(g_periodic_check_flow[0]))		//周期任务数量
	
void esp_at_init(void)
{
	uint32_t i;
	usart_init(&esp_usart);
	
	g_cloud_queue=xQueueCreate(1,sizeof(esp_cloud_t));
	g_time_queue=xQueueCreate(1,sizeof(esp_time_t));
	g_event_queue=xQueueCreate(8,sizeof(esp_event_t));

	if(g_cloud_queue==NULL || g_time_queue==NULL || g_event_queue==NULL)
	{
		usart_print("queue creat err\n");
	}
	
	usart_interrupt_init(&esp_usart);
	/*
	 * 将上次运行时间回拨一个周期，使启动流程完成后的第一轮立即到期，开机联网后立刻查询一次时间跟天气信息。
	 * 不然要等5分钟，天气信息才会显示出来。
	 * 各命令仍由唯一AT状态机按表中顺序串行执行，不会同时占用USART。
	 */
	for(i=0;i<PERIOIDC_COUNT;i++)
		g_periodic_check_flow[i].last_run=xTaskGetTickCount()-g_periodic_check_flow[i].interval_ms;
}
/*，
解析时间信息，显示当前的小时，分钟
*/
static bool esp_at_parse_time(esp_time_t* time)
{
	/*
	+CIPSNTPTIME:Wed Jun 24 10:30:00 2026
  OK
	*/
	const char* p=strstr((const char*)g_at_response,"+CIPSNTPTIME:");			//用strstr定位
	if(p==NULL)
		return false;
	unsigned int day,hour,minute,second,year;
	if(sscanf(p,"+CIPSNTPTIME:%3s %3s %u %u:%u:%u %u",
	time->week,time->month,&day,&hour,&minute,&second,&year)==7)			//sscanf寻找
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
/*
解析wifi状态，有些消息跟信息，必须联网才能显示跟获取
*/
static bool esp_at_parse_wifi_state(void)
{
	/*
	+CWSTATE:<state>,<"ssid">

	OK
	*/
	const char* p=strstr((const char*)g_at_response,"+CWSTATE:");
	if(p==NULL)
	{
		return false;
	}
	p+=sizeof("+CWSTATE:")-1;
	if(*p>='0' && *p<='4')
	{
		if(xTaskGetTickCount()-g_wifi_evt_at>WIFI_PARSE_STATE_DELAY)//只有在esp回复的wifi状态两秒发送查询状态命令才可信
		esp_at_set_wifi_state((wifi_state_t)(*p - '0'));												//防止在wifi查询命令发出后到置wifi状态这段空挡时间内
		return true;																								//esp下发wifi状态，导致状态异常
	}
	return false;
}
/*
周期性任务阶段，断网重连
*/
static void esp_at_reconnect_wifi(void)
{
	clear_at_response_events();
	usart_send_string(&esp_usart,g_flow[3].cmd);
}
/*
 * 解析 AT+MQTTCONN? 返回的 LinkID 0 状态。
 * 常用状态：3=已断开，4/5=已连接但没有确认订阅，6=已连接且已有订阅。
 */
static bool esp_at_parse_mqtt_state(uint8_t* state)
{
	const char* p=strstr((const char*)g_at_response,"+MQTTCONN:0,");

	if(p==NULL || state==NULL)
		return false;
	p+=sizeof("+MQTTCONN:0,")-1;
	/* ESP-AT当前定义的MQTT状态只有0~6，直接解析可减少Flash占用。 */
	if(*p<'0' || *p>'6')
		return false;

	*state=(uint8_t)(*p-'0');
	return true;
}
/*
解析天气状态，用于显示天气图标跟天气信息
*/
static bool esp_at_parse_cloud(esp_cloud_t* cloud)
{
	const char *p=strstr((const char*)g_at_response,"+HTTPCLIENT:");
	const char *city_start;
	const char *city_end;
	const char *code_start;
	const char *temperature_start;
	unsigned int response_size=0;
	unsigned int weather_code=0;
	unsigned int temperature_value=0;
	int temperature_sign=1;
	uint8_t temperature_digits=0;
	static uint32_t id=0;
	esp_cloud_t result={0};

	if(p==NULL)
		return false;
	p+=sizeof("+HTTPCLIENT:")-1;

	/* 只读取长度字段，不依赖后面JSON的完整字段顺序。 */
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
		result.city=ESP_CITY_MAOMING;
	else if((city_end-city_start)==9 && strncmp(city_start,"Guangzhou",9)==0)
		result.city=ESP_CITY_GUANGZHOU;
	else
	{
		usart_print("[w_err]CITY_UNKNOWN\n");
		result.city=ESP_CITY_UNKNOWN;
	}
	code_start=strstr(city_end,"\"code\":\"");
	if(code_start==NULL)
	{
		usart_print("[w_err]code_start\n");
		return false;
	}
	code_start+=sizeof("\"code\":\"")-1;

	/* 天气代码最多两位，手动解析可以严格检查结束引号。 */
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
	if(temperature_digits==0U || *temperature_start!='\"' || temperature_value>99U)
	{
		usart_print("[w_err]temperature\n");
		return false;
	}

	/* 先在局部变量中完成校验，避免失败时覆盖上一次正确天气。 */
	result.size=(uint16_t)response_size;
	result.cloud_code=(uint8_t)weather_code;
	result.temperature=(int16_t)(temperature_sign*(int)temperature_value);
	result.valid=1U;
	result.update_id=id++;
	*cloud=result;
	return true;
}
/*
将天气信息的队列搬到out数据，用于屏幕显示
*/
bool esp_at_get_cloud(esp_cloud_t *out)
{
	return (xQueuePeek(g_cloud_queue,out,0)==pdPASS);
}
/*
将时间信息的队列搬到out数据，用于屏幕显示
*/
bool esp_at_get_time(esp_time_t *out)
{
	return (xQueuePeek(g_time_queue,out,0)==pdPASS);
}
/*
 * AT receive path:
 *   USART2 ISR -> byte ring -> AT task line assembler -> g_at_events / event queue
 * The ISR no longer parses protocol text or owns a response buffer.
 */
static void esp_at_response_append(const char *line)
{
	uint16_t len=(uint16_t)strlen(line);
	uint16_t room;

	if(len > (uint16_t)(AT_RESPONSE_MAX-3U))
		len=(uint16_t)(AT_RESPONSE_MAX-3U);

	room=(uint16_t)(AT_RESPONSE_MAX-g_at_response_len);
	if((uint16_t)(len+2U)>room)
	{
		g_at_response_len=0;
		room=AT_RESPONSE_MAX;
	}
	if((uint16_t)(len+2U)>room)
		len=(uint16_t)(room-2U);

	memcpy(&g_at_response[g_at_response_len],line,len);
	g_at_response_len=(uint16_t)(g_at_response_len+len);
	g_at_response[g_at_response_len++]='\r';
	g_at_response[g_at_response_len++]='\n';
	g_at_response[g_at_response_len]='\0';
}

static bool esp_at_is_async_line(const char *line)
{
	return strncmp(line,ESP_EVT_MQTT_DISCONNECTED,
	               sizeof(ESP_EVT_MQTT_DISCONNECTED)-1U)==0 ||
	       strcmp(line,"WIFI CONNECTED")==0 ||
	       strcmp(line,"WIFI GOT IP")==0 ||
	       strcmp(line,"WIFI DISCONNECT")==0;
}

volatile uint32_t g_event_drop_cnt;

/* Called from the AT task, not from an ISR. */
void esp_at_post_event(const char* line,uint16_t len)
{
	esp_event_t item;
	if(g_event_queue==NULL)return;

	if(len>=sizeof(item.line))
		len=(uint16_t)(sizeof(item.line)-1U);
	item.len=len;
	memcpy(item.line,line,len);
	item.line[len]='\0';

	if(xQueueSend(g_event_queue,&item,0)!=pdPASS)
		g_event_drop_cnt++;
}

static void esp_at_rx_handle_line(void)
{
	if(g_at_line_len==0U)
		return;

	g_at_line[g_at_line_len]='\0';

	if(strcmp(g_at_line,"OK")==0)
	{
		esp_at_response_append(g_at_line);
		g_at_events|=AT_EVT_ACK;
	}
	else if(strcmp(g_at_line,"ERROR")==0)
	{
		esp_at_response_append(g_at_line);
		g_at_events|=AT_EVT_ERROR;
	}
	else if(strncmp(g_at_line,"+MQTTSUBRECV",12U)==0)
	{
		if(!g_mqtt_event_ready && g_at_line_len<sizeof(g_mqtt_event_buf))
		{
			memcpy(g_mqtt_event_buf,g_at_line,(size_t)g_at_line_len+1U);
			g_mqtt_event_ready=1U;
		}
	}
	else if(esp_at_is_async_line(g_at_line))
	{
		esp_at_post_event(g_at_line,g_at_line_len);
	}
	else
	{
		esp_at_response_append(g_at_line);
	}

	g_at_line_len=0U;
}

static void esp_at_rx_process(void)
{
	uint8_t data;

	while(usart_rx_pop(&data))
	{
		if(data=='\r')
			continue;

		if(data=='\n')
		{
			esp_at_rx_handle_line();
			continue;
		}

		if(data=='>' && g_at_line_len==0U)
		{
			/* Prompt has no trailing newline. */
			g_at_events|=AT_EVT_PROMPT;
			continue;
		}

		if(g_at_line_len < (AT_LINE_MAX-1U))
		{
			g_at_line[g_at_line_len++]=(char)data;
		}
		else
		{
			/* Drop an oversized line instead of letting it poison the next one. */
			g_at_line_len=0U;
		}
	}
}

/*
解析pc端下发命令
+MQTTSUBRECV:0,"$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/set",50,{"id":"20","version":"1.0","params":{"OTA_LED":1}}
*/
static bool esp_at_parse_mqtt_set(char* id, uint16_t* state)
{
    // 1. 先找到 "+MQTTSUBRECV"
    const char* p = strstr((const char*)g_mqtt_event_buf, "+MQTTSUBRECV");
    if (p == NULL) return false;
    
    // 2. 找到第一个 '{'，即 JSON 体的开始
    p = strchr(p, '{');
    if (p == NULL) return false;
    
    // 3. 提取 id（从 "id":"20" 中提取 20）
    const char* id_start = strstr(p, "\"id\":\"");
    if (id_start == NULL) return false;
    id_start += 6;  // 跳过 "\"id\":\""
    
    const char* id_end = strchr(id_start, '\"');
    if (id_end == NULL) return false;
    
    // 提取 id 字符串并转数字
    int id_len = id_end - id_start;
    if (id_len >= 15) return false;
    strncpy(id, id_start, id_len);
		id[id_len]='\0';
    
    // 4. 提取 OTA_LED 状态
    const char* state_start = strstr(p, "\"OTA_LED\":");
    if (state_start == NULL) return false;
    state_start += 10;  // 跳过 "\"OTA_LED\":"
    
    // 读取数字（直到遇到逗号或右大括号）
    *state = atoi(state_start);
    
    return true;
}
/*
设备端响应pc端下发mqtt命令
设备端ack:$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/set_reply
AT+MQTTPUB=0,"$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/set_reply","{\"id\":\"17\",\"code\":200,\"msg\":\"success\"}",0,0
*/
static void esp_at_ack_mqtt_set(const char* id)
{
	static char ack_topic[128];
	static char ack_payload[64];

	sprintf(ack_topic, "$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/set_reply");
	sprintf(ack_payload, "{\\\"id\\\":\\\"%s\\\"\\,\\\"code\\\":200\\,\\\"msg\\\":\\\"success\\\"}", id);

	// 发送 AT 命令
	static char cmd[256];
	sprintf(cmd, "AT+MQTTPUB=0,\"%s\",\"%s\",0,0\r\n", ack_topic, ack_payload);
	clear_at_response_events();
	usart_send_string(&esp_usart, cmd);
}
/*
esp回应消息判断
*/
static bool esp_at_parse_at_ack(at_ack_t ack)
{
	bool result=false;

	/* Long-password prompt has no normal OK line. */
	if(ack==AT_ACK_PROMPT)
	{
		if(!(g_at_events & AT_EVT_PROMPT))return false;
		g_at_events &= ~(AT_EVT_PROMPT|AT_EVT_ACK);
		g_at_response_len=0U;
		return true;
	}
	if(ack==AT_ACK_OK_OR_ERR && (g_at_events & AT_EVT_ERROR))
	{
		g_at_events &= ~AT_EVT_ERROR;
		g_at_response_len=0U;
		return true;
	}
	if(!(g_at_events & AT_EVT_ACK))return false;
	g_at_events &= ~AT_EVT_ACK;

	switch(ack)
	{
		case AT_ACK_OK:
			result=strstr(g_at_response,"OK\r\n")!=NULL;
			break;
		case AT_ACK_OK_OR_ERR:
			result=strstr(g_at_response,"OK\r\n")!=NULL;
			break;
		case AT_ACK_TIME:
		{
			esp_time_t tmp;
			if(esp_at_parse_time(&tmp))
			{
				xQueueOverwrite(g_time_queue,&tmp);
				app_events_set(APP_EVT_TFT_DIRTY);
				result=true;
			}
			break;
		}
		case AT_ACK_CLOUD:
		{
			esp_cloud_t tmp;
			if(esp_at_parse_cloud(&tmp))
			{
				xQueueOverwrite(g_cloud_queue,&tmp);
				app_events_set(APP_EVT_TFT_DIRTY);
				result=true;
			}
			break;
		}
		case AT_ACK_WIFI_STATE:
			result=esp_at_parse_wifi_state();
			break;
		case AT_ACK_MQTT_CONNECT:
			result=strstr(g_at_response,"+MQTTCONNECTED:0")!=NULL &&
			       strstr(g_at_response,"OK\r\n")!=NULL;
			break;
		default:
			break;
	}
	g_at_response_len=0U;
	return result;
}

/*启动流程变量*/
static uint8_t g_step=0,boot_done=0;
static uint32_t  g_wait_start=0;
static int8_t   active_idx=-1;

static mqtt_recovery_state_t g_mqtt_recovery_state=MQTT_REC_IDLE;
static uint8_t g_mqtt_ready=0U;
static uint8_t g_mqtt_query_failures=0U;
static uint8_t g_mqtt_auto_reconnect_waited=0U;
static uint32_t g_mqtt_retry_at=0U;
static uint32_t g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MIN_MS;

/* 每次发送新命令前清掉旧命令标志，避免把迟到的响应误认为本次ACK。 */
static void mqtt_clear_command_flags(void)
{
	g_at_events &= ~AT_EVT_ACK;
	g_at_events &= ~AT_EVT_ERROR;
	g_at_events &= ~AT_EVT_PROMPT;
	g_at_response_len=0U;
}

static void mqtt_recovery_complete(void)
{
	g_mqtt_ready=1U;
	g_mqtt_recovery_state=MQTT_REC_IDLE;
	g_mqtt_query_failures=0U;
	g_mqtt_auto_reconnect_waited=0U;
	g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MIN_MS;
}

/* 只提出恢复请求，等当前命令释放串口后再查询，避免ACK归属错位。 */
static void mqtt_recovery_request(void)
{
	g_mqtt_ready=0U;
	if(g_mqtt_recovery_state!=MQTT_REC_IDLE)
		return;

	g_mqtt_query_failures=0U;
	g_mqtt_auto_reconnect_waited=0U;
	g_mqtt_retry_at=xTaskGetTickCount();
	g_mqtt_recovery_state=MQTT_REC_QUERY_DELAY;
}

static void mqtt_recovery_begin_rebuild(void)
{
	/* boot_done后g_step已空闲，可复用它遍历启动表中的MQTT配置段。 */
	g_step=BOOT_STEP_MQTT_CLEAN;
	g_mqtt_retry_at=xTaskGetTickCount();
	g_mqtt_recovery_state=MQTT_REC_REBUILD_DELAY;
}

static void mqtt_recovery_schedule_rebuild_retry(void)
{
	uint32_t delay_ms=g_mqtt_rebuild_retry_ms;

	g_mqtt_ready=0U;
	g_step=BOOT_STEP_MQTT_CLEAN;
	g_mqtt_retry_at=xTaskGetTickCount()+delay_ms;
	g_mqtt_recovery_state=MQTT_REC_REBUILD_DELAY;

	if(g_mqtt_rebuild_retry_ms<MQTT_REBUILD_RETRY_MID_MS)
		g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MID_MS;
	else
		g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MAX_MS;
}

static void mqtt_recovery_handle_query_failure(void)
{
	g_mqtt_query_failures++;
	if(g_mqtt_query_failures<MQTT_QUERY_MAX_FAILURES)
	{
		/* 查询偶发失败先重试一次，不立刻打断ESP自己的自动重连。 */
		g_mqtt_retry_at=xTaskGetTickCount()+MQTT_QUERY_RETRY_MS;
		g_mqtt_recovery_state=MQTT_REC_QUERY_DELAY;
	}
	else
	{
		mqtt_recovery_begin_rebuild();
	}
}

/*
 * 推进MQTT恢复状态机。
 * 返回true表示本轮正在发送或等待恢复命令，AT_flow_task必须立即返回；
 * 返回false表示仅在等待重试时间，普通Wi-Fi/时间/天气任务仍可调度。
 */
static bool run_mqtt_recovery(void)
{
	uint8_t mqtt_state;
	const boot_command_t* command;

	switch(g_mqtt_recovery_state)
	{
		case MQTT_REC_IDLE:
			return false;

		case MQTT_REC_QUERY_DELAY:
			/* 有符号差值判断截止时间，xTaskGetTickCount()回绕后仍然有效。 */
			if(g_wifi_sate!=WIFI_STATE_CONNECTED || (int32_t)(xTaskGetTickCount()-g_mqtt_retry_at)<0)
				return false;
			mqtt_clear_command_flags();
			usart_send_string(&esp_usart,"AT+MQTTCONN?\r\n");
			g_wait_start=xTaskGetTickCount();
			g_mqtt_recovery_state=MQTT_REC_QUERY_ACK;
			return true;

		case MQTT_REC_QUERY_ACK:
			if(g_at_events & AT_EVT_ACK)
			{
				g_at_events &= ~AT_EVT_ACK;
				if(!esp_at_parse_mqtt_state(&mqtt_state))
				{
					usart_print("[mqtt_r]parse state err\n");
					mqtt_recovery_handle_query_failure();
					return true;
				}
				g_mqtt_query_failures=0U;
				if(mqtt_state==6U)
				{
					/* ESP已自动重连且订阅仍在，不做多余的断线重建。 */
					mqtt_recovery_complete();
				}
				else if(mqtt_state==4U || mqtt_state==5U)
				{
					/* MQTT链路已恢复，但没有确认订阅，只补发订阅命令。 */
					mqtt_clear_command_flags();
					usart_send_string(&esp_usart,g_flow[BOOT_STEP_MQTT_SUBSCRIBE].cmd);
					g_wait_start=xTaskGetTickCount();
					g_mqtt_recovery_state=MQTT_REC_SUBSCRIBE_ACK;
				}
				else if(mqtt_state==3U && !g_mqtt_auto_reconnect_waited)
				{
					usart_print("[MQTT_rec]mqtt disconnect\n");
					/* 第一次看到断开态，给ESP后台自动重连10秒窗口。 */
					g_mqtt_auto_reconnect_waited=1U;
					g_mqtt_retry_at=xTaskGetTickCount()+MQTT_AUTO_RECONNECT_GRACE_MS;
					g_mqtt_recovery_state=MQTT_REC_QUERY_DELAY;
				}
				else
				{
					/* 状态0~2，或等待后仍为3，说明仅靠自动重连没有恢复。 */
					mqtt_recovery_begin_rebuild();
				}
				return true;
			}
			if(g_at_events & AT_EVT_ERROR)
			{
				usart_print("[mqtt_r]ack err\n");
				mqtt_recovery_handle_query_failure();
				g_at_events &= ~AT_EVT_ERROR;
				return true;
			}
			if((xTaskGetTickCount()-g_wait_start)>=2000U)
			{
				usart_print("[mqtt_r]ack timeout\n");
				mqtt_recovery_handle_query_failure();
				return true;
			}
			return true;

		case MQTT_REC_SUBSCRIBE_ACK:
			if(esp_at_parse_at_ack(AT_ACK_OK))
			{
				mqtt_recovery_complete();
				return true;
			}
			if(g_at_events & AT_EVT_ERROR)
			{
				usart_print("[mqtt_r]sub ack err\n");
				g_at_events &= ~AT_EVT_ERROR;
				mqtt_recovery_begin_rebuild();
				return true;
			}
			if((xTaskGetTickCount()-g_wait_start)>=g_flow[BOOT_STEP_MQTT_SUBSCRIBE].timeout_ms)
			{
				usart_print("[mqtt_r]sub ack timeout\n");
				mqtt_recovery_begin_rebuild();
				return true;
			}
			return true;

		case MQTT_REC_REBUILD_DELAY:
			if(g_wifi_sate!=WIFI_STATE_CONNECTED || (int32_t)(xTaskGetTickCount()-g_mqtt_retry_at)<0)
				return false;
			command=&g_flow[g_step];
			mqtt_clear_command_flags();
			usart_send_string(&esp_usart,command->cmd);
			g_wait_start=xTaskGetTickCount();
			g_mqtt_recovery_state=MQTT_REC_REBUILD_ACK;
			return true;

		case MQTT_REC_REBUILD_ACK:
			command=&g_flow[g_step];
			if(esp_at_parse_at_ack(command->ack))
			{
				if(g_step==BOOT_STEP_MQTT_SUBSCRIBE)
					mqtt_recovery_complete();
				else
				{
					g_step++;
					g_mqtt_retry_at=xTaskGetTickCount();
					g_mqtt_recovery_state=MQTT_REC_REBUILD_DELAY;
				}
				return true;
			}
			if(g_at_events & AT_EVT_ERROR)
			{
				usart_print("[mqtt_r]reb ack err\n");
				g_at_events &= ~AT_EVT_ERROR;
				mqtt_recovery_schedule_rebuild_retry();
				return true;
			}
			if((xTaskGetTickCount()-g_wait_start)>=command->timeout_ms)
			{
				usart_print("[mqtt_r]reb ack timeout\n");
				mqtt_recovery_schedule_rebuild_retry();
				return true;
			}
			return true;

		default:
			mqtt_recovery_schedule_rebuild_retry();
			return true;
	}
}

/*AT开机启动配置流程*/
static void run_boot_flow(void)
{
	static at_step_t g_state=AT_SEND;
	const boot_command_t *s=&g_flow[g_step];
		if(s->cmd==NULL)		//结束标志
		{
			boot_done=1;
			/* 启动流程最后一步是订阅成功，因此此时MQTT可以正常上报。 */
			mqtt_recovery_complete();
			return;
		}
		switch(g_state)
		{
			case AT_SEND:
				clear_at_response_events();
				usart_send_string(&esp_usart,g_flow[g_step].cmd);		//发命令
				g_wait_start=xTaskGetTickCount();					//开始计算时间
				g_state=AT_WAIT_ACK;										//切换状态
				static char buf[20];
				snprintf(buf,sizeof(buf),"[boot]step:%d\n",g_step);
				usart_print(buf);
			break;
			case AT_WAIT_ACK:
				if(esp_at_parse_at_ack(g_flow[g_step].ack))				//等响应
				{
					usart_print("[boot]at ack:esp ack ok\n");
					g_state=AT_SEND;
					g_step++;
				}else if((xTaskGetTickCount()-g_wait_start)>=g_flow[g_step].timeout_ms)		//超时
				{
					usart_print("[boot]at ack:esp ack timeout\n");
					g_state=AT_SEND;
				}else if(g_at_events & AT_EVT_ERROR)			//esp回error
				{
					g_at_events &= ~AT_EVT_ERROR;
					usart_print("[boot]at ack:esp ack error\n");
					//错误处理
					g_state=AT_SEND;
				}
			break;			//没超时没ok，啥都不做
		}
}
/*
 * 周期性任务流程,串口空闲才能跑，异步执行，资源互斥
 */
static void run_active_periodic(void)
{
	periodic_command_t *p=&g_periodic_check_flow[active_idx];
	int8_t finished_idx=active_idx;

	if(esp_at_parse_at_ack(p->ack))				//有响应
	{
		p->last_run=xTaskGetTickCount();			//重置周期时间
		active_idx=-1;			//串口空闲
		usart_print("ok\n");
		if(finished_idx==(int8_t)PERIODIC_WIFI_STATE_INDEX)
		{
			if(g_wifi_sate!=WIFI_STATE_CONNECTED)
				mqtt_recovery_request();
			else if(!g_mqtt_ready)
				mqtt_recovery_request();
		}
	}
	else if(g_at_events & AT_EVT_ERROR)			//有错误响应
	{
		g_at_events &= ~AT_EVT_ERROR;
		/* MQTT失败时不重置上报周期，恢复成功后可以立即补报最新数据。 */
		if(finished_idx==(int8_t)PERIODIC_MQTT_REPORT_INDEX)
			mqtt_recovery_request();
		else
			p->last_run=xTaskGetTickCount();
			active_idx=-1;			//串口空闲
	}else if(xTaskGetTickCount()-g_wait_start>=p->timeout_ms)
	{
		usart_print("timeout\n");
		if(finished_idx==(int8_t)PERIODIC_MQTT_REPORT_INDEX)
			mqtt_recovery_request();
		else
			p->last_run=xTaskGetTickCount();
		active_idx=-1;			//串口空闲
	}
}

/*
 * 设备端响应，mqtt下发任务，消费g_mqtt_event_buf内容
 */
static char id_str[16]={0};
static bool parse_mqtt_set_state_flag=0;		//1解析成功

static bool run_pc_push_mqtt(void)
{
	/* MQTT订阅,没有任务占用串口，处理pc下发命令 */
	if(g_mqtt_event_ready)
	{
		
		if(esp_at_parse_mqtt_set(id_str,&g_matt_set_ota_led_state))	//下发命令解析成功，设备端可以响应了
		{
			g_mqtt_event_ready=0;
			return true;
		}
		usart_print("[pc_mqtt]parse_mqtt_set:pc set err\n");
		g_mqtt_event_ready=0;
	}
	return false;
}
/*
 * 处理例外的任务，wifi断线，mqtt断线，mqtt下发
 */
static bool run_exception_condition(void)
{
	static uint8_t g_wifi_reconnect_waiting=0;
	static uint32_t g_wifi_reconnect_start=0;
	
	static uint8_t  g_wifi_down_started=0U;      /* 有没有开始算断线时间 */
	static uint32_t g_wifi_down_since=0U;        /* 第一次看到断开的时刻 */
	
	if(g_wifi_reconnect_waiting)		//重连wifi命令已发，占用串口
	{
		if(g_at_events & AT_EVT_ACK)				//ok
		{
			g_at_events &= ~AT_EVT_ACK;
			esp_at_set_wifi_state(WIFI_STATE_CONNECTED);				//这里直接操作了g_wifi_state，本来g_wifi_state只由esp_at_parse_at_ack置位的
			g_wifi_reconnect_waiting=0;
		}else if(g_at_events & AT_EVT_ERROR)
		{
			g_at_events &= ~AT_EVT_ERROR;
			g_wifi_reconnect_waiting=0;
		}else if(xTaskGetTickCount()-g_wifi_reconnect_start>=3000)		//连接wifi给三秒超时时间
		{
			g_wifi_reconnect_waiting=0;
		}
		return true;				//等ack期间不发命令
	}
	
	if(g_wifi_sate!=WIFI_STATE_CONNECTED && g_wifi_sate!=WIFI_STATE_CONNECTING)		//wifi状态非连接&&也不在重连状态
	{
		if(!g_wifi_down_started)
    {
        g_wifi_down_started=1U;
        g_wifi_down_since=xTaskGetTickCount();       /* 第一次看到断开，起算 */
				usart_print("[wifi]down timer start\n");     /* 只加这一行 */
    }

    if((xTaskGetTickCount()-g_wifi_down_since)<WIFI_AUTO_RECONNECT_GRACE_MS)
        return true;                                  /* 宽限期内 —— 先让 ESP 自己重连 */

    /* 宽限期用完还是断的，才轮到我们动手 */
    g_wifi_down_started=0U;
		usart_print("[periodic]wifi_checking:wifi disconnect\n");
		esp_at_reconnect_wifi();			//尝试重连
		g_wifi_reconnect_waiting=1;
		g_wifi_reconnect_start=xTaskGetTickCount();
		return true;
	}
	
	 g_wifi_down_started=0U;      /* 连上了（或正在连接），把计时清掉 */
	
	static uint8_t g_mqtt_reply_waiting=0;		//设备端ack状态，是否需要等ok
	static uint32_t g_mqtt_reply_start=0;			//开始时间，用于超时判断
	
	if(g_mqtt_reply_waiting)			//设备端ack了，需要等esp响应ok
	{
		if(g_at_events & AT_EVT_ACK)				//esp回ok了
		{
			g_at_events &= ~AT_EVT_ACK;
			g_mqtt_reply_waiting=0;
		}else if(g_at_events & AT_EVT_ERROR)
		{
			g_at_events &= ~AT_EVT_ERROR;
			g_mqtt_reply_waiting=0;
			mqtt_recovery_request();
		}else if(xTaskGetTickCount()-g_mqtt_reply_start>=1500)		//超时了
		{
			g_mqtt_reply_waiting=0;
			mqtt_recovery_request();
		}
		return true;				//等ack期间不发命令
	}

	/* 恢复命令有串口所有权时立即返回；仅等待退避时间时不阻塞普通任务。 */
	if(run_mqtt_recovery())return true;
	
	/* MQTT订阅,没有任务占用串口，处理pc下发命令 */
	if(parse_mqtt_set_state_flag)
	{
		parse_mqtt_set_state_flag=0;
		esp_at_ack_mqtt_set(id_str);
		g_mqtt_reply_waiting=1;
		g_mqtt_reply_start=xTaskGetTickCount();
		return true;
	}
	return false;
}

/* 发送新命令前清除上一轮响应事件，避免迟到 ACK 被误判为本轮响应。 */
static void clear_at_response_events(void)
{
	g_at_events &= ~AT_EVT_ACK;
	g_at_events &= ~AT_EVT_ERROR;
	g_at_events &= ~AT_EVT_PROMPT;
	g_at_response_len=0U;
}

/*
 * 命令流执行的任务
 */
void AT_flow_task(void)
{
	static uint32_t last_drop_cnt=0;

	esp_at_rx_process();

	if(g_event_drop_cnt!=last_drop_cnt)
	{
		last_drop_cnt=g_event_drop_cnt;
		static char buf[20];
		sprintf(buf,"d_cnt:%u\n",last_drop_cnt);
		usart_print(buf);
	}
	
	esp_event_t ev;
  while(xQueueReceive(g_event_queue,&ev,0)==pdPASS)
  {
      usart_print("[ev]");
      usart_print(ev.line);
			
			if(strncmp(ev.line,ESP_EVT_MQTT_DISCONNECTED,
                 sizeof(ESP_EVT_MQTT_DISCONNECTED)-1U)==0)		//esp异步上报mqtt失联
      {
          g_mqtt_disc_evt=1U;          /* 只置位 */
      }
			if(strncmp(ev.line,"WIFI CONNECTED",sizeof("WIFI CONNECTED")-1U)==0)
			{
				esp_at_set_wifi_state(WIFI_STATE_CONNECTING);      /* 关联上了，还没 IP */
				g_wifi_evt_at=xTaskGetTickCount();
			}else if(strncmp(ev.line,"WIFI GOT IP",sizeof("WIFI GOT IP")-1U)==0)
      {
				esp_at_set_wifi_state(WIFI_STATE_CONNECTED);
				g_wifi_evt_at=xTaskGetTickCount();
			}else if(strncmp(ev.line,"WIFI DISCONNECT",sizeof("WIFI DISCONNECT")-1U)==0)
			{
				esp_at_set_wifi_state(WIFI_STATE_DISCONNECT);
				g_wifi_evt_at=xTaskGetTickCount();
			}
  }
	if(!boot_done){run_boot_flow();return;}
	
	if(!parse_mqtt_set_state_flag&&run_pc_push_mqtt())		//锁存parse_mqtt_set_state_flag，只可以从0变1
	{
		parse_mqtt_set_state_flag=true;
	}
	
	if(active_idx>=0){run_active_periodic();return;}		//有任务在跑
	
	if(g_mqtt_disc_evt)
	{
		g_mqtt_disc_evt=0u;
		mqtt_recovery_request();			//申请重连mqtt
	}
	
	if(run_exception_condition())return;			//处理例外的任务
	
	for(uint32_t i=0;i<PERIOIDC_COUNT;i++)		//串口空闲，按顺序挑一个“到期且就绪的”
	{
		periodic_command_t *p=&g_periodic_check_flow[i];
		if(p->need_wifi && g_wifi_sate!=WIFI_STATE_CONNECTED)continue;		//没就绪
		if((xTaskGetTickCount()-p->last_run) < p->interval_ms)continue;			//没到期
		if(p->type==PERIODIC_MQTT_REPORT)
		{
			if(!g_mqtt_ready)continue;					//恢复完成前暂停上报，避免连续ERROR
			if(!esp_at_build_mqtt_report())continue;	//没有有效DHT11数据时跳过
		}
		clear_at_response_events();
		usart_send_string(&esp_usart,p->cmd);			
		g_wait_start=xTaskGetTickCount();			//发完命令开始等待的时间，用于计算命令响应超时，而不是多久发一次命令
		active_idx=i;
		static char buf[30];
		snprintf(buf,sizeof(buf),"[periodic]active_idx:%d\n",active_idx);
		usart_print(buf);
		return;
	}
}

