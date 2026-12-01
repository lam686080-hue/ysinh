#ifndef UI_TFT_H
#define UI_TFT_H

#include <stdint.h>
#include <stdbool.h>

void UI_InitLayout(void);
void UI_UpdateBPM(uint8_t bpm);
void UI_UpdateSpO2(uint8_t spo2);
void UI_DrawWavePoint(int16_t ppg_offset);
void UI_UpdateFingerStatus(bool finger);
void UI_DrawHeartBeat(bool active);
void UI_UpdateNetStatus(const char *status);

#endif /* UI_TFT_H */
