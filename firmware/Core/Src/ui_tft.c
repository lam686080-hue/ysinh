#include "ui_tft.h"
#include "ili9341.h"
#include "fonts.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WAVE_X_MIN      10
#define WAVE_X_MAX      310
#define WAVE_X_DRAW_MAX (WAVE_X_MAX - 1)
#define WAVE_Y_MIN      105
#define WAVE_Y_MAX      230
#define WAVE_Y_CENTER   170
#define WAVE_STEP       2
#define WAVE_GAP_WIDTH  4u

static uint16_t wave_x_curr = WAVE_X_MIN;
static uint16_t wave_y_prev = WAVE_Y_CENTER;
static int8_t last_finger_state = -1;
static char last_net_status[24] = "";

void UI_InitLayout(void)
{
    wave_x_curr = WAVE_X_MIN;
    wave_y_prev = WAVE_Y_CENTER;
    last_finger_state = -1;
    last_net_status[0] = '\0';

    ILI9341_FillScreen(BLACK);
    ILI9341_DrawText("PATIENT MONITOR - MAX30102", 20, 5, CYAN, BLACK, Font_7x10);

    ILI9341_FillRectangleDMA(10, 25, 145, 70, RED);
    ILI9341_FillRectangleDMA(12, 27, 141, 66, BLACK);
    ILI9341_DrawText("HEART RATE", 18, 30, RED, BLACK, Font_7x10);
    ILI9341_DrawText("BPM", 115, 70, RED, BLACK, Font_7x10);

    ILI9341_FillRectangleDMA(165, 25, 145, 70, GREEN);
    ILI9341_FillRectangleDMA(167, 27, 141, 66, BLACK);
    ILI9341_DrawText("SpO2", 175, 30, GREEN, BLACK, Font_7x10);
    ILI9341_DrawText("%", 290, 70, GREEN, BLACK, Font_7x10);

    ILI9341_FillRectangleDMA(WAVE_X_MIN - 2, WAVE_Y_MIN - 2,
                             (WAVE_X_MAX - WAVE_X_MIN) + 4, (WAVE_Y_MAX - WAVE_Y_MIN) + 4, YELLOW);
    ILI9341_FillRectangleDMA(WAVE_X_MIN, WAVE_Y_MIN,
                             (WAVE_X_MAX - WAVE_X_MIN), (WAVE_Y_MAX - WAVE_Y_MIN), BLACK);
    ILI9341_DrawText("PPG WAVE", WAVE_X_MIN + 5, WAVE_Y_MIN + 5, YELLOW, BLACK, Font_7x10);

    UI_UpdateBPM(0);
    UI_UpdateSpO2(0);
}

static void UI_DrawMetricValue(uint16_t x, uint8_t value, uint16_t color)
{
    char buf[8];
    if (value == 0) {
        snprintf(buf, sizeof(buf), "---");
    } else {
        snprintf(buf, sizeof(buf), "%3u", value);
    }
    ILI9341_DrawText(buf, x, 48, color, BLACK, Font_16x26);
}

void UI_UpdateBPM(uint8_t bpm)
{
    UI_DrawMetricValue(30, bpm, WHITE);
}

void UI_UpdateSpO2(uint8_t spo2)
{
    UI_DrawMetricValue(185, spo2, WHITE);
}

void UI_DrawWavePoint(int16_t ppg_offset)
{
    int16_t y_new = WAVE_Y_CENTER - ppg_offset;
    if (y_new < WAVE_Y_MIN + 18) y_new = WAVE_Y_MIN + 18;
    if (y_new > WAVE_Y_MAX - 4)  y_new = WAVE_Y_MAX - 4;

    if (wave_x_curr == WAVE_X_MIN) {
        wave_y_prev = (uint16_t)y_new;
    }

    uint16_t y_erase = WAVE_Y_MIN + 16;
    uint16_t h_erase = (WAVE_Y_MAX - WAVE_Y_MIN - 17);

    uint16_t x1 = wave_x_curr + WAVE_STEP;
    if (x1 > WAVE_X_DRAW_MAX) x1 = WAVE_X_DRAW_MAX;

    uint16_t erase_start = (wave_x_curr == WAVE_X_MIN) ? WAVE_X_MIN : (uint16_t)(wave_x_curr + 1);
    uint16_t erase_end = x1 + WAVE_GAP_WIDTH;
    if (erase_end > WAVE_X_DRAW_MAX) erase_end = WAVE_X_DRAW_MAX;

    if (erase_end >= erase_start) {
        ILI9341_FillRectangleDMA(erase_start, y_erase,
                                 (uint16_t)(erase_end - erase_start + 1), h_erase, BLACK);
    }

    ILI9341_DrawLine(wave_x_curr, wave_y_prev, x1, (uint16_t)y_new, GREEN);
    if (abs((int)y_new - (int)wave_y_prev) > WAVE_STEP) {
        if (x1 < WAVE_X_DRAW_MAX) {
            ILI9341_DrawLine((uint16_t)(wave_x_curr + 1), wave_y_prev, (uint16_t)(x1 + 1), (uint16_t)y_new, GREEN);
        } else {
            ILI9341_DrawLine((uint16_t)(wave_x_curr - 1), wave_y_prev, (uint16_t)(x1 - 1), (uint16_t)y_new, GREEN);
        }
    } else {
        ILI9341_DrawLine(wave_x_curr, (uint16_t)(wave_y_prev - 1), x1, (uint16_t)(y_new - 1), GREEN);
    }

    wave_y_prev = (uint16_t)y_new;
    wave_x_curr = (x1 >= WAVE_X_DRAW_MAX) ? WAVE_X_MIN : x1;
}

void UI_UpdateFingerStatus(bool finger)
{
    int8_t state = finger ? 1 : 0;
    if (state == last_finger_state) return;
    last_finger_state = state;

    uint16_t y_erase = WAVE_Y_MIN + 16;
    uint16_t h_erase = (WAVE_Y_MAX - WAVE_Y_MIN - 17);
    ILI9341_FillRectangleDMA(WAVE_X_MIN, y_erase, (WAVE_X_MAX - WAVE_X_MIN), h_erase, BLACK);
    wave_x_curr = WAVE_X_MIN;
    wave_y_prev = WAVE_Y_CENTER;

    if (!finger) {
        UI_UpdateBPM(0);
        UI_UpdateSpO2(0);
        ILI9341_DrawText("PLACE FINGER ON SENSOR", 75, WAVE_Y_CENTER - 5, YELLOW, BLACK, Font_7x10);
    }
}

void UI_DrawHeartBeat(bool active)
{
    ILI9341_FillRectangleDMA(95, 30, 8, 8, active ? RED : BLACK);
}

void UI_UpdateNetStatus(const char *status)
{
    if (status == NULL || strcmp(status, last_net_status) == 0) return;
    snprintf(last_net_status, sizeof(last_net_status), "%s", status);

    ILI9341_FillRectangleDMA(140, WAVE_Y_MIN + 5, 165, 12, BLACK);
    uint16_t col = (strstr(status, "ONLINE") != NULL) ? GREEN : YELLOW;
    ILI9341_DrawText(status, 140, WAVE_Y_MIN + 5, col, BLACK, Font_7x10);
}
