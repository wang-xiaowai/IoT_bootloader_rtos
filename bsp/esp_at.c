#include "esp_at.h"
#include "Delay.h"
#include "led.h"
#include "usart.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "secrets.h"
#include "app_events.h"
#include "board.h"
#include "log_service.h"
#include "sensor_service.h"
#include "system_state.h"
#include "cloud_data_service.h"

#define ESP_EVT_MQTT_DISCONNECTED  "+MQTTDISCONNECTED"
#define ESP_EVT_WIFI_CONNECTED     "WIFI CONNECTED"
#define ESP_EVT_WIFI_GOT_IP        "WIFI GOT IP"
#define ESP_EVT_WIFI_DISCONNECT    "WIFI DISCONNECT"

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

static void esp_at_set_wifi_state(wifi_state_t state)
{
	if(system_state_set_wifi(state))
	{
		app_events_set(APP_EVT_TFT_DIRTY);
	}
}

static void esp_at_set_mqtt_ready(bool ready)
{
	if(system_state_set_mqtt_ready(ready))
	{
		app_events_set(APP_EVT_TFT_DIRTY);
	}
}

static QueueHandle_t g_event_queue=NULL;
static usart_t *g_esp_uart=NULL;

/* 以下状态全部归 AT 任务所有，USART2 ISR 不直接访问。 */
static uint32_t g_at_events=0;
static char g_at_response[AT_RESPONSE_MAX];
static uint16_t g_at_response_len=0;

/*
 * ACK/ERROR/prompt 的唯一消费入口。
 * mask 由调用点决定，因此保留各状态机原有的判断优先级，不在这里擅自重排。
 */
static uint32_t at_take_event(uint32_t event_mask)
{
	uint32_t taken=g_at_events & event_mask;

	g_at_events &= ~event_mask;
	return taken;
}

bool at_tx_take_event(at_tx_event_t event)
{
	switch(event)
	{
		case AT_TX_EVENT_ACK:
			return (at_take_event(AT_EVT_ACK)!=0U);
		case AT_TX_EVENT_ERROR:
			return (at_take_event(AT_EVT_ERROR)!=0U);
		case AT_TX_EVENT_PROMPT:
			return (at_take_event(AT_EVT_PROMPT)!=0U);
		default:
			return false;
	}
}

const char *at_tx_response(void)
{
	return g_at_response;
}

static void at_log_event(const char *owner,const char *detail)
{
	char buf[80];
	if(detail==NULL)
		detail="";
	snprintf(buf,sizeof(buf),"[%s] %s\n",owner,detail);
	usart_print(buf);
}

static void at_log_at(const char *detail)
{
	at_log_event("AT",detail);
}

static void at_log_esp_ack(const char *detail)
{
	at_log_event("ESP ACK",detail);
}

static void at_log_esp_rx(const char *detail)
{
	at_log_event("ESP RX",detail);
}
static char g_at_line[AT_LINE_MAX];
static uint16_t g_at_line_len=0;
static char g_mqtt_event_buf[MQTT_EVENT_BUF_SIZE];
static uint8_t g_mqtt_event_ready=0U;

static void clear_at_response_events(void);

//项目表
// matt_token 见 bsp/secrets.h（该文件不提交）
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
static uint32_t g_wifi_evt_at=0U;      /* 最近一条 WiFi 异步事件到达的时刻 */

/* 将最新温湿度拼成OneNET OneJSON属性上报命令。 */
static bool esp_at_build_mqtt_report(void)
{
	static uint32_t g_mqtt_message_id=1U;
	sensor_sample_t sample;
	int length;
	uint32_t message_id;

	if(sensor_get_latest(&sample)!=pdPASS || sample.valid==pdFALSE)
		return false;
	if(sample.temperature<-40.0f || sample.temperature>80.0f ||
	   sample.humidity<0.0f || sample.humidity>100.0f)
		return false;

	message_id=g_mqtt_message_id++;
	if(g_mqtt_message_id==0U)g_mqtt_message_id=1U;
	length=snprintf(g_mqtt_report_cmd,sizeof(g_mqtt_report_cmd),
		"AT+MQTTPUB=0,\"$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/post\","
		"\"{\\\"id\\\":\\\"%lu\\\"\\,\\\"version\\\":\\\"1.0\\\"\\,"
		"\\\"params\\\":{\\\"temperature\\\":{\\\"value\\\":%d.0}\\,"
		"\\\"humidi\\\":{\\\"value\\\":%u.0}}}\",0,0\r\n",
		(unsigned long)message_id,(int)sample.temperature,(unsigned int)sample.humidity);
	if(length>0 && (uint32_t)length<sizeof(g_mqtt_report_cmd))
	{
		static char logbuf[80];
		snprintf(logbuf,sizeof(logbuf),"report id=%lu temp=%d humi=%u bytes=%d\r\n",
		         (unsigned long)message_id,(int)sample.temperature,
		         (unsigned int)sample.humidity,length);
		at_log_at(logbuf);
		return true;
	}
	return false;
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

	g_esp_uart=board_uart_esp();
	configASSERT(g_esp_uart!=NULL);

	g_event_queue=xQueueCreate(8,sizeof(esp_event_t));

	if(g_event_queue==NULL)
	{
		usart_print("queue creat err\n");
	}
	
	/*
	 * 将上次运行时间回拨一个周期，使启动流程完成后的第一轮立即到期，开机联网后立刻查询一次时间跟天气信息。
	 * 不然要等5分钟，天气信息才会显示出来。
	 * 各命令仍由唯一AT状态机按表中顺序串行执行，不会同时占用USART。
	 */
	for(i=0;i<PERIOIDC_COUNT;i++)
	{
		g_periodic_check_flow[i].last_run=xTaskGetTickCount()-g_periodic_check_flow[i].interval_ms;
	}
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
		char detail[32];
		snprintf(detail,sizeof(detail),"wifi state=%c",*p);
		at_log_esp_ack(detail);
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
	at_tx_start(g_flow[3].cmd,"reconnect wifi");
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
	{
		char detail[32];
		snprintf(detail,sizeof(detail),"mqtt state=%u",(unsigned int)*state);
		at_log_esp_ack(detail);
	}
	if(*state == 6)
	{
		usart_print("MQTT connected\r\n");
	}
	return true;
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
	       strcmp(line,ESP_EVT_WIFI_CONNECTED)==0 ||
	       strcmp(line,ESP_EVT_WIFI_GOT_IP)==0 ||
	       strcmp(line,ESP_EVT_WIFI_DISCONNECT)==0;
}

volatile uint32_t g_event_drop_cnt;

/* 只能由 AT 任务调用，不能从 ISR 调用。 */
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

static bool esp_at_rx_handle_line(void)
{
	bool event=false;

	if(g_at_line_len==0U)
		return false;

	g_at_line[g_at_line_len]='\0';

	if(strcmp(g_at_line,"OK")==0)
	{
		esp_at_response_append(g_at_line);
		g_at_events|=AT_EVT_ACK;
		event=true;
	}
	else if(strcmp(g_at_line,"ERROR")==0)
	{
		esp_at_response_append(g_at_line);
		g_at_events|=AT_EVT_ERROR;
		event=true;
	}
	else if(strncmp(g_at_line,"+MQTTSUBRECV",12U)==0)
	{
		at_log_esp_rx("mqtt downlink received");
		if(!g_mqtt_event_ready && g_at_line_len<sizeof(g_mqtt_event_buf))
		{
			memcpy(g_mqtt_event_buf,g_at_line,(size_t)g_at_line_len+1U);
			g_mqtt_event_ready=1U;
			event=true;
		}
	}
	else if(esp_at_is_async_line(g_at_line))
	{
		esp_at_post_event(g_at_line,g_at_line_len);
		event=true;
	}
	else
	{
		esp_at_response_append(g_at_line);
	}

	g_at_line_len=0U;
	return event;
}

bool esp_at_rx_process(void)
{
	uint8_t data;
	bool event=false;

	while(usart_rx_pop(&data))
	{
		if(data=='\r')
			continue;

		if(data=='\n')
		{
			event|=esp_at_rx_handle_line();
			continue;
		}

		if(data=='>' && g_at_line_len==0U)
		{
			/* prompt 没有行尾换行。 */
			g_at_events|=AT_EVT_PROMPT;
			event=true;
			continue;
		}

		if(g_at_line_len < (AT_LINE_MAX-1U))
		{
			g_at_line[g_at_line_len++]=(char)data;
		}
		else
		{
			/* 超长行直接丢弃，避免污染下一行。 */
			g_at_line_len=0U;
		}
	}

	return event;
}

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
	at_tx_start(cmd,"ack mqtt downlink");
}
/*
esp回应消息判断
*/
static bool esp_at_parse_at_ack(at_ack_t ack)
{
	bool result=false;

	/* 长密码 prompt 不会返回普通 OK 行。 */
	if(ack==AT_ACK_PROMPT)
	{
		if(!(at_take_event(AT_EVT_PROMPT)))return false;
		(void)at_take_event(AT_EVT_ACK);
		at_log_esp_ack("prompt >");
		g_at_response_len=0U;
		return true;
	}
	if(ack==AT_ACK_OK_OR_ERR && (at_take_event(AT_EVT_ERROR)))
	{
		at_log_esp_ack("error");
		g_at_response_len=0U;
		return true;
	}
	if(!(at_take_event(AT_EVT_ACK)))return false;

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
			if(cloud_data_ingest_time_response(g_at_response))
			{
				app_events_set(APP_EVT_TFT_DIRTY);
				result=true;
			}
			break;
		}
		case AT_ACK_CLOUD:
		{
			if(cloud_data_ingest_weather_response(g_at_response))
			{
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
	if(ack==AT_ACK_TIME)
		at_log_esp_ack(result?"time updated":"time parse failed");
	else if(ack==AT_ACK_CLOUD)
		at_log_esp_ack(result?"weather updated":"weather parse failed");
	else if(ack==AT_ACK_WIFI_STATE && !result)
		at_log_esp_ack("wifi state parse failed");
	else if(ack==AT_ACK_OK || ack==AT_ACK_OK_OR_ERR)
		at_log_esp_ack(result?"ok":"unexpected response");
	else if(ack==AT_ACK_MQTT_CONNECT)
		at_log_esp_ack(result?"mqtt connected":"mqtt connect failed");
	g_at_response_len=0U;
	return result;
}

/*启动流程变量*/
static uint8_t g_step=0,boot_done=0;
static uint32_t  g_wait_start=0;
static int8_t   active_idx=-1;

/*
 * 当前同一时刻只允许一笔同步 AT 命令在等待，因此所有命令共用 g_wait_start。
 * 发送前清旧响应，发送后记录本次命令起点。
 */
static const char *at_boot_step_tag(uint8_t step)
{
	switch(step)
	{
		case 0: return "ping esp";
		case 1: return "wifi reset";
		case 2: return "wifi station mode";
		case 3: return "wifi join ap";
		case 4: return "configure ntp";
		case 5: return "mqtt cleanup";
		case 6: return "mqtt user config";
		case 7: return "mqtt token prompt";
		case 8: return "mqtt send token";
		case 9: return "mqtt connect broker";
		case 10: return "mqtt subscribe property";
		default: return "at boot command";
	}
}

static const char *at_periodic_tag(uint32_t index)
{
	switch(index)
	{
		case PERIODIC_WIFI_STATE_INDEX: return "check wifi state";
		case PERIODIC_MQTT_REPORT_INDEX: return "publish sensor report";
		case 2U: return "check time";
		case 3U: return "check weather info";
		default: return "periodic command";
	}
}

void at_tx_start(const char *command,const char *log_tag)
{
	at_log_at(log_tag);
	clear_at_response_events();
	(void)usart_send_string(g_esp_uart,command);
	g_wait_start=xTaskGetTickCount();
}

static bool at_time_elapsed(uint32_t start_tick,uint32_t timeout_ms)
{
	return ((uint32_t)(xTaskGetTickCount()-start_tick)>=timeout_ms);
}

static bool at_command_timed_out(uint32_t timeout_ms)
{
	return at_time_elapsed(g_wait_start,timeout_ms);
}

bool at_tx_timed_out(uint32_t timeout_ms)
{
	return at_command_timed_out(timeout_ms);
}

static mqtt_recovery_state_t g_mqtt_recovery_state=MQTT_REC_IDLE;
static uint8_t g_mqtt_query_failures=0U;
static uint8_t g_mqtt_auto_reconnect_waited=0U;
static uint32_t g_mqtt_retry_at=0U;
static uint32_t g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MIN_MS;

static void mqtt_recovery_complete(void)
{
	esp_at_set_mqtt_ready(true);
	g_mqtt_recovery_state=MQTT_REC_IDLE;
	g_mqtt_query_failures=0U;
	g_mqtt_auto_reconnect_waited=0U;
	g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MIN_MS;
}

/* 只提出恢复请求，等当前命令释放串口后再查询，避免ACK归属错位。 */
static void mqtt_recovery_request(void)
{
	esp_at_set_mqtt_ready(false);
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

	esp_at_set_mqtt_ready(false);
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
			if(system_state_get_wifi()!=WIFI_STATE_CONNECTED || (int32_t)(xTaskGetTickCount()-g_mqtt_retry_at)<0)
				return false;
			at_tx_start("AT+MQTTCONN?\r\n","query mqtt state");
			g_mqtt_recovery_state=MQTT_REC_QUERY_ACK;
			return true;

		case MQTT_REC_QUERY_ACK:
			if(at_take_event(AT_EVT_ACK))
			{
				if(!esp_at_parse_mqtt_state(&mqtt_state))
				{
					at_log_esp_ack("mqtt state parse failed");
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
					at_tx_start(g_flow[BOOT_STEP_MQTT_SUBSCRIBE].cmd,at_boot_step_tag(BOOT_STEP_MQTT_SUBSCRIBE));
					g_mqtt_recovery_state=MQTT_REC_SUBSCRIBE_ACK;
				}
				else if(mqtt_state==3U && !g_mqtt_auto_reconnect_waited)
				{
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
			if(at_take_event(AT_EVT_ERROR))
			{
				at_log_esp_ack("mqtt query error");
				mqtt_recovery_handle_query_failure();
				return true;
			}
			if(at_command_timed_out(2000U))
			{
				at_log_at("timeout mqtt query");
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
			if(at_take_event(AT_EVT_ERROR))
			{
				at_log_esp_ack("mqtt subscribe error");
				mqtt_recovery_begin_rebuild();
				return true;
			}
			if(at_command_timed_out(g_flow[BOOT_STEP_MQTT_SUBSCRIBE].timeout_ms))
			{
				at_log_at("timeout mqtt subscribe");
				mqtt_recovery_begin_rebuild();
				return true;
			}
			return true;

		case MQTT_REC_REBUILD_DELAY:
			if(system_state_get_wifi()!=WIFI_STATE_CONNECTED || (int32_t)(xTaskGetTickCount()-g_mqtt_retry_at)<0)
				return false;
			command=&g_flow[g_step];
			at_tx_start(command->cmd,at_boot_step_tag(g_step));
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
			if(at_take_event(AT_EVT_ERROR))
			{
				at_log_esp_ack("mqtt rebuild error");
				mqtt_recovery_schedule_rebuild_retry();
				return true;
			}
			if(at_command_timed_out(command->timeout_ms))
			{
				at_log_at("timeout mqtt rebuild");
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
				at_tx_start(g_flow[g_step].cmd,at_boot_step_tag(g_step));
				g_state=AT_WAIT_ACK;										//切换状态
			break;
			case AT_WAIT_ACK:
				if(esp_at_parse_at_ack(g_flow[g_step].ack))				//等响应
				{
					g_state=AT_SEND;
					g_step++;
				}else if(at_command_timed_out(g_flow[g_step].timeout_ms))		//超时
				{
					at_log_at("timeout boot command");
					g_state=AT_SEND;
				}else if(at_take_event(AT_EVT_ERROR))			//ESP 返回 ERROR
				{
					at_log_esp_ack("boot command error");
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
		if(finished_idx==(int8_t)PERIODIC_WIFI_STATE_INDEX)
		{
			if(system_state_get_wifi()!=WIFI_STATE_CONNECTED)
				mqtt_recovery_request();
			else if(!system_state_get_mqtt_ready())
				mqtt_recovery_request();
		}
	}
	else if(at_take_event(AT_EVT_ERROR))			//有错误响应
	{
		/* MQTT失败时不重置上报周期，恢复成功后可以立即补报最新数据。 */
		if(finished_idx==(int8_t)PERIODIC_MQTT_REPORT_INDEX)
			mqtt_recovery_request();
		else
			p->last_run=xTaskGetTickCount();
			active_idx=-1;			//串口空闲
	}else if(at_command_timed_out(p->timeout_ms))
	{
		at_log_at("timeout periodic command");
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
	uint16_t ota_led_state=system_state_get_ota_led();

	/* MQTT订阅,没有任务占用串口，处理pc下发命令 */
	if(g_mqtt_event_ready)
	{
		
		if(esp_at_parse_mqtt_set(id_str,&ota_led_state))	//下发命令解析成功，设备端可以响应了
		{
			static char logbuf[64];
			snprintf(logbuf,sizeof(logbuf),"ota_led=%u",
			         (unsigned int)ota_led_state);
			at_log_esp_rx(logbuf);
			system_state_set_ota_led(ota_led_state);
			g_mqtt_event_ready=0;
			return true;
		}
		at_log_esp_rx("mqtt downlink parse failed");
		g_mqtt_event_ready=0;
	}
	return false;
}
/*
 * 处理例外的任务，wifi断线，mqtt断线，mqtt下发
 */
static uint8_t g_mqtt_reply_waiting=0U;

/*
 * WiFi 主动重连和断线宽限。返回 true 表示本周期仍由 WiFi 处理占用。
 */
static bool at_process_wifi_reconnect(void)
{
	static uint8_t reconnect_waiting=0U;
	static uint8_t down_started=0U;
	static uint32_t down_since=0U;

	if(reconnect_waiting)
	{
		if(at_take_event(AT_EVT_ACK))
		{
			at_log_esp_ack("wifi reconnect ok");
			esp_at_set_wifi_state(WIFI_STATE_CONNECTED);
			reconnect_waiting=0U;
		}
		else if(at_take_event(AT_EVT_ERROR))
		{
			at_log_esp_ack("wifi reconnect error");
			reconnect_waiting=0U;
		}
		else if(at_command_timed_out(3000U))
		{
			at_log_at("timeout wifi reconnect");
			reconnect_waiting=0U;
		}
		return true;
	}

	if(system_state_get_wifi()!=WIFI_STATE_CONNECTED &&
	   system_state_get_wifi()!=WIFI_STATE_CONNECTING)
	{
		if(!down_started)
		{
			down_started=1U;
			down_since=xTaskGetTickCount();
			usart_print("[wifi]down timer start\n");
		}

		/* 先给 ESP 自己重连的宽限窗口，超时后才由 STM32 主动发命令。 */
		if(!at_time_elapsed(down_since,WIFI_AUTO_RECONNECT_GRACE_MS))
			return true;

		down_started=0U;
		usart_print("[periodic]wifi_checking:wifi disconnect\n");
		esp_at_reconnect_wifi();
		reconnect_waiting=1U;
		return true;
	}

	down_started=0U;
	return false;
}

/*
 * MQTT 属性回执等待。只在有回执事务时占用本周期。
 */
static bool at_process_mqtt_reply_wait(void)
{
	if(!g_mqtt_reply_waiting)
		return false;

	if(at_take_event(AT_EVT_ACK))
	{
		at_log_esp_ack("mqtt downlink ack ok");
		g_mqtt_reply_waiting=0U;
	}
	else if(at_take_event(AT_EVT_ERROR))
	{
		at_log_esp_ack("mqtt downlink ack error");
		g_mqtt_reply_waiting=0U;
		mqtt_recovery_request();
	}
	else if(at_command_timed_out(1500U))
	{
		at_log_at("timeout mqtt downlink ack");
		g_mqtt_reply_waiting=0U;
		mqtt_recovery_request();
	}
	return true;
}

/*
 * 等待 MQTT 属性回执阶段的发送动作。
 */
static bool at_process_mqtt_downlink(void)
{
	if(!parse_mqtt_set_state_flag)
		return false;

	parse_mqtt_set_state_flag=0;
	esp_at_ack_mqtt_set(id_str);
	g_mqtt_reply_waiting=1U;
	return true;
}

static bool run_exception_condition(void)
{
	if(at_process_wifi_reconnect())
		return true;
	if(at_process_mqtt_reply_wait())
		return true;
	if(run_mqtt_recovery())
		return true;
	if(at_process_mqtt_downlink())
		return true;
	return false;
}

/* 发送新命令前清除上一轮响应事件，避免迟到 ACK 被误判为本轮响应。 */
static void clear_at_response_events(void)
{
	(void)at_take_event(AT_EVT_ACK|AT_EVT_ERROR|AT_EVT_PROMPT);
	g_at_response_len=0U;
}

/*
 * 命令流执行的任务
 */
/*
 * 事件队列丢包只在计数变化时打印一次，避免每轮 AT 调度都刷日志。
 */
static void at_report_event_drop(void)
{
	static uint32_t last_drop_cnt=0U;

	if(g_event_drop_cnt!=last_drop_cnt)
	{
		static char buf[20];
		last_drop_cnt=g_event_drop_cnt;
		sprintf(buf,"d_cnt:%u\n",last_drop_cnt);
		usart_print(buf);
	}
}

/*
 * 消费 ESP 异步事件：WiFi 状态变化和 MQTT 断开通知。
 */
static bool at_process_async_events(void)
{
	esp_event_t ev;
	bool mqtt_disconnected=false;

	while(xQueueReceive(g_event_queue,&ev,0)==pdPASS)
	{
		if(strncmp(ev.line,ESP_EVT_MQTT_DISCONNECTED,
		           sizeof(ESP_EVT_MQTT_DISCONNECTED)-1U)==0)
		{
			at_log_esp_rx("mqtt disconnected");
			mqtt_disconnected=true;
		}

		if(strncmp(ev.line,ESP_EVT_WIFI_CONNECTED,
		           sizeof(ESP_EVT_WIFI_CONNECTED)-1U)==0)
		{
			at_log_esp_rx("wifi connected");
			esp_at_set_wifi_state(WIFI_STATE_CONNECTING);
			g_wifi_evt_at=xTaskGetTickCount();
		}
		else if(strncmp(ev.line,ESP_EVT_WIFI_GOT_IP,
		                sizeof(ESP_EVT_WIFI_GOT_IP)-1U)==0)
		{
			at_log_esp_rx("wifi got ip");
			esp_at_set_wifi_state(WIFI_STATE_CONNECTED);
			g_wifi_evt_at=xTaskGetTickCount();
		}
		else if(strncmp(ev.line,ESP_EVT_WIFI_DISCONNECT,
		                sizeof(ESP_EVT_WIFI_DISCONNECT)-1U)==0)
		{
			at_log_esp_rx("wifi disconnected");
			esp_at_set_wifi_state(WIFI_STATE_DISCONNECT);
			g_wifi_evt_at=xTaskGetTickCount();
		}
	}
	return mqtt_disconnected;
}

/*
 * 只捕获 PC 下发结果，真正发送属性回执仍由异常处理阶段的
 * at_process_mqtt_downlink() 完成，保持原调用顺序。
 */
static void at_capture_pc_downlink(void)
{
	if(!parse_mqtt_set_state_flag && run_pc_push_mqtt())
		parse_mqtt_set_state_flag=true;
}

static bool at_process_active_periodic(void)
{
	if(active_idx<0)
		return false;
	run_active_periodic();
	return true;
}

/*
 * 按原顺序扫描周期命令；一次只启动一条，等待 ACK 或超时后继续下一条。
 */
static void at_schedule_periodic_command(void)
{
	for(uint32_t i=0;i<PERIOIDC_COUNT;i++)
	{
		periodic_command_t *p=&g_periodic_check_flow[i];
		if(p->need_wifi && system_state_get_wifi()!=WIFI_STATE_CONNECTED)continue;
		if((xTaskGetTickCount()-p->last_run)<p->interval_ms)continue;
		if(p->type==PERIODIC_MQTT_REPORT)
		{
			if(!system_state_get_mqtt_ready())continue;
			if(!esp_at_build_mqtt_report())continue;
		}
		at_tx_start(p->cmd,at_periodic_tag(i));
		active_idx=(int8_t)i;
		return;
	}
}

void AT_flow_task(void)
{
	static uint8_t mqtt_disconnect_pending=0U;
	at_report_event_drop();
	if(at_process_async_events())
		mqtt_disconnect_pending=1U;


	if(!boot_done)
	{
		run_boot_flow();
		return;
	}

	at_capture_pc_downlink();

	if(at_process_active_periodic())
		return;

	if(mqtt_disconnect_pending)
	{
		mqtt_disconnect_pending=0U;
		mqtt_recovery_request();
	}

	if(run_exception_condition())
		return;

	at_schedule_periodic_command();
}
