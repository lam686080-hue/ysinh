#include "main.h"
#include "ili9341.h"
#include "ui_tft.h"
#include "max30102.h"
#include "filter.h"
#include "esp01.h"

#if defined(__has_include) && __has_include("app_config.h")
#include "app_config.h"
#else
#include "app_config.example.h"
#endif

SPI_HandleTypeDef hspi1;
DMA_HandleTypeDef hdma_spi1_tx;
I2C_HandleTypeDef hi2c1;
UART_HandleTypeDef huart1;

#define SAMPLE_PERIOD_MS  40u   /* 100 Hz / 4 avg = 25 Hz */
#define BEAT_BUF_SIZE     8u
#define PPG_PLOT_SCALE    0.45f

static void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_SPI1_Init(void);
static void MX_I2C1_Init(void);
static void MX_USART1_UART_Init(void);

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_DMA_Init();
    MX_SPI1_Init();
    MX_I2C1_Init();
    MX_USART1_UART_Init();

    ILI9341_Init();
    UI_InitLayout();
    BandPass_Init();
    max30102_init();
    UI_UpdateFingerStatus(false);
    UI_UpdateNetStatus("WIFI: CONNECTING");

    ESP01_InitWiFi(WIFI_SSID, WIFI_PASS);
    UI_UpdateNetStatus(ESP01_GetStatus());

    uint32_t raw_ir = 0, raw_red = 0;
    float dc_ir = 0.0f, dc_red = 0.0f;
    float ir_prev2 = 0.0f, ir_prev1 = 0.0f;
    float ir_max = -1e6f, ir_min = 1e6f;
    float red_max = -1e6f, red_min = 1e6f;
    float peak_amp_avg = 50.0f;
    float bpm_smooth = 0.0f, spo2_smooth = 0.0f;

    uint16_t beat_intervals[BEAT_BUF_SIZE] = {0};
    uint8_t beat_idx = 0, beat_cnt = 0, peak_armed = 0;
    uint8_t display_bpm = 0, display_spo2 = 0, finger_detected = 0;
    uint8_t prev_ui_bpm = 255, prev_ui_spo2 = 255;

    uint32_t sample_tick_ms = 0, last_peak_ms = 0, min_rr_ms = 350u;
    uint32_t last_fifo_poll = 0, last_ui_tick = 0, last_beat_wall = 0, beat_led_tick = 0;
    bool heart_icon_on = false;

    while (1) {
        bool ready = max30102_is_data_ready();
        if (!ready && (HAL_GetTick() - last_fifo_poll >= 15u)) {
            last_fifo_poll = HAL_GetTick();
            ready = (max30102_available_samples() > 0);
        }

        if (ready) {
            uint8_t count = max30102_available_samples();
            if (count == 0) count = 1;
            if (count > 2)  count = 2;

            for (uint8_t s = 0; s < count; s++) {
                max30102_read_spo2(&raw_red, &raw_ir);
                dc_ir  += 0.1f * ((float)raw_ir  - dc_ir);
                dc_red += 0.1f * ((float)raw_red - dc_red);

                float ir_filt  = BandPass_IR(dc_ir - (float)raw_ir);
                float red_filt = BandPass_Red(dc_red - (float)raw_red);
                sample_tick_ms += SAMPLE_PERIOD_MS;

                if (dc_ir > 40000.0f && dc_ir < 250000.0f) {
                    finger_detected = 1;
                    if (ir_filt > ir_max)   ir_max = ir_filt;
                    if (ir_filt < ir_min)   ir_min = ir_filt;
                    if (red_filt > red_max) red_max = red_filt;
                    if (red_filt < red_min) red_min = red_filt;
                } else {
                    finger_detected = 0;
                    display_bpm = 0;
                    display_spo2 = 0;
                    peak_armed = 0;
                    beat_cnt = 0;
                    beat_idx = 0;
                    min_rr_ms = 350u;
                    bpm_smooth = 0.0f;
                    spo2_smooth = 0.0f;
                    peak_amp_avg = 50.0f;
                    ir_max = red_max = -1e6f;
                    ir_min = red_min = 1e6f;
                    BandPass_Reset();
                }

                if (beat_cnt >= 2) {
                    uint32_t sum_prev = 0;
                    for (uint8_t i = 0; i < beat_cnt; i++) sum_prev += beat_intervals[i];
                    uint32_t avg_prev = sum_prev / beat_cnt;
                    min_rr_ms = (avg_prev * 55u) / 100u;
                    if (min_rr_ms < 300u) min_rr_ms = 300u;
                    if (min_rr_ms > 600u) min_rr_ms = 600u;
                }

                float thresh = 0.6f * peak_amp_avg;
                if (thresh < 20.0f) thresh = 20.0f;
                if (thresh > 80.0f) thresh = 80.0f;

                if (finger_detected && (ir_prev2 < ir_prev1) && (ir_prev1 >= ir_filt) &&
                    (ir_prev1 > thresh) && (!peak_armed || (sample_tick_ms - last_peak_ms >= min_rr_ms))) {

                    peak_amp_avg = 0.7f * peak_amp_avg + 0.3f * ir_prev1;
                    bool valid_beat = false;

                    if (!peak_armed) {
                        peak_armed = 1;
                        last_peak_ms = sample_tick_ms;
                        last_beat_wall = HAL_GetTick();
                        valid_beat = true;
                    } else {
                        uint32_t dt = sample_tick_ms - last_peak_ms;
                        if (dt >= 350u && dt <= 1500u) {
                            last_peak_ms = sample_tick_ms;
                            last_beat_wall = HAL_GetTick();
                            beat_intervals[beat_idx] = (uint16_t)dt;
                            beat_idx = (beat_idx + 1u) % BEAT_BUF_SIZE;
                            if (beat_cnt < BEAT_BUF_SIZE) beat_cnt++;

                            uint32_t sum_dt = 0;
                            for (uint8_t i = 0; i < beat_cnt; i++) sum_dt += beat_intervals[i];
                            float bpm = 60000.0f / (float)(sum_dt / beat_cnt);
                            if (bpm >= 40.0f && bpm <= 160.0f && beat_cnt >= 3u) {
                                bpm_smooth = (bpm_smooth < 1.0f) ? bpm : (0.8f * bpm_smooth + 0.2f * bpm);
                                display_bpm = (uint8_t)(bpm_smooth + 0.5f);
                            }
                            valid_beat = true;
                        } else if (dt > 1500u) {
                            last_peak_ms = sample_tick_ms;
                            last_beat_wall = HAL_GetTick();
                        }
                    }

                    if (valid_beat) {
                        float ir_ac  = ir_max - ir_min;
                        float red_ac = red_max - red_min;
                        if (ir_ac > 10.0f && dc_ir > 10000.0f && dc_red > 10000.0f) {
                            float R = (red_ac / dc_red) / (ir_ac / dc_ir);
                            float spo2 = 110.0f - 25.0f * R;
                            if (spo2 > 99.0f) spo2 = 99.0f;
                            if (spo2 < 80.0f) spo2 = 80.0f;
                            spo2_smooth = (spo2_smooth < 1.0f) ? spo2 : (0.8f * spo2_smooth + 0.2f * spo2);
                            display_spo2 = (uint8_t)(spo2_smooth + 0.5f);
                        }
                        ir_max = ir_min = ir_filt;
                        red_max = red_min = red_filt;
                        UI_DrawHeartBeat(true);
                        heart_icon_on = true;
                        beat_led_tick = HAL_GetTick();
                    }
                }

                ir_prev2 = ir_prev1;
                ir_prev1 = ir_filt;

                int16_t ppg_plot = 0;
                if (finger_detected) {
                    int32_t scaled = (int32_t)(ir_filt * PPG_PLOT_SCALE);
                    if (scaled > 48)  scaled = 48;
                    if (scaled < -48) scaled = -48;
                    ppg_plot = (int16_t)scaled;
                }
                UI_DrawWavePoint(ppg_plot);
                ESP01_AddWaveSample(ppg_plot);
            }
            UI_UpdateFingerStatus(finger_detected != 0);
        }

        if (heart_icon_on && (HAL_GetTick() - beat_led_tick > 120u)) {
            UI_DrawHeartBeat(false);
            heart_icon_on = false;
        }
        if (finger_detected && peak_armed && (HAL_GetTick() - last_beat_wall > 3500u)) {
            display_bpm = 0;
            bpm_smooth = 0.0f;
            beat_cnt = 0;
            peak_armed = 0;
        }
        if (HAL_GetTick() - last_ui_tick >= 250u) {
            last_ui_tick = HAL_GetTick();
            if (finger_detected) {
                if (display_bpm > 0 && display_bpm != prev_ui_bpm) {
                    prev_ui_bpm = display_bpm;
                    UI_UpdateBPM(display_bpm);
                }
                if (display_spo2 > 0 && display_spo2 != prev_ui_spo2) {
                    prev_ui_spo2 = display_spo2;
                    UI_UpdateSpO2(display_spo2);
                }
            } else {
                prev_ui_bpm = 0;
                prev_ui_spo2 = 0;
            }
        }

        ESP01_ProcessMQTT(display_bpm, display_spo2, finger_detected);
        UI_UpdateNetStatus(ESP01_GetStatus());
    }
}

static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSI_DIV2;
    osc.PLL.PLLMUL = RCC_PLL_MUL16; /* 64 MHz */
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2) != HAL_OK) Error_Handler();
}

static void MX_SPI1_Init(void)
{
    hspi1.Instance = SPI1;
    hspi1.Init.Mode = SPI_MODE_MASTER;
    hspi1.Init.Direction = SPI_DIRECTION_2LINES;
    hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
    hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
    hspi1.Init.NSS = SPI_NSS_SOFT;
    hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8; /* 8 Mbps */
    hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    hspi1.Init.CRCPolynomial = 10;
    if (HAL_SPI_Init(&hspi1) != HAL_OK) Error_Handler();
}

static void MX_I2C1_Init(void)
{
    hi2c1.Instance = I2C1;
    hi2c1.Init.ClockSpeed = 100000;
    hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
    hi2c1.Init.OwnAddress1 = 0;
    hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
    hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c1.Init.OwnAddress2 = 0;
    hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
    if (HAL_I2C_Init(&hi2c1) != HAL_OK) Error_Handler();
}

static void MX_USART1_UART_Init(void)
{
    huart1.Instance = USART1;
    huart1.Init.BaudRate = 115200;
    huart1.Init.WordLength = UART_WORDLENGTH_8B;
    huart1.Init.StopBits = UART_STOPBITS_1;
    huart1.Init.Parity = UART_PARITY_NONE;
    huart1.Init.Mode = UART_MODE_TX_RX;
    huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart1) != HAL_OK) Error_Handler();
}

static void MX_DMA_Init(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();
    HAL_NVIC_SetPriority(SysTick_IRQn, 1, 0);
    HAL_NVIC_SetPriority(DMA1_Channel3_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel3_IRQn);
}

static void MX_GPIO_Init(void)
{
    GPIO_InitTypeDef io = {0};
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    HAL_GPIO_WritePin(GPIOA, LED_PIN_Pin | BUZ_PIN_Pin | TFT_DC_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOA, TFT_RST_Pin | TFT_CS_Pin, GPIO_PIN_SET);

    io.Pin = LED_PIN_Pin | BUZ_PIN_Pin;
    io.Mode = GPIO_MODE_OUTPUT_PP;
    io.Pull = GPIO_NOPULL;
    io.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &io);

    io.Pin = TFT_DC_Pin | TFT_RST_Pin | TFT_CS_Pin;
    io.Mode = GPIO_MODE_OUTPUT_PP;
    io.Pull = GPIO_NOPULL;
    io.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &io);

    io.Pin = MAX_INT_Pin;
    io.Mode = GPIO_MODE_INPUT;
    io.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(MAX_INT_GPIO_Port, &io);
}

void Error_Handler(void)
{
    __disable_irq();
    while (1) {}
}
