#include "st7735.h"
#include <stddef.h>
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define PIN_DC 19
#define PIN_RST 13
#define WIDTH 160
#define HEIGHT 128
#define X_OFFSET 0
#define Y_OFFSET 0
#define TRY(x) do { esp_err_t e = (x); if(e != ESP_OK) return e; } while(0)
#define PIN_CS 5
#define PIN_SCK 18
#define PIN_MOSI 23
static void delay_ms(unsigned ms) { vTaskDelay(pdMS_TO_TICKS(ms)+1); }
static spi_device_handle_t spi;
static esp_err_t send(int dc, const void *data, size_t len) {
    if (!len) return ESP_OK;
    gpio_set_level(PIN_DC, dc);
    spi_transaction_t t = {.length = len * 8, .tx_buffer = data};
    return spi_device_polling_transmit(spi, &t);
}
static esp_err_t cmd(uint8_t c, const uint8_t *data, size_t n) {
    TRY(send(0, &c, 1));
    return send(1, data, n);
}
esp_err_t st7735_init(void) {
    gpio_config_t g = {.pin_bit_mask = (1ULL << PIN_DC) | (1ULL << PIN_RST), .mode = GPIO_MODE_OUTPUT};
    TRY(gpio_config(&g));
    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI, .miso_io_num = -1,
        .sclk_io_num = PIN_SCK, .quadwp_io_num = -1,
        .quadhd_io_num = -1, .max_transfer_sz = 64
    };
    spi_device_interface_config_t dev = {
        .clock_speed_hz = 10000000, .mode = 0,
        .spics_io_num = PIN_CS, .queue_size = 1
    };
    TRY(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_DISABLED));
    TRY(spi_bus_add_device(SPI3_HOST, &dev, &spi));
    TRY(gpio_set_level(PIN_RST, 1)); delay_ms(10);
    TRY(gpio_set_level(PIN_RST, 0)); delay_ms(20);
    TRY(gpio_set_level(PIN_RST, 1)); delay_ms(120);
    TRY(cmd(0x01,0,0)); delay_ms(150);
    TRY(cmd(0x11,0,0)); delay_ms(150);
    TRY(cmd(0xB1,(uint8_t[]){0x01,0x2C,0x2D},3));
    TRY(cmd(0xB4,(uint8_t[]){0x07},1));
    TRY(cmd(0xC0,(uint8_t[]){0xA2,0x02,0x84},3));
    TRY(cmd(0xC1,(uint8_t[]){0xC5},1));
    TRY(cmd(0xC5,(uint8_t[]){0x0E},1));
    TRY(cmd(0x36,(uint8_t[]){0xA8},1));
    TRY(cmd(0x3A,(uint8_t[]){0x05},1));
    TRY(cmd(0x20,0,0));
    TRY(cmd(0x13,0,0)); delay_ms(10);
    TRY(cmd(0x29,0,0)); delay_ms(100);
    return ESP_OK;
}
esp_err_t st7735_fill(uint16_t color) {
    uint8_t x[]={0,X_OFFSET,0,X_OFFSET+WIDTH-1};
    uint8_t y[]={0,Y_OFFSET,0,Y_OFFSET+HEIGHT-1};
    TRY(cmd(0x2A,x,4)); TRY(cmd(0x2B,y,4)); TRY(cmd(0x2C,0,0));
    uint8_t line[WIDTH*2];
    for(int i=0;i<WIDTH;i++){line[2*i]=color>>8;line[2*i+1]=color;}
    // Preserve original transfer boundaries for comparison.
    for(int j=0;j<HEIGHT;j++) for(int i=0;i<sizeof(line);i+=64) {
        size_t n=sizeof(line)-i; if(n>64)n=64;
        TRY(send(1,line+i,n));
    }
    return ESP_OK;
}
