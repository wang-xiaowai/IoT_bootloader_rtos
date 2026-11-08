#include "watch_dog.h"
#include "usart.h"
#include "log_service.h"

#define IWDG_SYNC_TIMEOUT 100000000UL

static uint8_t watch_dog_wait_lsi_ready(void)
{
    uint32_t timeout=IWDG_SYNC_TIMEOUT;
    while(RCC_GetFlagStatus(RCC_FLAG_LSIRDY)==RESET && timeout>0U)
        timeout--;
    return timeout>0U;
}

static uint8_t watch_dog_wait_update_done(void)
{
    uint32_t timeout=IWDG_SYNC_TIMEOUT;
    while((IWDG->SR & 0x03U)!=0U && timeout>0U)
		{
			timeout--;
		} 
			
    return timeout>0U;
}

void watch_dog_init(void)
{
    /* Boot 直接跳转时 LSI 不一定已启动；先开启它，避免 PVU/RVU 永久不清。 */
    RCC_LSICmd(ENABLE);
    if(!watch_dog_wait_lsi_ready())
		{
			usart_print("[wd] lsi err\n");
      return;
		}
		//先启动独立看门狗，在配置，因为实测发现同步配置完成需要先启动，不然会导致5卡死
		IWDG->KR = 0xCCCC;
    // 1. 解除写保护
    IWDG->KR = 0x5555;

    // 2. 等待预分频和重装载值可以更新
    if(!watch_dog_wait_update_done())
    {
			usart_print("[wd] upd err\n");
      return;
		}
    // 3. 设置预分频为 128 (PR = 5)		现在是按典型值40khz算的，如果rc时钟跑到60khz，实际只有6.6s的喂狗时间
    IWDG->PR = 0x05;

    // 4. 设置重装载值，10 秒超时
    IWDG->RLR = 0xC34;

    // 5. 等待新配置同步完成
    if(!watch_dog_wait_update_done())
    {
			usart_print("[wd] upd2 err\n");
      return;
		}

    // 6. 装载新计数值
    IWDG->KR = 0xAAAA;
		if(RCC_GetFlagStatus(RCC_FLAG_IWDGRST) != RESET)
		{
				usart_print("[wd] reset by iwdg\n");
		}
		RCC_ClearFlag();
}

void watch_dog_feed(void)
{
    IWDG->KR = 0xAAAA;
}

