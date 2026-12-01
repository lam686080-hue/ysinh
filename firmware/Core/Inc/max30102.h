#ifndef _MAX30102_H__
#define _MAX30102_H__

#include "stm32f1xx_hal.h"
#include <stdint.h>
#include <stdbool.h>

extern I2C_HandleTypeDef hi2c1;

#define MAX30102_INT_PORT       GPIOB
#define MAX30102_INT_PIN        GPIO_PIN_5
#define MAX30102_I2C_ADDR       (0x57U << 1) /* 7-bit 0x57 -> 8-bit 0xAE */
#define MAX30102_I2C_TIMEOUT    100U
#define MAX30102_ID             0x15U

typedef enum {
    MAX30102_MODE_HEART    = 0x02,
    MAX30102_MODE_SPO2     = 0x03,
    MAX30102_MODE_MULTI    = 0x07,
    MAX30102_MODE_RESET    = 0x40,
    MAX30102_MODE_SHUTDOWN = 0x80
} max30102_mode_e;

typedef enum {
    MAX30102_SR_50 = 0,
    MAX30102_SR_100,
    MAX30102_SR_200,
    MAX30102_SR_400,
    MAX30102_SR_800,
    MAX30102_SR_1000,
    MAX30102_SR_1600,
    MAX30102_SR_3200
} max30102_sr_e;

typedef enum {
    MAX30102_PW_15BIT = 0,
    MAX30102_PW_16BIT,
    MAX30102_PW_17BIT,
    MAX30102_PW_18BIT
} max30102_led_pw_e;

typedef enum {
    MAX30102_ADC_2048NA = 0,
    MAX30102_ADC_4096NA,
    MAX30102_ADC_8192NA,
    MAX30102_ADC_16384NA
} max30102_spo2_adc_rge_e;

typedef enum {
    MAX30102_INT_A_FULL   = (1 << 7),
    MAX30102_INT_PPG_RDY  = (1 << 6),
    MAX30102_INT_ALC_OVF  = (1 << 5),
    MAX30102_INT_PROX     = (1 << 4),
    MAX30102_INT_DIE_TEMP = (1 << 1)
} max30102_interrupt_e;

/* Register map */
#define REG_INT_STATUS_1        0x00
#define REG_INT_STATUS_2        0x01
#define REG_INT_ENABLE_1        0x02
#define REG_INT_ENABLE_2        0x03
#define REG_FIFO_WR_PTR         0x04
#define REG_OVF_COUNTER         0x05
#define REG_FIFO_RD_PTR         0x06
#define REG_FIFO_DATA           0x07
#define REG_FIFO_CONF           0x08
#define REG_MODE_CONF           0x09
#define REG_SPO2_CONF           0x0A
#define REG_LED_PA1             0x0C
#define REG_LED_PA2             0x0D
#define REG_PART_ID             0xFF

void max30102_init(void);
void max30102_reset(void);
void max30102_set_mode(max30102_mode_e mode);
void max30102_enable_interrupt(max30102_interrupt_e int_src);
void max30102_spo2_set_adc_range(max30102_spo2_adc_rge_e adc_range);
void max30102_spo2_set_sample_rate(max30102_sr_e sample_rate);
void max30102_spo2_set_adc_resolution(max30102_led_pw_e led_pw);
void max30102_read_spo2(uint32_t *red, uint32_t *ir);
uint8_t max30102_is_data_ready(void);
uint8_t max30102_available_samples(void);

#endif /* _MAX30102_H__ */
