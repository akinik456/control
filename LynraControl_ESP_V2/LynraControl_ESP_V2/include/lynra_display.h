#pragma once
#include "st7735.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { LYNRA_RUN, LYNRA_STOP, LYNRA_MANUAL, LYNRA_PROGRAMMING, LYNRA_TEST } lynra_mode_t;
#define LYNRA_CLOCK_UNAVAILABLE UINT32_MAX
typedef struct {
    lynra_mode_t mode;
    uint8_t inputs, outputs;
    bool wifi, ble;
    uint32_t seconds_of_day; /* 0..86399 or LYNRA_CLOCK_UNAVAILABLE */
} lynra_display_state_t;
/* Call from one task only, after st7735_init. */
esp_err_t lynra_display_set_rotation(uint8_t rotation);
esp_err_t lynra_display_update(const lynra_display_state_t *state);

/* All calls belong to the same display task. No timers or motor dependencies.
 * Setters cache copied data; update() renders the selected page.
 * show() switches immediately when a standard state has been supplied.
 * After rotation, call update() to redraw. */
typedef enum {
    LYNRA_SCREEN_STANDARD = 0, LYNRA_SCREEN_CUSTOM
} lynra_screen_t;
typedef enum {
    LYNRA_LAYOUT_1 = 1, LYNRA_LAYOUT_2 = 2, LYNRA_LAYOUT_3 = 3, LYNRA_LAYOUT_4 = 4
} lynra_layout_t;
typedef enum {
    LYNRA_VALUE_UINT32, LYNRA_VALUE_INT32, LYNRA_VALUE_FLOAT,
    LYNRA_VALUE_BOOL, LYNRA_VALUE_TEXT
} lynra_value_type_t;

#define LYNRA_FIELD_COUNT 4
#define LYNRA_TITLE_MAX 24
#define LYNRA_UNIT_MAX 12
#define LYNRA_TEXT_MAX 32
/* Up to two UTF-8 bytes per supported glyph, plus NUL. */
#define LYNRA_TITLE_CAP (2*LYNRA_TITLE_MAX+1)
#define LYNRA_UNIT_CAP (2*LYNRA_UNIT_MAX+1)
#define LYNRA_TEXT_CAP (2*LYNRA_TEXT_MAX+1)
typedef struct {
    char title[LYNRA_TITLE_CAP]; /* ASCII / Turkish UTF-8, 24 glyphs max */
    char unit[LYNRA_UNIT_CAP];  /* Optional, 12 glyphs max */
    lynra_value_type_t type;
    uint8_t decimals;          /* 0..6, applied to FLOAT */
    uint8_t font_size;         /* 1..3, maximum scale; automatically shrinks */
    uint16_t color;            /* RGB565 value color */
} lynra_field_config_t;

esp_err_t lynra_display_show(lynra_screen_t screen);
/* Select and render with fresh state in one operation; draws only target page. */
esp_err_t lynra_display_update_page(lynra_screen_t screen, const lynra_display_state_t *state);
esp_err_t lynra_display_set_layout(lynra_layout_t layout);
/* Reconfiguring a field clears its previous value. Index: 0..3. */
esp_err_t lynra_display_config_field(uint8_t index, const lynra_field_config_t *config);
esp_err_t lynra_display_set_uint32(uint8_t index, uint32_t value);
esp_err_t lynra_display_set_int32(uint8_t index, int32_t value);
esp_err_t lynra_display_set_float(uint8_t index, float value);
esp_err_t lynra_display_set_bool(uint8_t index, bool value);
esp_err_t lynra_display_set_text(uint8_t index, const char *value);
esp_err_t lynra_display_clear_field_value(uint8_t index);
/* Cache color only; preserves field value and config. Render on update/show. */
esp_err_t lynra_display_set_color(uint8_t index, uint16_t color);

#ifdef __cplusplus
}
#endif
