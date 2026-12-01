#include "max30102.h"

static bool max30102_write_reg(uint8_t reg, uint8_t value)
{
    return (HAL_I2C_Mem_Write(&hi2c1, MAX30102_I2C_ADDR, reg,
                              I2C_MEMADD_SIZE_8BIT, &value, 1,
                              MAX30102_I2C_TIMEOUT) == HAL_OK);
}

static uint8_t max30102_read_reg(uint8_t reg)
{
    uint8_t val = 0;
    HAL_I2C_Mem_Read(&hi2c1, MAX30102_I2C_ADDR, reg,
                     I2C_MEMADD_SIZE_8BIT, &val, 1,
                     MAX30102_I2C_TIMEOUT);
    return val;
}

static bool max30102_read_multi_reg(uint8_t reg, uint8_t *buf, uint16_t len)
{
    return (HAL_I2C_Mem_Read(&hi2c1, MAX30102_I2C_ADDR, reg,
                             I2C_MEMADD_SIZE_8BIT, buf, len,
                             MAX30102_I2C_TIMEOUT) == HAL_OK);
}

void max30102_init(void)
{
    HAL_Delay(20);

    uint16_t timeout = 500;
    while ((max30102_read_reg(REG_PART_ID) != MAX30102_ID) && timeout > 0) {
        HAL_Delay(2);
        timeout--;
    }

    max30102_reset();
    max30102_enable_interrupt(_ppg_rdy);

    max30102_write_reg(REG_FIFO_CONF, 0x50); /* 4x sample averaging, FIFO rollover enabled */
    max30102_write_reg(REG_SPO2_CONF, 0x27); /* 4096 nA range, 100 Hz / 4 = 25 Hz, 18-bit ADC */
    max30102_write_reg(REG_LED_PA1, 0x24);   /* 7.2 mA Red LED current */
    max30102_write_reg(REG_LED_PA2, 0x24);   /* 7.2 mA IR LED current */
    max30102_write_reg(REG_MODE_CONF, 0x03); /* Dual-LED SpO2 mode */
}

void max30102_spo2_set_adc_range(max30102_spo2_adc_rge_e _adc_range)
{
    uint8_t conf = max30102_read_reg(REG_SPO2_CONF);
    conf = (uint8_t)((conf & ~(0x03u << 5)) | ((uint8_t)_adc_range << 5));
    max30102_write_reg(REG_SPO2_CONF, conf);
}

void max30102_spo2_set_sample_rate(max30102_sr_e _sample_rate)
{
    uint8_t conf = max30102_read_reg(REG_SPO2_CONF);
    conf = (uint8_t)((conf & ~(0x07u << 2)) | ((uint8_t)_sample_rate << 2));
    max30102_write_reg(REG_SPO2_CONF, conf);
}

void max30102_spo2_set_adc_resolution(max30102_led_pw_e _led_pw)
{
    uint8_t conf = max30102_read_reg(REG_SPO2_CONF);
    conf = (uint8_t)((conf & ~0x03u) | (uint8_t)_led_pw);
    max30102_write_reg(REG_SPO2_CONF, conf);
}

void max30102_enable_temp(void)
{
    max30102_write_reg(REG_DIE_TEMP_CONF, 0x01);
}

float max30102_read_temp(void)
{
    max30102_enable_temp();
    int8_t t_int = (int8_t)max30102_read_reg(REG_DIE_TEMP_INT);
    float t_frac = (float)(max30102_read_reg(REG_DIE_TEMP_FRAC) & 0x0Fu) * 0.0625f;
    return (float)t_int + t_frac;
}

void max30102_set_mode(max30102_mode_e _mode)
{
    max30102_write_reg(REG_MODE_CONF, (uint8_t)_mode);
}

void max30102_reset(void)
{
    max30102_set_mode(_reset_mode);
    uint16_t timeout = 500;
    while ((max30102_read_reg(REG_MODE_CONF) & 0x40u) && timeout > 0) {
        HAL_Delay(2);
        timeout--;
    }

    max30102_set_mode(_shutdown_mode);
    max30102_write_reg(REG_FIFO_WR_PTR, 0x00);
    max30102_write_reg(REG_OVF_COUNTER, 0x00);
    max30102_write_reg(REG_FIFO_RD_PTR, 0x00);
    max30102_write_reg(REG_INT_ENABLE_1, 0x00);
    max30102_write_reg(REG_INT_ENABLE_2, 0x00);
    (void)max30102_read_reg(REG_INT_STATUS_1);
    (void)max30102_read_reg(REG_INT_STATUS_2);
}

void max30102_enable_interrupt(max30102_interrupt_e no_int)
{
    uint8_t reg = (no_int == _die_temp_rdy) ? REG_INT_ENABLE_2 : REG_INT_ENABLE_1;
    max30102_write_reg(reg, (uint8_t)no_int);
}

void max30102_read_fifo(uint8_t *data)
{
    if (!max30102_read_multi_reg(REG_FIFO_DATA, data, 6)) {
        for (uint8_t i = 0; i < 6; i++) data[i] = 0;
    }
}

void max30102_read_spo2(uint32_t *red, uint32_t *ir)
{
    uint8_t data[6];
    if (!max30102_read_multi_reg(REG_FIFO_DATA, data, 6)) {
        *red = 0;
        *ir = 0;
        return;
    }
    *red = (((uint32_t)data[0] << 16) | ((uint32_t)data[1] << 8) | data[2]) & 0x3FFFFu;
    *ir  = (((uint32_t)data[3] << 16) | ((uint32_t)data[4] << 8) | data[5]) & 0x3FFFFu;
    (void)max30102_read_reg(REG_INT_STATUS_1);
}

uint8_t max30102_part_id(void)
{
    return max30102_read_reg(REG_PART_ID);
}

uint8_t max30102_is_data_ready(void)
{
    return (HAL_GPIO_ReadPin(MAX30102_INT_PORT, MAX30102_INT_PIN) == GPIO_PIN_RESET) ? 1u : 0u;
}

uint8_t max30102_available_samples(void)
{
    uint8_t wr_ptr = max30102_read_reg(REG_FIFO_WR_PTR) & 0x1Fu;
    uint8_t rd_ptr = max30102_read_reg(REG_FIFO_RD_PTR) & 0x1Fu;
    return (wr_ptr >= rd_ptr) ? (wr_ptr - rd_ptr) : (uint8_t)((32u + wr_ptr) - rd_ptr);
}
