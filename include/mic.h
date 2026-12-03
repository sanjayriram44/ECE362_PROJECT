#pragma once
/*
 * mic.h - MAX9814 audio front end (ADC + FIFO + DMA + FFT + beat detect).
 *
 * Usage in main.c:
 *     #include "mic.h"
 *     mic_init();                       // once, after stdio_init_all()
 *     while (1) {
 *         audio_features_t f;
 *         if (mic_poll(&f)) {           // true once per 16 ms block
 *             mic_log(&f);              // prints to the serial terminal
 *             // later: use f.beat and f.loudest for the sand
 *         }
 *         ... other work ...
 *     }
 */
#include <stdint.h>
#include <stdbool.h>

#define MIC_NUM_BANDS 3
#define MIC_BAND_BASS   0   /* red   */
#define MIC_BAND_MID    1   /* green */
#define MIC_BAND_TREBLE 2   /* blue  */

typedef struct {
    uint16_t loudness;                 /* average |x|, bigger = louder        */
    uint8_t  loudest;                  /* MIC_BAND_BASS / _MID / _TREBLE      */
    bool     beat;                     /* true for exactly one block per beat */
    float    bass_energy;              /* raw bass strength (for tuning)      */
    float    mid_energy;               /* raw mid strength                    */
    float    treble_energy;            /* raw treble strength                 */
    float    ratio[MIC_NUM_BANDS];     /* each band vs its own running average */
    float    bass_pct;                 /* 0..100, same format as the SD path  */
    float    mid_pct;
    float    treble_pct;
} audio_features_t;

void mic_init(void);
/* Processes a finished block if there is one. Returns true and fills *out
 * when new results are available, false otherwise (call again later). */
bool mic_poll(audio_features_t *out);
/* Prints a readable status line to the terminal (~15 lines/s) and a
 * "<<< BEAT" marker on beats. Call with every result from mic_poll(). */
void mic_log(const audio_features_t *f);