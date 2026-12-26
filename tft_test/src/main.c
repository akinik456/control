#include "lynra_display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define E(x) ESP_ERROR_CHECK(x)

/* Only the application decides what page to display and for how long. */
typedef enum { DEMO_STANDARD, DEMO_CUSTOM, DEMO_MIX } demo_policy_t;
static const demo_policy_t policy=DEMO_MIX;
static const unsigned standard_seconds=1, custom_seconds=2;

void app_main(void) {
    const st7735_config_t config={
        .spi_host=SPI3_HOST,.pin_sck=GPIO_NUM_18,.pin_mosi=GPIO_NUM_23,
        .pin_cs=GPIO_NUM_5,.pin_dc=GPIO_NUM_19,.pin_rst=GPIO_NUM_13,
        .clock_speed_hz=10000000,.rotation=0
    };
    E(st7735_init(&config));
    const lynra_field_config_t production={
        .title="ÜRETİM",.unit="ADET",.type=LYNRA_VALUE_UINT32,.font_size=3,.color=0x07E0
    };
    const lynra_field_config_t hours={
        .title="ÇALIŞMA",.unit="SAAT",.type=LYNRA_VALUE_FLOAT,.decimals=1,.font_size=3,.color=0x07FF
    };
    const lynra_field_config_t signed_value={
        .title="DEĞİŞİM",.unit="ADET",.type=LYNRA_VALUE_INT32,.font_size=2,.color=0xFFE0
    };
    const lynra_field_config_t enabled={
        .title="SENSÖR",.type=LYNRA_VALUE_BOOL,.font_size=2,.color=0x07E0
    };
    const lynra_field_config_t message={
        .title="GİRİŞ",.type=LYNRA_VALUE_TEXT,.font_size=2,.color=0xFFFF
    };
    E(lynra_display_config_field(0,&production));
    E(lynra_display_config_field(1,&hours));
    E(lynra_display_config_field(2,&signed_value));
    E(lynra_display_config_field(3,&enabled));
    static const lynra_layout_t layouts[]={LYNRA_LAYOUT_1,LYNRA_LAYOUT_2,LYNRA_LAYOUT_3,LYNRA_LAYOUT_4};
    /* Each orientation: 6 s per layout, total 24 s. */
    TickType_t tick=xTaskGetTickCount();
    for(unsigned t=0;;t++) {
        if(t%24==0) {
            E(lynra_display_set_rotation((t/24)%4));
            E(lynra_display_config_field(3,((t/24)&1)?&message:&enabled));
        }
        if(t%6==0) E(lynra_display_set_layout(layouts[(t/6)%4]));
        /* Hold the main value for two ticks and change its color independently. */
        E(lynra_display_set_uint32(0,1248u+t/2));
        E(lynra_display_set_color(0,(t%3==2)?0xF800:0x07E0));
        E(lynra_display_set_float(1,128.5f+(float)t/10.0f));
        E(lynra_display_set_int32(2,(int32_t)(t%21)-10));
        if((t/24)&1) E(lynra_display_set_text(3,(t&1)?"AÇIK":"KAPALI"));
        else E(lynra_display_set_bool(3,(t&1)!=0));
        const lynra_display_state_t state={
            .mode=(t/8)%3,.inputs=(t+5)%16,.outputs=(t/2+3)%16,
            .wifi=(t/12)%2==0,.ble=(t/10)%2==0,
            .seconds_of_day=(45930u+t)%86400u
        };
        lynra_screen_t page=LYNRA_SCREEN_STANDARD;
        if(policy==DEMO_CUSTOM ||
           (policy==DEMO_MIX && t%(standard_seconds+custom_seconds)>=standard_seconds))
            page=LYNRA_SCREEN_CUSTOM;
        E(lynra_display_update(&state));
        E(lynra_display_show(page));
        vTaskDelayUntil(&tick,pdMS_TO_TICKS(5000));
    }
}
