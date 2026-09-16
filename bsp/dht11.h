#ifndef DHT11_H_
#define DHT11_H_

#include "stm32f10x.h"
#include "stdbool.h"

bool dht11_read_frame(float* temp,float* humi);

#endif
