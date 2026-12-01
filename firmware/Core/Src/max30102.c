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
    max30102_enable_interrupt(MAX30102_INT_PPG_RDY);

    max30102_write_reg(REG_FIFO_CONF, 0x50); /* 4x sample averaging, FIFO rollover enabled */
    max30102_spo2_set_adc_range(MAX30102_ADC_4096NA);
    max30102_spo2_set_sample_rate(MAX30102_SR_100);
    max30102_spo2_set_adc_resolution(MAX30102_PW_18BIT);
    max30102_write_reg(REG_LED_PA1, 0x24);   /* 7.2 mA Red LED current */
    max30102_write_reg(REG_LED_PA2, 0x24);   /* 7.2 mA IR LED current */
    max30102_set_mode(MAX30102_MODE_SPO2);
}

void max30102_spo2_set_adc_range(max30102_spo2_adc_rge_e adc_range)
{
    uint8_t conf = max30102_read_reg(REG_SPO2_CONF);
    conf = (uint8_t)((conf & ~(0x03u << 5)) | ((uint8_t)adc_range << 5));
    max30102_write_reg(REG_SPO2_CONF, conf);
}

void max30102_spo2_set_sample_rate(max30102_sr_e sample_rate)
{
    uint8_t conf = max30102_read_reg(REG_SPO2_CONF);
    conf = (uint8_t)((conf & ~(0x07u << 2)) | ((uint8_t)sample_rate << 2));
    max30102_write_reg(REG_SPO2_CONF, conf);
}

void max30102_spo2_set_adc_resolution(max30102_led_pw_e led_pw)
{
    uint8_t conf = max30102_read_reg(REG_SPO2_CONF);
    conf = (uint8_t)((conf & ~0x03u) | (uint8_t)led_pw);
    max30102_write_reg(REG_SPO2_CONF, conf);
}

void max30102_set_mode(max30102_mode_e mode)
{
    max30102_write_reg(REG_MODE_CONF, (uint8_t)mode);
}

void max30102_reset(void)
{
    max30102_set_mode(MAX30102_MODE_RESET);
    uint16_t timeout = 500;
    while ((max30102_read_reg(REG_MODE_CONF) & 0x40u) && timeout > 0) {
        HAL_Delay(2);
        timeout--;
    }

    max30102_set_mode(MAX30102_MODE_SHUTDOWN);
    max30102_write_reg(REG_FIFO_WR_PTR, 0x00);
    max30102_write_reg(REG_OVF_COUNTER, 0x00);
    max30102_write_reg(REG_FIFO_RD_PTR, 0x00);
    max30102_write_reg(REG_INT_ENABLE_1, 0x00);
    max30102_write_reg(REG_INT_ENABLE_2, 0x00);
    (void)max30102_read_reg(REG_INT_STATUS_1);
    (void)max30102_read_reg(REG_INT_STATUS_2);
}

void max30102_enable_interrupt(max30102_interrupt_e int_src)
{
    uint8_t reg = (int_src == MAX30102_INT_DIE_TEMP) ? REG_INT_ENABLE_2 : REG_INT_ENABLE_1;
    max30102_write_reg(reg, (uint8_t)int_src);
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
