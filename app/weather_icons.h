#ifndef WEATHER_ICONS_H_
#define WEATHER_ICONS_H_

#include "stdint.h"

#define DASH_THERMOMETER_WIDTH       36U
#define DASH_THERMOMETER_HEIGHT      58U
#define DASH_THERMOMETER_ROW_BYTES   ((DASH_THERMOMETER_WIDTH+7U)/8U)
#define DASH_THERMOMETER_DATA_SIZE   (DASH_THERMOMETER_ROW_BYTES*DASH_THERMOMETER_HEIGHT)

#define WEATHER_ICON_WIDTH           48U
#define WEATHER_ICON_HEIGHT          48U
#define WEATHER_ICON_ROW_BYTES       ((WEATHER_ICON_WIDTH+7U)/8U)
#define WEATHER_ICON_DATA_SIZE       (WEATHER_ICON_ROW_BYTES*WEATHER_ICON_HEIGHT)

#define WEATHER_SUN_COLOR            0xFEC0U
#define WEATHER_CLOUD_COLOR          0xFFFFU
#define WEATHER_CLOUD_SHADOW_COLOR   0xBDF7U
#define WEATHER_RAIN_COLOR           0x5DFFU
#define WEATHER_LIGHTNING_COLOR      0xFFE0U
#define WEATHER_THERMOMETER_COLOR    0xF945U

extern const uint8_t dashboard_thermometer_outline_mask[DASH_THERMOMETER_DATA_SIZE];
extern const uint8_t dashboard_thermometer_fill_mask[DASH_THERMOMETER_DATA_SIZE];
extern const uint8_t weather_sun_mask[WEATHER_ICON_DATA_SIZE];
extern const uint8_t weather_partly_sun_mask[WEATHER_ICON_DATA_SIZE];
extern const uint8_t weather_cloud_shadow_mask[WEATHER_ICON_DATA_SIZE];
extern const uint8_t weather_cloud_mask[WEATHER_ICON_DATA_SIZE];
extern const uint8_t weather_rain_mask[WEATHER_ICON_DATA_SIZE];
extern const uint8_t weather_lightning_mask[WEATHER_ICON_DATA_SIZE];
extern const uint8_t weather_unknown_mask[WEATHER_ICON_DATA_SIZE];

#endif
