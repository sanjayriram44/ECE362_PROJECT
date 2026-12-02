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

    //Initialize i2C, set gpio mode and initialize gyroscope
    i2c_init(I2C_PORT, 100000);
    gpio_set_function(SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(SDA_PIN);
    gpio_pull_up(SCL_PIN);
    sleep_ms(500);
    gyro_init(I2C_PORT);
    //Initialize SD card
    init_sdcard_io();
     static FATFS fs;
        if(f_mount(&fs, "", 1) != FR_OK) {
        for(;;);
         }
    if (!audio_start("AUDN.WAV")) {          // <-- here
    printf("can't open AUDN.WAV\n");
    }

    int16_t accel_raw[3];
     float bass = 0, mid = 0, treble = 0;
    float pitch, roll;
    absolute_time_t next_gyro = get_absolute_time();
    bool was_on = false;

    //basic method to read - loop gyro read, update accel_raw, and calculate data
    
    //roll will be most useful data for this project!
    for (;;) {
     bool on = gpio_get(39);
    if (on && !was_on) audio_resume();      // pin just went 0 -> 1
    was_on = on;

    if (on && audio_update(&bass, &mid, &treble)) {
    other_function(bass, mid, treble);
    }
      //  calculate_orientation(accel_raw, &pitch, &roll);
        // Print Pitch and Roll
      //  printf("Pitch: %.2f° | Roll: %.2f° \n", pitch, roll);

       // sleep_ms(100);
         if (absolute_time_diff_us(get_absolute_time(), next_gyro) <= 0) {
            if (gyro_read_raw(I2C_PORT, accel_raw)) {
                calculate_orientation(accel_raw, &pitch, &roll);
                printf("Pitch: %.2f | Roll: %.2f\n", pitch, roll);
            }
            next_gyro = delayed_by_ms(next_gyro, 100);
        }
    }
}