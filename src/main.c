#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "gyro.h"

#define I2C_PORT i2c0
#define SDA_PIN 28
#define SCL_PIN 29

#define GYRO_ADDR 0x18
#define REG_CTRL_1 0x20
#define REG_CTRL_4 0x23
#define REG_OUT 0x28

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

    int16_t accel_raw[3];
    float pitch, roll;

    //basic method to read - loop gyro read, update accel_raw, and calculate data
    
    //roll will be most useful data for this project!
    for (;;) {
        if (!gyro_read_raw(I2C_PORT, accel_raw)) {
            sleep_ms(100);
            continue;
        }

        calculate_orientation(accel_raw, &pitch, &roll);

        // Print Pitch and Roll
        printf("Pitch: %.2f° | Roll: %.2f° \n", pitch, roll);

        sleep_ms(100);
    }
}