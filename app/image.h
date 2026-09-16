#ifndef __IMAGE_H
#define __IMAGE_H

#include "stdint.h"

/*
 * 温度计图标使用 1 bit 透明蒙版：
 * 1 表示需要绘制的图标像素，0 表示透明，保留屏幕原来的内容。
 * 数据按行保存，每行占 (50 + 7) / 8 = 7 字节，每个字节高位在左。
 */
#define THERMOMETER_MASK_WIDTH       50U
#define THERMOMETER_MASK_HEIGHT      80U
#define THERMOMETER_MASK_ROW_BYTES   ((THERMOMETER_MASK_WIDTH + 7U) / 8U)
#define THERMOMETER_MASK_DATA_SIZE   (THERMOMETER_MASK_ROW_BYTES * THERMOMETER_MASK_HEIGHT)

/* 原图青色转换后的近似 RGB565 颜色。 */
#define THERMOMETER_COLOR            0x0579U

extern const uint8_t thermometer_mask[THERMOMETER_MASK_DATA_SIZE];

/* 48x48 Wi-Fi状态图标：按行存储，每个字节从最高位开始取点。 */
#define WIFI_ICON_X                 12U
#define WIFI_ICON_Y                 12U
#define WIFI_ICON_WIDTH             48U
#define WIFI_ICON_HEIGHT            48U
#define WIFI_ICON_ROW_BYTES         ((WIFI_ICON_WIDTH + 7U) / 8U)
#define WIFI_ICON_DATA_SIZE         (WIFI_ICON_ROW_BYTES * WIFI_ICON_HEIGHT)

/* 从原Wi-Fi图片提取的近似RGB565蓝色。 */
#define WIFI_ICON_COLOR             0x3DBEU

extern const uint8_t wifi_icon_mask[WIFI_ICON_DATA_SIZE];
extern const uint8_t wifi_off_icon_mask[WIFI_ICON_DATA_SIZE];

#endif
