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

// Call when audio turns back on, so it doesn't try to catch up on missed time
void audio_resume(void)
{
    aud_next = get_absolute_time();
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