#ifndef FILTER_H
#define FILTER_H

#include <math.h>

typedef struct {
    float prev_input;
    float prev_output;
    float alpha;
} HighPassFilter;

typedef struct {
    float prev_output;
    float alpha;
} LowPassFilter;

void HPF_Init(HighPassFilter *f, float cutoff, float fs);
void LPF_Init(LowPassFilter *f, float cutoff, float fs);
float HPF_Update(HighPassFilter *f, float input);
float LPF_Update(LowPassFilter *f, float input);

void BandPass_Init(void);
void BandPass_Reset(void);
float BandPass_IR(float input);
float BandPass_Red(float input);

#endif /* FILTER_H */
