#include "st7735.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
void app_main(void) {
    ESP_ERROR_CHECK(st7735_init());
    const uint16_t colors[]={0xF800,0x07E0,0x001F,0xFFFF,0x0000};
    const char *names[]={"RED","GREEN","BLUE","WHITE","BLACK"};
    while(1) for(int i=0;i<5;i++) {
        ESP_LOGI("TFT_TEST","%s",names[i]);
        ESP_ERROR_CHECK(st7735_fill(colors[i]));
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}
