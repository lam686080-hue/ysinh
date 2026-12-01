#ifndef FILTER_H
#define FILTER_H

void BandPass_Init(void);
void BandPass_Reset(void);
float BandPass_IR(float input);
float BandPass_Red(float input);

#endif /* FILTER_H */
