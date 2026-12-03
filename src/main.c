// #include <stdio.h>
// #include "pico/stdlib.h"
// #include "hardware/i2c.h"
// #include "gyro.h"
// #include "hardware/spi.h"
// #include "ff.h"
// #include "diskio.h"
// #include <string.h>
// #include <math.h>
// #include <stdbool.h>
// #include "mic.h"                        // NEW: microphone

// #define I2C_PORT i2c0
// #define SDA_PIN 28
// #define SCL_PIN 29

// #define GYRO_ADDR 0x18
// #define REG_CTRL_1 0x20
// #define REG_CTRL_4 0x23
// #define REG_OUT 0x28

// #define SD_MISO 32
// #define SD_CS 33
// #define SD_SCK 34
// #define SD_MOSI 35
// #define SET_SPIO_NUMB spi0

// // Functions that live in the other file
// void init_sdcard_io(void);
// bool audio_start(const char *filename);
// bool audio_update(float *bass, float *mid, float *treble);
// void other_function(float bass, float mid, float treble);
// void audio_resume(void);

// void init_gpio() {
//     gpio_init(39);
//     gpio_set_dir(39, GPIO_IN);
//     gpio_pull_down(39);
// }

// int main() {
//     stdio_init_all();
//     init_gpio();
//     mic_init();                         // NEW: start mic capture (GP40)

//     //Initialize i2C, set gpio mode and initialize gyroscope
//     i2c_init(I2C_PORT, 100000);
//     gpio_set_function(SDA_PIN, GPIO_FUNC_I2C);
//     gpio_set_function(SCL_PIN, GPIO_FUNC_I2C);
//     gpio_pull_up(SDA_PIN);
//     gpio_pull_up(SCL_PIN);
//     sleep_ms(500);
//     gyro_init(I2C_PORT);

//     //Initialize SD card
//     init_sdcard_io();
//     static FATFS fs;
//     bool sd_ok = false;                 // NEW: no longer halts if the card is missing
//     if (f_mount(&fs, "", 1) != FR_OK) {
//         printf("no SD card - mic only\n");
//     } else if (!audio_start("AUDN.WAV")) {
//         printf("can't open AUDN.WAV\n");
//     } else {
//         sd_ok = true;
//     }

//     int16_t accel_raw[3];
//     float bass = 0, mid = 0, treble = 0;
//     float pitch, roll;
//     absolute_time_t next_gyro = get_absolute_time();
//     bool was_on = false;

//     //roll will be most useful data for this project!
//     for (;;) {
//         bool on = gpio_get(39);
//         if (on && !was_on) audio_resume();      // pin just went 0 -> 1
//         was_on = on;

//         // switch ON: the SD file drives other_function
//         if (on && sd_ok && audio_update(&bass, &mid, &treble)) {
//             other_function(bass, mid, treble);
//         }

//         // NEW: mic runs all the time (logs every block)
//         audio_features_t f;
//         if (mic_poll(&f)) {
//             mic_log(&f);
//             // switch OFF: the mic drives other_function (same 0..100 percent format)
//             if (!on) other_function(f.bass_pct, f.mid_pct, f.treble_pct);
//         }

//         if (absolute_time_diff_us(get_absolute_time(), next_gyro) <= 0) {
//             if (gyro_read_raw(I2C_PORT, accel_raw)) {
//                 calculate_orientation(accel_raw, &pitch, &roll);
//                 printf("Pitch: %.2f | Roll: %.2f\n", pitch, roll);
//             }
//             next_gyro = delayed_by_ms(next_gyro, 100);
//         }
//     }
// }

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "gyro.h"
#include "hardware/spi.h"
#include "ff.h"
#include "diskio.h"
#include <string.h>
#include <math.h>
#include <stdbool.h>
#include "mic.h"

/* ---------- LOG / TEST OPTIONS ---------- */
#define LOG_EVERY_MIC       8   /* one [MIC] line per 8 mic blocks (~8 lines/s)   */
#define LOG_EVERY_SD        4   /* one [SD] line per 4 SD slices   (~8 lines/s)   */
#define LOG_MIC_BARS        0   /* 1 = also print the bar graph lines from mic.c  */
#define LOG_GYRO            0   /* 1 = print pitch/roll (10 lines/s)              */
#define CALL_OTHER_FUNCTION 0   /* 1 = really call other_function() (LED matrix)  */
/* ---------------------------------------- */

#define I2C_PORT i2c0
#define SDA_PIN 28
#define SCL_PIN 29

#define GYRO_ADDR 0x18
#define REG_CTRL_1 0x20
#define REG_CTRL_4 0x23
#define REG_OUT 0x28

#define SD_MISO 32
#define SD_CS 33
#define SD_SCK 34
#define SD_MOSI 35
#define SET_SPIO_NUMB spi0

// Functions that live in the other file
void init_sdcard_io(void);
bool audio_start(const char *filename);
bool audio_update(float *bass, float *mid, float *treble);
void other_function(float bass, float mid, float treble);
void audio_resume(void);

void init_gpio() {
    gpio_init(39);
    gpio_set_dir(39, GPIO_IN);
    gpio_pull_down(39);
}

int main() {
    stdio_init_all();
    init_gpio();
    mic_init();                         // start mic capture (GP40)

    //Initialize i2C, set gpio mode and initialize gyroscope
    i2c_init(I2C_PORT, 100000);
    gpio_set_function(SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(SDA_PIN);
    gpio_pull_up(SCL_PIN);
    sleep_ms(500);
    gyro_init(I2C_PORT);

    //Initialize SD card (a missing card no longer halts the program)
    init_sdcard_io();
    static FATFS fs;
    bool sd_ok = false;
    if (f_mount(&fs, "", 1) != FR_OK) {
        printf("no SD card - mic only\n");
    } else if (!audio_start("AUDN.WAV")) {
        printf("can't open AUDN.WAV\n");
    } else {
        sd_ok = true;
    }

    int16_t accel_raw[3];
    float bass = 0, mid = 0, treble = 0;
    float pitch, roll;
    absolute_time_t next_gyro = get_absolute_time();
    bool was_on = false;
    bool first = true;
    int  sd_n = 0, mic_n = 0;
    bool beat_latch = false;            // a mic beat happened since the last [MIC] line

    for (;;) {
        bool on = gpio_get(39);

        // Announce the switch state at boot and every time it changes
        if (first || on != was_on) {
            printf("\n=== SWITCH %s -> %s drives the matrix%s ===\n",
                   on ? "ON " : "OFF",
                   on ? "SD file" : "MIC",
                   (on && !sd_ok) ? "  (WARNING: no SD audio available)" : "");
            first = false;
        }
        if (on && !was_on) audio_resume();      // pin just went 0 -> 1
        was_on = on;

        // ---- SD path (switch ON) ----
        if (on && sd_ok && audio_update(&bass, &mid, &treble)) {
#if CALL_OTHER_FUNCTION
            other_function(bass, mid, treble);
#endif
            if (++sd_n >= LOG_EVERY_SD) {
                sd_n = 0;
                printf("[SD  -> matrix] bass %3.0f  mid %3.0f  treble %3.0f\n",
                       bass, mid, treble);
            }
        }

        // ---- mic path (always running; drives the matrix only when switch OFF) ----
        audio_features_t f;
        if (mic_poll(&f)) {
#if LOG_MIC_BARS
            mic_log(&f);
#endif
            if (f.beat) beat_latch = true;
#if CALL_OTHER_FUNCTION
            if (!on) other_function(f.bass_pct, f.mid_pct, f.treble_pct);
#endif
            if (++mic_n >= LOG_EVERY_MIC) {
                mic_n = 0;
                printf("[MIC %s] bass %3.0f  mid %3.0f  treble %3.0f  | loud %4u | top %-6s%s\n",
                       on ? "idle    " : "-> matrix",
                       f.bass_pct, f.mid_pct, f.treble_pct,
                       (unsigned)f.loudness,
                       f.loudness < 8 ? "quiet"
                         : (f.loudest == MIC_BAND_BASS ? "bass"
                         : (f.loudest == MIC_BAND_MID  ? "mid" : "treble")),
                       beat_latch ? "  <<< BEAT" : "");
                beat_latch = false;
            }
        }

        // ---- gyro ----
        if (absolute_time_diff_us(get_absolute_time(), next_gyro) <= 0) {
            if (gyro_read_raw(I2C_PORT, accel_raw)) {
                calculate_orientation(accel_raw, &pitch, &roll);
#if LOG_GYRO
                printf("Pitch: %.2f | Roll: %.2f\n", pitch, roll);
#endif
            }
            next_gyro = delayed_by_ms(next_gyro, 100);
        }
    }
}