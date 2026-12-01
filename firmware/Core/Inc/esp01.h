#ifndef __ESP01_H
#define __ESP01_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f1xx_hal.h"
#include <stdbool.h>
#include <stdint.h>

#if defined(__has_include) && __has_include("app_config.h")
#include "app_config.h"
#else
#include "app_config.example.h"
#endif

#define MQTT_BROKER_HOST    MQTT_HOST
#define MQTT_BROKER_PORT    1883
#define MQTT_PUB_TOPIC      MQTT_TOPIC

bool ESP01_InitWiFi(const char *ssid, const char *pass);
const char* ESP01_GetStatus(void);
void ESP01_ProcessMQTT(uint8_t bpm, uint8_t spo2, uint8_t finger);
bool ESP01_IsReady(void);
void ESP01_AddWaveSample(int16_t sample);

#ifdef __cplusplus
}
#endif

#endif /* __ESP01_H */
