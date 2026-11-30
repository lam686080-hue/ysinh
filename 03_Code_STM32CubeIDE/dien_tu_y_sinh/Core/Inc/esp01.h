#ifndef __ESP01_H
#define __ESP01_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f1xx_hal.h"
#include <stdbool.h>
#include <stdint.h>

#define ESP01_DEFAULT_SSID      "lam"
#define ESP01_DEFAULT_PASS      "1234567890"
#define MQTT_BROKER_HOST        "broker.emqx.io"
#define MQTT_BROKER_PORT        1883
#define MQTT_PUB_TOPIC          "ysinh/lam/monitor"

bool ESP01_InitWiFi(const char *ssid, const char *pass);
const char* ESP01_GetStatus(void);
void ESP01_ProcessMQTT(uint8_t bpm, uint8_t spo2, uint8_t finger);
bool ESP01_IsReady(void);
void ESP01_AddWaveSample(int16_t sample);

#ifdef __cplusplus
}
#endif

#endif /* __ESP01_H */
