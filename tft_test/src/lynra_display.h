#pragma once
#include "st7735.h"
#include <stdbool.h>
typedef enum { LYNRA_RUN, LYNRA_STOP, LYNRA_MANUAL } lynra_mode_t;
typedef struct {
    lynra_mode_t mode;
    uint8_t inputs, outputs;
    bool wifi, ble;
    uint32_t seconds_of_day;
} lynra_display_state_t;
/* Call from one task only, after st7735_init. */
esp_err_t lynra_display_set_rotation(uint8_t rotation);
esp_err_t lynra_display_update(const lynra_display_state_t *state);
