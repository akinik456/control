#include "lynra_display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#define E(x) ESP_ERROR_CHECK(x)
#define BG 0x0000
#define WHITE 0xFFFF
#define RED 0xF800
#define GREEN 0x07E0
#define BLUE 0x001F
#define YELLOW 0xFFE0
#define CYAN 0x07FF
void app_main(void) {
    const st7735_config_t config = {
        .spi_host = SPI3_HOST,
        .pin_sck = GPIO_NUM_18,
        .pin_mosi = GPIO_NUM_23,
        .pin_cs = GPIO_NUM_5,
        .pin_dc = GPIO_NUM_19,
        .pin_rst = GPIO_NUM_13,
        .clock_speed_hz = 10000000,
        .rotation = 0
    };
    E(st7735_init(&config));
    for(unsigned t=0;;t++) {
        if(t%24==0) E(lynra_display_set_rotation((t/24)%4));
        const lynra_display_state_t state = {
            .mode=(t/8)%3,
            .inputs=(t+5)%16,
            .outputs=(t/2+3)%16,
            .wifi=(t/12)%2==0,
            .ble=(t/10)%2==0,
            .seconds_of_day=(45930u+t)%86400u
        };
        E(lynra_display_update(&state));
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
