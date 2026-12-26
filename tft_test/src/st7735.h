#pragma once
#include <stdint.h>
#include "esp_err.h"
esp_err_t st7735_init(void);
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
