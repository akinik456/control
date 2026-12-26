#include "st7735.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdint.h>
#define BG 0x0000
#define WHITE 0xFFFF
#define CYAN 0x07FF
#define GREEN 0x07E0
#define RED 0xF800
#define YELLOW 0xFFE0
#define GRAY 0x8410
#define DARK 0x2104
#define E(x) ESP_ERROR_CHECK(x)
static void cell(int x,int y,char prefix,int index,int active,uint16_t color){
    char s[3]={prefix,(char)('1'+index),0};
    uint16_t bg=active?color:DARK;
    E(st7735_fill_rect(x,y,34,16,bg));
    E(st7735_draw_rect(x,y,34,16,active?color:GRAY));
    E(st7735_draw_text(x+11,y+4,s,1,active?BG:WHITE,bg));
}
static void wifi(int connected){
    uint16_t c=connected?GREEN:GRAY;
    E(st7735_fill_rect(137,1,19,15,BG));
    E(st7735_draw_line(138,6,146,1,c));
    E(st7735_draw_line(146,1,154,6,c));
    E(st7735_draw_line(141,9,146,6,c));
    E(st7735_draw_line(146,6,151,9,c));
    E(st7735_fill_rect(145,12,3,3,c));
}
static void state(unsigned mode){
    const char *names[]={"RUN","STOP","MANUAL"};
    const uint16_t colors[]={GREEN,RED,YELLOW};
    const int widths[]={54,72,108};
    E(st7735_fill_rect(0,21,160,25,BG));
    E(st7735_draw_text((160-widths[mode])/2,22,names[mode],3,colors[mode],BG));
}
void app_main(void){
    E(st7735_init());
    E(st7735_fill(BG));
    E(st7735_draw_text(6,5,"LYNRA CONTROL",1,WHITE,BG));
    E(st7735_draw_line(5,18,154,18,CYAN));
    E(st7735_draw_text(6,53,"INPUTS",1,GRAY,BG));
    E(st7735_draw_text(6,86,"OUTPUTS",1,GRAY,BG));
    E(st7735_draw_line(5,116,154,116,CYAN));
    unsigned prev_in=16,prev_out=16,prev_mode=3,prev_wifi=2,prev_ble=2;
    for(unsigned t=0;;t++){
        unsigned in=(t+5)%16,out=(t/2+3)%16,mode=(t/8)%3;
        unsigned w=(t/12)%2==0,b=(t/10)%2==0;
        if(mode!=prev_mode)state(mode);
        if(w!=prev_wifi)wifi(w);
        if(b!=prev_ble)E(st7735_draw_text(6,119,b?"BLE: ON ":"BLE: OFF",1,b?GREEN:GRAY,BG));
        for(int i=0;i<4;i++){
            if(prev_in==16||((prev_in^in)&(1u<<i)))cell(6+38*i,62,'I',i,(in>>i)&1,GREEN);
            if(prev_out==16||((prev_out^out)&(1u<<i)))cell(6+38*i,95,'Q',i,(out>>i)&1,CYAN);
        }
        char clock[9]; unsigned sec=(12*3600+45*60+30+t)%86400;
        snprintf(clock,sizeof clock,"%02u:%02u:%02u",sec/3600,(sec/60)%60,sec%60);
        E(st7735_draw_text(106,119,clock,1,WHITE,BG));
        prev_in=in;prev_out=out;prev_mode=mode;prev_wifi=w;prev_ble=b;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
