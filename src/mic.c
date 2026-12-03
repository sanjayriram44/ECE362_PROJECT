/*
 * mic.c - MAX9814 mic -> ADC -> FIFO -> DMA (ping-pong) -> FFT -> bands + beat
 *
 * Per 16 ms block (256 samples at 16 kHz):
 *   1. DMA has already filled a buffer (no CPU work for sampling).
 *   2. Subtract the mean (the mic's resting level).
 *   3. Loudness = average |x|.
 *   4. Hann window, then 256-point real FFT (kiss_fft).
 *   5. Add FFT magnitudes into 3 bands: bass, mid, treble.
 *   6. Compare each band to its own running average.
 *   7. Beat = bass well above its average AND rising, with a cooldown.
 *
 * Wiring (Adafruit MAX9814): Vdd -> 3V3, GND -> GND, Out -> GP40 (ADC0),
 *   Gain -> 3V3 (40 dB), AR -> unconnected.
 *
 * Needs kiss_fft in lib/kissfft/ (see bottom of this file).
 */

 #include <stdio.h>
 #include <stdint.h>
 #include <stdbool.h>
 #include <math.h>
 #include "pico/stdlib.h"
 #include "hardware/adc.h"
 #include "hardware/dma.h"
 #include "hardware/irq.h"
 #include "kiss_fftr.h"
 #include "mic.h"
 
 /* ---------- LOG OPTIONS ---------- */
 #define SHOW_EVERY      4    /* print every 4th block (~15 lines/s) */
 #define BAR_MAX         16   /* bar width */
 #define QUIET_LOUDNESS  8    /* below this the room counts as quiet (log + zero percentages) */
 /* --------------------------------- */
 
 static uint32_t worst_us = 0;   /* slowest block so far (for the log) */
 
 /* ---------- CHANGE THESE (hardware) ---------- */
 #define MIC_GPIO     40      /* RP2350B (QFN-80): GPIO40..47 are ADC inputs 0..7 */
 #define MIC_ADC_CH   0       /* GPIO40 -> ADC0, GPIO41 -> ADC1, ... */
 #define SAMPLE_RATE  16000   /* samples per second */
 #define N            256     /* samples per block (power of 2): 16 ms */
 /* --------------------------------------------- */
 
 /* ---------- TUNE THESE (audio) ---------- */
 /* Band edges are FFT bin numbers. Bin width = SAMPLE_RATE / N = 62.5 Hz.
  * Bin k is centered at k * 62.5 Hz. If you change N or SAMPLE_RATE,
  * recompute these. (inclusive ranges) */
 #define BASS_LO      1       /*   62 Hz */
 #define BASS_HI      4       /*  250 Hz */
 #define MID_LO       5       /*  312 Hz */
 #define MID_HI       32      /* 2000 Hz */
 #define TREB_LO      33      /* 2062 Hz */
 #define TREB_HI      127     /* ~7940 Hz */
 
 #define AVG_ALPHA            0.02f  /* running average speed (~0.8 s memory) */
 #define BEAT_RATIO           1.5f   /* bass must be 1.5x its average */
 #define BEAT_MIN_BASS        3000.0f/* ignore "beats" below this (room noise). TUNE */
 #define BEAT_RISE            1.3f   /* bass must also be rising vs the previous block */
 #define BEAT_COOLDOWN_BLOCKS 8      /* 8 x 16 ms = 128 ms between beats */
 /* ---------------------------------------- */
 
 #define ADC_CLK_HZ   48000000u
 #define NBINS        (N / 2 + 1)
 #define PI_F         3.14159265f
 
 enum { BAND_BASS = MIC_BAND_BASS, BAND_MID = MIC_BAND_MID,
        BAND_TREBLE = MIC_BAND_TREBLE, NUM_BANDS = MIC_NUM_BANDS };
 static const char *band_name[NUM_BANDS] = { "BASS(red)", "MID(green)", "TREBLE(blue)" };
 
 /* ---------------- DMA / ADC capture ---------------- */
 
 static uint16_t buf[2][N];
 static int dma_ch[2];
 static volatile int ready_buf = -1;
 
 static void dma_irq_handler(void) {
     for (int i = 0; i < 2; i++) {
         if (dma_channel_get_irq0_status(dma_ch[i])) {
             dma_channel_acknowledge_irq0(dma_ch[i]);
             /* Re-arm; the other channel's chain restarts this one later. */
             dma_channel_set_write_addr(dma_ch[i], buf[i], false);
             dma_channel_set_trans_count(dma_ch[i], N, false);
             ready_buf = i;
         }
     }
 }
 
 static void adc_setup(void) {
     adc_init();
     adc_gpio_init(MIC_GPIO);
     adc_select_input(MIC_ADC_CH);
     adc_fifo_setup(true, true, 1, false, false);
     adc_set_clkdiv((float)ADC_CLK_HZ / SAMPLE_RATE - 1.0f);
 }
 
 static void dma_setup(void) {
     dma_ch[0] = dma_claim_unused_channel(true);
     dma_ch[1] = dma_claim_unused_channel(true);
 
     for (int i = 0; i < 2; i++) {
         dma_channel_config c = dma_channel_get_default_config(dma_ch[i]);
         channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
         channel_config_set_read_increment(&c, false);
         channel_config_set_write_increment(&c, true);
         channel_config_set_dreq(&c, DREQ_ADC);
         channel_config_set_chain_to(&c, dma_ch[1 - i]);
         dma_channel_configure(dma_ch[i], &c, buf[i], &adc_hw->fifo, N, false);
         dma_channel_set_irq0_enabled(dma_ch[i], true);
     }
     /* Shared handler: coexists with any other DMA IRQ 0 user (e.g. SD card). */
     irq_add_shared_handler(DMA_IRQ_0, dma_irq_handler,
                            PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
     irq_set_enabled(DMA_IRQ_0, true);
 }
 
 /* ---------------- FFT / analysis ---------------- */
 
 static kiss_fftr_cfg  fft_cfg;
 static float          hann[N];
 static float          fft_in[N];
 static kiss_fft_cpx   fft_out[NBINS];
 static float          band_avg[NUM_BANDS];
 static bool           primed = false;
 static int            beat_cooldown = 0;
 static float          prev_bass = 0.0f;
 
 static void audio_init(void) {
     for (int i = 0; i < N; i++)
         hann[i] = 0.5f * (1.0f - cosf(2.0f * PI_F * i / (N - 1)));
     fft_cfg = kiss_fftr_alloc(N, 0, NULL, NULL);   /* allocates once at startup */
 }
 
 static float band_sum(int lo, int hi) {
     float e = 0.0f;
     for (int k = lo; k <= hi; k++)
         e += sqrtf(fft_out[k].r * fft_out[k].r + fft_out[k].i * fft_out[k].i);
     return e;
 }
 
 static void process_block(const uint16_t *s, audio_features_t *f) {
     /* 1. mean = resting level */
     uint32_t sum = 0;
     for (int i = 0; i < N; i++) sum += s[i];
     float mean = (float)sum / N;
 
     /* 2. loudness + windowed, centered samples for the FFT */
     float acc = 0.0f;
     for (int i = 0; i < N; i++) {
         float x = (float)s[i] - mean;
         acc += fabsf(x);
         fft_in[i] = x * hann[i];
     }
     f->loudness = (uint16_t)(acc / N);
 
     /* 3. FFT: N real samples -> N/2+1 complex bins */
     kiss_fftr(fft_cfg, fft_in, fft_out);
 
     /* 4. band energies */
     float e[NUM_BANDS];
     e[BAND_BASS]   = band_sum(BASS_LO, BASS_HI);
     e[BAND_MID]    = band_sum(MID_LO,  MID_HI);
     e[BAND_TREBLE] = band_sum(TREB_LO, TREB_HI);
     f->mid_energy    = e[BAND_MID];
     f->treble_energy = e[BAND_TREBLE];
 
     if (!primed) {                       /* seed averages on the first block */
         for (int b = 0; b < NUM_BANDS; b++) band_avg[b] = e[b];
         primed = true;
     }
 
     /* 5. each band relative to its own average -> loudest band */
     int loudest = 0;
     float best = 0.0f;
     for (int b = 0; b < NUM_BANDS; b++) {
         float r = e[b] / (band_avg[b] + 1.0f);
         f->ratio[b] = r;
         if (r > best) { best = r; loudest = b; }
     }
     f->loudest = (uint8_t)loudest;
 
     /* Percent split (same format as the SD path). Uses ratio[] so the
      * bands are balanced, and sends zeros when the room is quiet. */
     float rsum = f->ratio[BAND_BASS] + f->ratio[BAND_MID] + f->ratio[BAND_TREBLE];
     if (f->loudness >= QUIET_LOUDNESS && rsum > 0.01f) {
         f->bass_pct   = 100.0f * f->ratio[BAND_BASS]   / rsum;
         f->mid_pct    = 100.0f * f->ratio[BAND_MID]    / rsum;
         f->treble_pct = 100.0f * f->ratio[BAND_TREBLE] / rsum;
     } else {
         f->bass_pct = f->mid_pct = f->treble_pct = 0.0f;
     }
 
     /* 6. beat: bass well above its average, with a cooldown */
     f->bass_energy = e[BAND_BASS];
     f->beat = false;
     if (beat_cooldown > 0) {
         beat_cooldown--;
     } else if (e[BAND_BASS] > BEAT_RATIO * band_avg[BAND_BASS] &&
                e[BAND_BASS] > BEAT_RISE * prev_bass &&      /* onset, not a held note */
                e[BAND_BASS] > BEAT_MIN_BASS) {
         f->beat = true;
         beat_cooldown = BEAT_COOLDOWN_BLOCKS;
     }
     prev_bass = e[BAND_BASS];
 
     /* 7. update running averages AFTER the beat test */
     for (int b = 0; b < NUM_BANDS; b++)
         band_avg[b] += AVG_ALPHA * (e[b] - band_avg[b]);
 }
 
 /* ---------------- public API ---------------- */
 
 void mic_init(void) {
     audio_init();
     adc_setup();
     adc_fifo_drain();
     dma_setup();
     dma_channel_start(dma_ch[0]);
     adc_run(true);
 }
 
 bool mic_poll(audio_features_t *out) {
     if (ready_buf < 0) return false;
     int b = ready_buf;
     ready_buf = -1;
 
     uint32_t t0 = time_us_32();
     process_block(buf[b], out);
     uint32_t dt = time_us_32() - t0;
     if (dt > worst_us) worst_us = dt;
     return true;
 }
 
 void mic_log(const audio_features_t *f) {
     static int  show_counter = 0;
     static int  stat_counter = 0;
     static bool beat_latch = false;      /* beat seen since the last printed line */
 
     if (f->beat) beat_latch = true;
     if (++show_counter < SHOW_EVERY) return;
     show_counter = 0;
 
     char bars[NUM_BANDS][BAR_MAX + 1];
     for (int k = 0; k < NUM_BANDS; k++) {
         int n = (int)(f->ratio[k] * 4.0f);       /* 4 '#' = normal for that band */
         if (n > BAR_MAX) n = BAR_MAX;
         int i = 0;
         for (; i < n; i++)       bars[k][i] = '#';
         for (; i < BAR_MAX; i++) bars[k][i] = '.';
         bars[k][BAR_MAX] = '\0';
     }
 
     const char *top = (f->loudness < QUIET_LOUDNESS) ? "quiet" : band_name[f->loudest];
 
     printf("B %s  M %s  T %s | loud=%4u | top=%-12s | %s\n",
            bars[0], bars[1], bars[2], (unsigned)f->loudness, top,
            beat_latch ? "<<< BEAT" : "");
     beat_latch = false;
 
     if (++stat_counter >= 30) {                  /* timing report every ~2 s */
         stat_counter = 0;
         printf("   (slowest block so far: %u us of 16000 us available)\n",
                (unsigned)worst_us);
     }
 }
 
 /*
  * SETUP: kiss_fft must be in lib/kissfft/ (its own sub-folder, PlatformIO
  * only builds libraries that live in a sub-folder of lib/):
  *   kiss_fft.c kiss_fft.h kiss_fftr.c kiss_fftr.h _kiss_fft_guts.h
  *   kiss_fft_log.h COPYING
  *
  * TUNING: BEAT_MIN_BASS is the number to tune. Read bass in a quiet room,
  * then on a real kick drum, and set it between the two.
  */