#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    spi_host_device_t spi_host;
    gpio_num_t pin_sck;
    gpio_num_t pin_mosi;
    gpio_num_t pin_cs;
    gpio_num_t pin_dc;
    gpio_num_t pin_rst;
    int clock_speed_hz;
    uint8_t rotation;
} st7735_config_t;

/* Initialize once, using a dedicated SPI bus. Configuration is copied. */
esp_err_t st7735_init(const st7735_config_t *config);
esp_err_t st7735_fill(uint16_t color);
esp_err_t st7735_draw_pixel(int16_t x, int16_t y, uint16_t color);
esp_err_t st7735_draw_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
esp_err_t st7735_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
esp_err_t st7735_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);

/* Character cell: 6x8 pixels times scale (1..3), opaque background. */
esp_err_t st7735_draw_char(int16_t x, int16_t y, char ch, uint8_t scale, uint16_t fg, uint16_t bg);
esp_err_t st7735_draw_text(int16_t x, int16_t y, const char *text, uint8_t scale, uint16_t fg, uint16_t bg);

/* 0: verified landscape; 1..3: successive quarter turns. Redraw after change. */
esp_err_t st7735_set_rotation(uint8_t rotation);
uint16_t st7735_get_width(void);
uint16_t st7735_get_height(void);


/* ASCII and precomposed Turkish UTF-8 characters. Returns 0 for unsupported
 * input or end of string. The existing font uses uppercase glyphs. */
static inline size_t st7735_utf8_char_size(const char *s) {
    unsigned a=(unsigned char)s[0];
    if(a>=32 && a<=126) return 1;
    if(a!=0xC3 && a!=0xC4 && a!=0xC5) return 0;
    unsigned b=(unsigned char)s[1];
    if(a==0xC3 && (b==0x87 || b==0xA7 || b==0x96 || b==0xB6 ||
                  b==0x9C || b==0xBC)) return 2;
    if(a==0xC4 && (b>=0x9E && b<=0xB1) &&
                  (b==0x9E || b==0x9F || b==0xB0 || b==0xB1)) return 2;
    if(a==0xC5 && (b==0x9E || b==0x9F)) return 2;
    return 0;
}
/* Character count (not byte count); unsupported input consumes one byte. */
static inline size_t st7735_text_length(const char *s) {
    size_t count=0;
    while(*s) {
        size_t n=st7735_utf8_char_size(s);
        s+=n?n:1;
        count++;
    }
    return count;
}

#ifdef __cplusplus
}
#endif
