#include "st7735.h"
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
    for(unsigned r=config.rotation;;r=(r+1)%4) {
        E(st7735_set_rotation(r));
        int w=st7735_get_width(), h=st7735_get_height();
        E(st7735_fill(BG));
        E(st7735_draw_rect(0,0,w,h,WHITE));
        E(st7735_fill_rect(2,2,10,10,RED));
        E(st7735_fill_rect(w-12,2,10,10,GREEN));
        E(st7735_fill_rect(2,h-12,10,10,BLUE));
        E(st7735_fill_rect(w-12,h-12,10,10,YELLOW));
        E(st7735_draw_text((w-60)/2,16,"LYNRA",2,WHITE,BG));
        E(st7735_draw_text((w-84)/2,34,"CONTROL",2,CYAN,BG));
        char label[24];
        snprintf(label,sizeof label,"ROT %u",r*90);
        E(st7735_draw_text((w-6*(int)strlen(label))/2,58,label,1,WHITE,BG));
        snprintf(label,sizeof label,"%d X %d",w,h);
        E(st7735_draw_text((w-6*(int)strlen(label))/2,70,label,1,WHITE,BG));
        E(st7735_draw_text((w-54)/2,85,"RUN",3,GREEN,BG));
        E(st7735_draw_text(-3,h-25,"CLIP",1,CYAN,BG));
        E(st7735_draw_text(w-15,h-25,"CLIP",1,CYAN,BG));
        vTaskDelay(pdMS_TO_TICKS(4000));
    }
}
