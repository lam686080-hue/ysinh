/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "main.h"
#include "ili9341.h"
#include "fonts.h"
#include "max30102.h"
#include "filter.h"
#include "esp01.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define IR_DC_THRESHOLD 100000
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
SPI_HandleTypeDef hspi1;
DMA_HandleTypeDef hdma_spi1_tx;
UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */
// Khung ve song nhip tim tren man TFT
#define WAVE_X_MIN      10
#define WAVE_X_MAX      310
#define WAVE_X_DRAW_MAX (WAVE_X_MAX - 1)
#define WAVE_Y_MIN      105
#define WAVE_Y_MAX      230
#define WAVE_Y_MID      167
#define WAVE_Y_BASE     198
#define WAVE_STEP       3

static uint16_t wave_x_curr = WAVE_X_MIN;
static uint16_t wave_y_prev = WAVE_Y_BASE;

// Mau xung nhip tim 14 diem (25Hz - 40ms/mau), kich hoat theo dinh nhip tim tu MAX30102
#define ECG_SHAPE_LEN 14u
static const int8_t ecg_shape[ECG_SHAPE_LEN] = {
    5, 10, 5,
    0,
    -11, 64, -22,
    0, 0,
    10, 19, 15, 6,
    0
};
static uint8_t ecg_playing = 0;
static uint8_t ecg_idx = 0;
static float ecg_amp = 1.0f;

// Cac bien xu ly tin hieu PPG
static uint32_t ir = 0, red = 0;
static float dc_ir = 0.0f, dc_red = 0.0f;
static float ac_ir = 0.0f, ac_red = 0.0f;
static float alpha = 0.1f;

static float ir_filtered = 0.0f;
static float red_filtered = 0.0f;

static float ir_prev2 = 0.0f;
static float ir_prev1 = 0.0f;
static float ir_current = 0.0f;

static uint32_t last_peak_time = 0;
static uint8_t peak_detected = 0;

static float BPM = 0.0f;
static uint8_t display_bpm = 0;
static uint8_t display_spo2 = 0;
static uint8_t finger_detected = 0;

static float red_ac_peak = 0.0f;
static float ir_ac_peak = 0.0f;

// Bo dem tinh trung binh 8 chu ky nhip
#define BEAT_BUF_SIZE 8
#define SAMPLE_PERIOD_MS 40u /* 100Hz / 4 = 25Hz */
static uint16_t beat_intervals[BEAT_BUF_SIZE] = {0};
static uint8_t beat_idx = 0;
static uint8_t beat_cnt = 0;
static float peak_amplitude_recent = 50.0f;
static uint32_t sample_tick_ms = 0;
static uint32_t last_beat_wall_ms = 0;
static float bpm_smooth = 0.0f;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_SPI1_Init(void);
static void MX_USART1_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
// Khởi tạo khung giao diện cố định
void UI_InitLayout(void) {
    ILI9341_FillScreen(BLACK);

    // Tiêu đề
    ILI9341_DrawText("PATIENT MONITOR - MAX30102", 20, 5, CYAN, BLACK, Font_7x10);

    // Khung BPM (Màu đỏ)
    ILI9341_FillRectangleDMA(10, 25, 145, 70, RED);
    ILI9341_FillRectangleDMA(12, 27, 141, 66, BLACK);
    ILI9341_DrawText("HEART RATE", 18, 30, RED, BLACK, Font_7x10);
    ILI9341_DrawText("BPM", 115, 70, RED, BLACK, Font_7x10);

    // Khung SpO2 (Màu xanh lá)
    ILI9341_FillRectangleDMA(165, 25, 145, 70, GREEN);
    ILI9341_FillRectangleDMA(167, 27, 141, 66, BLACK);
    ILI9341_DrawText("SPO2", 175, 30, GREEN, BLACK, Font_7x10);
    ILI9341_DrawText("%", 290, 70, GREEN, BLACK, Font_7x10);

    // Khung sóng PPG (Màu vàng)
    ILI9341_FillRectangleDMA(WAVE_X_MIN - 2, WAVE_Y_MIN - 2, (WAVE_X_MAX - WAVE_X_MIN) + 4, (WAVE_Y_MAX - WAVE_Y_MIN) + 4, YELLOW);
    ILI9341_FillRectangleDMA(WAVE_X_MIN, WAVE_Y_MIN, (WAVE_X_MAX - WAVE_X_MIN), (WAVE_Y_MAX - WAVE_Y_MIN), BLACK);
    ILI9341_DrawText("HEART WAVE", WAVE_X_MIN + 5, WAVE_Y_MIN + 5, YELLOW, BLACK, Font_7x10);
}

// Cập nhật số liệu BPM
void UI_UpdateBPM(uint8_t bpm) {
    char buf[10];
    if (bpm == 0) {
        sprintf(buf, "---");
    } else {
        sprintf(buf, "%3d", bpm);
    }
    ILI9341_DrawText(buf, 30, 48, WHITE, BLACK, Font_16x26);
}

// Cập nhật số liệu SpO2
void UI_UpdateSpO2(uint8_t spo2) {
    char buf[10];
    if (spo2 == 0) {
        sprintf(buf, "---");
    } else {
        sprintf(buf, "%3d", spo2);
    }
    ILI9341_DrawText(buf, 185, 48, WHITE, BLACK, Font_16x26);
}

#define WAVE_GAP_WIDTH 4u

// Ve tung diem song quet ngang tren man TFT
void UI_DrawWavePoint(int16_t ecg_val) {
    int16_t y_new = WAVE_Y_BASE - ecg_val;
    if (y_new < WAVE_Y_MIN + 18) y_new = WAVE_Y_MIN + 18;
    if (y_new > WAVE_Y_MAX - 4)  y_new = WAVE_Y_MAX - 4;

    uint16_t h_erase = (WAVE_Y_MAX - WAVE_Y_MIN - 17);
    uint16_t y_erase = WAVE_Y_MIN + 16;

    uint16_t x1 = wave_x_curr + WAVE_STEP;
    if (x1 > WAVE_X_DRAW_MAX) {
        x1 = WAVE_X_DRAW_MAX;
    }

    // Xoa cot phia truoc dau ve
    uint16_t erase_start = (wave_x_curr == WAVE_X_MIN) ? WAVE_X_MIN : (uint16_t)(wave_x_curr + 1);
    uint16_t erase_end = x1 + WAVE_GAP_WIDTH;
    if (erase_end > WAVE_X_DRAW_MAX) {
        erase_end = WAVE_X_DRAW_MAX;
    }
    if (erase_end >= erase_start) {
        ILI9341_FillRectangleDMA(erase_start, y_erase, (uint16_t)(erase_end - erase_start + 1), h_erase, BLACK);
    }

    // Ve doan noi 2px
    ILI9341_DrawLine(wave_x_curr, wave_y_prev, x1, y_new, GREEN);
    ILI9341_DrawLine(wave_x_curr, (uint16_t)(wave_y_prev - 1), x1, (uint16_t)(y_new - 1), GREEN);

    wave_y_prev = y_new;
    if (x1 >= WAVE_X_DRAW_MAX) {
        wave_x_curr = WAVE_X_MIN;
    } else {
        wave_x_curr = x1;
    }
}

static bool last_finger_state = true;

void UI_UpdateFingerStatus(bool finger) {
    if (finger != last_finger_state) {
        last_finger_state = finger;
        if (!finger) {
            UI_UpdateBPM(0);
            UI_UpdateSpO2(0);
            ILI9341_DrawText("PLACE FINGER ON SENSOR", 75, WAVE_Y_MID - 5, YELLOW, BLACK, Font_7x10);
        } else {
            // Xóa dòng thông báo khi đã đặt ngón tay
            ILI9341_FillRectangleDMA(65, WAVE_Y_MID - 8, 190, 16, BLACK);
        }
    }
}

void UI_DrawHeartBeat(bool active) {
    uint16_t color = active ? RED : BLACK;
    ILI9341_FillRectangleDMA(95, 30, 8, 8, color);
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_SPI1_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */
  ILI9341_Init();
  UI_InitLayout();
  UI_UpdateBPM(0);
  UI_UpdateSpO2(0);

  // Khoi tao bo loc va cam bien MAX30102
  BandPass_Init();
  max30102_init();
  dc_ir = dc_red = 0;
  ir_prev1 = ir_prev2 = 0;
  UI_UpdateFingerStatus(false);
  ILI9341_DrawText("WIFI: TIM MANG", 140, WAVE_Y_MIN + 5, YELLOW, BLACK, Font_7x10);
  bool esp_ok = ESP01_InitWiFi("lam", "1234567890");
  ILI9341_FillRectangleDMA(140, WAVE_Y_MIN + 5, 165, 12, BLACK);
  if (esp_ok) {
      ILI9341_DrawText("MQTT: ONLINE", 140, WAVE_Y_MIN + 5, GREEN, BLACK, Font_7x10);
  } else {
      ILI9341_DrawText(ESP01_GetStatus(), 140, WAVE_Y_MIN + 5, YELLOW, BLACK, Font_7x10);
  }
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  uint32_t last_ui_tick = 0;
  uint32_t last_fifo_poll = 0;
  uint32_t beat_anim_tick = 0;
  bool heart_on = false;
  uint8_t prev_ui_bpm = 255;
  uint8_t prev_ui_spo2 = 255;


  while (1)
  {
      bool data_ready = max30102_is_data_ready();
      if (!data_ready && (HAL_GetTick() - last_fifo_poll >= 15)) {
          last_fifo_poll = HAL_GetTick();
          if (max30102_available_samples() > 0) {
              data_ready = true;
          }
      }

      if (data_ready) {
          uint8_t samples = max30102_available_samples();
          if (samples == 0) samples = 1;
          if (samples > 2) samples = 2;

          for (uint8_t s = 0; s < samples; s++) {
              max30102_read_spo2(&red, &ir);

              // Tach thanh phan DC va AC
              dc_ir  += alpha * ((float)ir  - dc_ir);
              dc_red += alpha * ((float)red - dc_red);

              ac_ir  = dc_ir - (float)ir;
              ac_red = dc_red - (float)red;

              // Kiem tra co dat ngon tay hay khong dua tren muc DC kenh IR
              if (dc_ir > 40000.0f && dc_ir < 250000.0f) {
                  finger_detected = 1;
              } else {
                  finger_detected = 0;
                  BPM = 0;
                  display_bpm = 0;
                  display_spo2 = 0;
                  peak_detected = 0;
                  beat_cnt = 0;
                  beat_idx = 0;
                  bpm_smooth = 0.0f;
                  peak_amplitude_recent = 50.0f;
                  ecg_playing = 0;
                  ecg_idx = 0;
                  BandPass_Reset();
              }

              // Loc thong dai 0.5 - 4.5Hz
              ir_filtered = BandPass_IR(ac_ir);
              red_filtered = BandPass_Red(ac_red);

              ir_current = ir_filtered;
              sample_tick_ms += SAMPLE_PERIOD_MS;

              // Phat hien dinh nhip tim va tinh khoang cach giua 2 dinh
              float dynamic_threshold = 0.6f * peak_amplitude_recent;
              if (dynamic_threshold < 20.0f) dynamic_threshold = 20.0f;
              if (dynamic_threshold > 80.0f) dynamic_threshold = 80.0f;

              uint32_t now = sample_tick_ms;
              uint32_t min_rr_ms = 400;
              if (beat_cnt >= 2) {
                  uint32_t sum_prev = 0;
                  for (uint8_t i = 0; i < beat_cnt; i++) {
                      sum_prev += beat_intervals[i];
                  }
                  uint32_t avg_prev = sum_prev / beat_cnt;
                  uint32_t adaptive_rr = (uint32_t)(0.55f * (float)avg_prev);
                  if (adaptive_rr > min_rr_ms) min_rr_ms = adaptive_rr;
                  if (min_rr_ms > 700) min_rr_ms = 700;
              }

              if (finger_detected && (ir_prev2 < ir_prev1) && (ir_prev1 >= ir_current) && (ir_prev1 > dynamic_threshold) &&
                  (!peak_detected || (now - last_peak_time >= min_rr_ms)))
              {
                  peak_amplitude_recent = 0.7f * peak_amplitude_recent + 0.3f * ir_prev1;
                  uint8_t trigger_ecg = 0;

                  if (peak_detected == 0)
                  {
                      last_peak_time = now;
                      last_beat_wall_ms = HAL_GetTick();
                      peak_detected = 1;
                      beat_cnt = 0;
                      beat_idx = 0;
                      bpm_smooth = 0.0f;
                      trigger_ecg = 1;
                  }
                  else
                  {
                      uint32_t delta_t = now - last_peak_time;

                      uint8_t accept_rr = 0;
                      if (delta_t >= 400 && delta_t <= 1500) {
                          if (beat_cnt < 2) {
                              accept_rr = 1;
                          } else {
                              uint32_t sum_dt0 = 0;
                              for (uint8_t i = 0; i < beat_cnt; i++) {
                                  sum_dt0 += beat_intervals[i];
                              }
                              uint32_t avg0 = sum_dt0 / beat_cnt;
                              /* Bo qua dinh phu qua ngan hoac nhip bi hut */
                              if (delta_t < (avg0 * 75u) / 100u) {
                                  accept_rr = 0;
                              } else if (delta_t > (avg0 * 16u) / 10u) {
                                  last_peak_time = now;
                                  last_beat_wall_ms = HAL_GetTick();
                                  accept_rr = 0;
                                  trigger_ecg = 1;
                              } else {
                                  accept_rr = 1;
                              }
                          }
                      } else if (delta_t > 1500) {
                          last_peak_time = now;
                          last_beat_wall_ms = HAL_GetTick();
                          trigger_ecg = 1;
                      }

                      if (accept_rr) {
                          trigger_ecg = 1;
                          last_peak_time = now;
                          last_beat_wall_ms = HAL_GetTick();
                          beat_intervals[beat_idx] = (uint16_t)delta_t;
                          beat_idx = (beat_idx + 1) % BEAT_BUF_SIZE;
                          if (beat_cnt < BEAT_BUF_SIZE) beat_cnt++;

                          uint32_t sum_dt = 0;
                          for (uint8_t i = 0; i < beat_cnt; i++) {
                              sum_dt += beat_intervals[i];
                          }
                          uint32_t avg_dt = sum_dt / beat_cnt;
                          float instant_bpm = 60000.0f / (float)avg_dt;

                          if (instant_bpm >= 40.0f && instant_bpm <= 150.0f && beat_cnt >= 3) {
                              if (bpm_smooth < 1.0f) {
                                  bpm_smooth = instant_bpm;
                              } else {
                                  bpm_smooth = 0.8f * bpm_smooth + 0.2f * instant_bpm;
                                  float max_step = 3.0f;
                                  if (bpm_smooth > (float)display_bpm + max_step && display_bpm > 0) {
                                      bpm_smooth = (float)display_bpm + max_step;
                                  }
                                  if (bpm_smooth < (float)display_bpm - max_step && display_bpm > 0) {
                                      bpm_smooth = (float)display_bpm - max_step;
                                  }
                              }
                              display_bpm = (uint8_t)(bpm_smooth + 0.5f);
                          }
                      }
                  }

                  if (trigger_ecg) {
                      ecg_playing = 1;
                      ecg_idx = 0;
                      float amp = 1.0f;
                      if (peak_amplitude_recent > 15.0f) {
                          amp = ir_prev1 / peak_amplitude_recent;
                          if (amp < 0.88f) amp = 0.88f;
                          if (amp > 1.08f) amp = 1.08f;
                      }
                      ecg_amp = amp;
                      UI_DrawHeartBeat(true);
                      heart_on = true;
                      beat_anim_tick = HAL_GetTick();
                  }

                  // Tinh SpO2 theo ty so R = (AC_red/DC_red) / (AC_ir/DC_ir)
                  red_ac_peak = fabsf(red_filtered);
                  ir_ac_peak  = fabsf(ir_filtered);
                  if (ir_ac_peak > 5.0f && dc_ir > 10000.0f && dc_red > 10000.0f) {
                      float R = (red_ac_peak / dc_red) / (ir_ac_peak / dc_ir);

                      float calc_spo2 = 110.0f - 25.0f * R;
                      if (calc_spo2 > 99.0f) calc_spo2 = 99.0f;
                      if (calc_spo2 < 85.0f) calc_spo2 = 85.0f;

                      if (display_spo2 == 0) {
                          display_spo2 = (uint8_t)(calc_spo2 + 0.5f);
                      } else {
                          display_spo2 = (uint8_t)(0.8f * display_spo2 + 0.2f * calc_spo2 + 0.5f);
                      }
                  }
              }

              ir_prev2 = ir_prev1;
              ir_prev1 = ir_current;

              // Cap nhat diem ve song len TFT va dua vao hang doi gui MQTT
              if (finger_detected) {
                  int16_t wave_val = 0;
                  if (ecg_playing) {
                      wave_val = (int16_t)((float)ecg_shape[ecg_idx] * ecg_amp);
                      ecg_idx++;
                      if (ecg_idx >= ECG_SHAPE_LEN) {
                          ecg_playing = 0;
                          ecg_idx = 0;
                      }
                  }
                  if (wave_val > 72)  wave_val = 72;
                  if (wave_val < -24) wave_val = -24;
                  ESP01_AddWaveSample(wave_val);
                  UI_DrawWavePoint(wave_val);
              } else {
                  ecg_playing = 0;
                  ecg_idx = 0;
                  ESP01_AddWaveSample(0);
                  UI_DrawWavePoint(0);
              }
          }

          // Cập nhật thông báo ngón tay
          UI_UpdateFingerStatus(finger_detected);
      }

      // Tắt biểu tượng nhịp tim sau 120ms
      if (heart_on && (HAL_GetTick() - beat_anim_tick > 120)) {
          UI_DrawHeartBeat(false);
          heart_on = false;
      }

      // Reset BPM nếu quá 3.5 giây không bắt được nhịp
      if (finger_detected && peak_detected && (HAL_GetTick() - last_beat_wall_ms > 3500)) {
          display_bpm = 0;
          bpm_smooth = 0.0f;
          beat_cnt = 0;
          beat_idx = 0;
          peak_detected = 0;
      }



      // Cap nhat so BPM va SpO2 len man TFT moi 250ms
      if (HAL_GetTick() - last_ui_tick >= 250) {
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

      // Gui du lieu len MQTT qua ESP-01
      ESP01_ProcessMQTT(display_bpm, display_spo2, finger_detected);

      // Cap nhat trang thai ket noi tren goc phai khung song
      static char last_disp_status[24] = "";
      const char* curr_status = ESP01_GetStatus();
      if (strcmp(curr_status, last_disp_status) != 0) {
          snprintf(last_disp_status, sizeof(last_disp_status), "%s", curr_status);
          ILI9341_FillRectangleDMA(140, WAVE_Y_MIN + 5, 165, 12, BLACK);
          if (strstr(curr_status, "ONLINE") != NULL) {
              ILI9341_DrawText(curr_status, 140, WAVE_Y_MIN + 5, GREEN, BLACK, Font_7x10);
          } else {
              ILI9341_DrawText(curr_status, 140, WAVE_Y_MIN + 5, YELLOW, BLACK, Font_7x10);
          }
      }

  /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI_DIV2;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL16;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks (HCLK = 64MHz, PCLK1 = 32MHz, PCLK2 = 64MHz)
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Channel3_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(SysTick_IRQn, 1, 0);
  HAL_NVIC_SetPriority(DMA1_Channel3_IRQn, 2, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel3_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{
  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */
}

static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, LED_PIN_Pin|BUZ_PIN_Pin|TFT_DC_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOA, TFT_RST_Pin|TFT_CS_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(GPIOB, MAX_SCL_Pin|MAX_SDA_Pin, GPIO_PIN_SET);

  /*Configure GPIO pins : LED_PIN_Pin BUZ_PIN_Pin */
  GPIO_InitStruct.Pin = LED_PIN_Pin|BUZ_PIN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : TFT_DC_Pin TFT_RST_Pin TFT_CS_Pin */
  GPIO_InitStruct.Pin = TFT_DC_Pin|TFT_RST_Pin|TFT_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : MAX_INT_Pin */
  GPIO_InitStruct.Pin = MAX_INT_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(MAX_INT_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : MAX_SCL_Pin MAX_SDA_Pin */
  GPIO_InitStruct.Pin = MAX_SCL_Pin|MAX_SDA_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_OD;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
