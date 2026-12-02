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

void init_spi_sdcard() {
    // fill in.
    gpio_set_function(SD_MISO, GPIO_FUNC_SPI);
    gpio_set_function(SD_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(SD_SCK, GPIO_FUNC_SPI);
    gpio_init(SD_CS);
    gpio_set_dir(SD_CS, GPIO_OUT);
    gpio_put(SD_CS, 1);

    spi_init((SET_SPIO_NUMB), 400000);
    spi_set_format((SET_SPIO_NUMB), 8, 0, 0, SPI_MSB_FIRST);

}

void disable_sdcard() {
    // fill in.
     gpio_put(SD_CS, 1);
     uint8_t ff = 0xFF;
    spi_write_blocking((SET_SPIO_NUMB), &ff, 1);
    gpio_set_function(SD_MOSI, GPIO_FUNC_SIO);
    gpio_set_dir(SD_MOSI, GPIO_OUT);
    gpio_put(SD_MOSI, 1);
}

void enable_sdcard() {
    // fill in.
    gpio_put(SD_CS, 0);
    gpio_set_function(SD_MOSI, GPIO_FUNC_SPI);
}

void sdcard_io_high_speed() {
    // fill in.
    spi_set_baudrate((SET_SPIO_NUMB), 12000000);
}

void init_sdcard_io() {
    // fill in.
    init_spi_sdcard();
    disable_sdcard();
}

    static FIL aud_f;
    static bool aud_open = false;
    static float lp1 = 0, lp2 = 0;
    static absolute_time_t aud_next;

// Temporary stand-in for your teammate's function (prints the values)
void other_function(float bass, float mid, float treble)
{
    printf("bass %3.0f  mid %3.0f  treble %3.0f\r\n", bass, mid, treble);
}

bool audio_start(const char *filename)
{
    if (f_open(&aud_f, filename, FA_READ) != FR_OK) return false;
    f_lseek(&aud_f, 44);                 // skip the WAV header
    lp1 = 0;                             // reset the filters
    lp2 = 0;
    aud_next = get_absolute_time();      // first slice is due right now
    aud_open = true;
    return true;
}
// Call this over and over. It does nothing until a slice is due (every 32 ms).
// When it does analyze a slice, it fills in the three percentages and returns true.
bool audio_update(float *bass, float *mid, float *treble)
{
    if (!aud_open) return false;

    // Not time for the next slice yet? Leave right away.
    if (absolute_time_diff_us(get_absolute_time(), aud_next) > 0)
        return false;

    int16_t buffer[512];
    UINT br;
    if (f_read(&aud_f, buffer, sizeof buffer, &br) != FR_OK || br == 0) {
        f_lseek(&aud_f, 44);             // song ended: go back to the start
        return false;
    }

    int n = br / 2;
    float sb = 0, sm = 0, st = 0;
    for (int i = 0; i < n; i++) {
        float x = buffer[i];
        lp1 += .0935f * (x - lp1);
        lp2 += .625f * (x - lp2);
        sb += fabsf(lp1);
        sm += fabsf(lp2 - lp1);
        st += fabsf(x - lp2);
    }
    sm *= 2;
    st *= 4;

    float total = sb + sm + st;
    *bass = 0;  *mid = 0;  *treble = 0;
    if (total > 1.0f) {
        *bass   = 100.0f * sb / total;
        *mid    = 100.0f * sm / total;
        *treble = 100.0f * st / total;
    }

    aud_next = delayed_by_ms(aud_next, 32);   // schedule the next slice
    return true;
}

int main() {
    stdio_init_all();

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

    //basic method to read - loop gyro read, update accel_raw, and calculate data
    
    //roll will be most useful data for this project!
    for (;;) {
        if (audio_update(&bass, &mid, &treble)) {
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