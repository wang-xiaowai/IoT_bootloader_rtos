#ifndef FONT_CN_16X16_H_
#define FONT_CN_16X16_H_

#include "stdint.h"

#define CN_FONT_WIDTH  16U
#define CN_FONT_HEIGHT 16U

/*
 * 中文不使用源码字符串查表，避免工程中GBK/UTF-8编码不同导致乱码。
 * 每个枚举值稳定对应g_cn_font_16x16中的一个16x16点阵。
 */
typedef enum{
	CN_SHI=0,		//室
	CN_NEI,			//内
	CN_HUAN,		//环
	CN_JING,		//境
	CN_XING,		//星
	CN_QI,			//期
	CN_YI,			//一
	CN_ER,			//二
	CN_SAN,			//三
	CN_SI,			//四
	CN_WU,			//五
	CN_LIU,			//六
	CN_RI,			//日
	CN_GUANG,		//广
	CN_DONG,		//东
	CN_ZHOU,		//州
	CN_MAO,			//茂
	CN_MING,		//名
	CN_WEI,			//未
	CN_ZHI,			//知
	CN_QING,		//晴
	CN_JIAN,		//间
	CN_DUO,			//多
	CN_YUN,			//云
	CN_DA,			//大
	CN_BU,			//部
	CN_YIN,			//阴
	CN_ZHEN,		//阵
	CN_YU,			//雨
	CN_LEI,			//雷
	CN_BAN,			//伴
	CN_YOU,			//有
	CN_BING,		//冰
	CN_BAO_HAIL,	//雹
	CN_XIAO,		//小
	CN_ZHONG,		//中
	CN_BAO_STORM,	//暴
	CN_TE,			//特
	CN_DONG_FREEZE,//冻
	CN_JIA,			//夹
	CN_XUE,			//雪
	CN_FU,			//浮
	CN_CHEN,		//尘
	CN_YANG,		//扬
	CN_SHA,			//沙
	CN_QIANG,		//强
	CN_WU_FOG,		//雾
	CN_MAI,			//霾
	CN_FENG,		//风
	CN_JU,			//飓
	CN_RE,			//热
	CN_DAI,			//带
	CN_LONG,		//龙
	CN_JUAN,		//卷
	CN_LENG,		//冷
	CN_CHAR_COUNT,
}cn_char_t;

extern const uint8_t g_cn_font_16x16[CN_CHAR_COUNT][32];

#endif
