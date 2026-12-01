#include "filter.h"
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

static HighPassFilter hpf_ir, hpf_red;
static LowPassFilter  lpf_ir, lpf_red;

static void HPF_Init(HighPassFilter *f, float cutoff, float fs)
{
    f->prev_input = 0.0f;
    f->prev_output = 0.0f;
    f->alpha = expf(-2.0f * 3.14159265f * cutoff / fs);
}

static float HPF_Update(HighPassFilter *f, float input)
{
    float out = f->alpha * (f->prev_output + input - f->prev_input);
    f->prev_input = input;
    f->prev_output = out;
    return out;
}

static void LPF_Init(LowPassFilter *f, float cutoff, float fs)
{
    f->prev_output = 0.0f;
    f->alpha = 1.0f - expf(-2.0f * 3.14159265f * cutoff / fs);
}

static float LPF_Update(LowPassFilter *f, float input)
{
    float out = f->prev_output + f->alpha * (input - f->prev_output);
    f->prev_output = out;
    return out;
}

/* 0.5 - 4.5 Hz passband at fs = 25 Hz (30 - 270 BPM physiological range) */
void BandPass_Init(void)
{
    HPF_Init(&hpf_ir,  0.5f, 25.0f);
    LPF_Init(&lpf_ir,  4.5f, 25.0f);
    HPF_Init(&hpf_red, 0.5f, 25.0f);
    LPF_Init(&lpf_red, 4.5f, 25.0f);
}

void BandPass_Reset(void)
{
    hpf_ir.prev_input = hpf_ir.prev_output = lpf_ir.prev_output = 0.0f;
    hpf_red.prev_input = hpf_red.prev_output = lpf_red.prev_output = 0.0f;
}

float BandPass_IR(float input)
{
    return LPF_Update(&lpf_ir, HPF_Update(&hpf_ir, input));
}

float BandPass_Red(float input)
{
    return LPF_Update(&lpf_red, HPF_Update(&hpf_red, input));
}
