#include "lynra_display.h"
#include <stdio.h>
#include <string.h>
#define TRY(x) do { esp_err_t e=(x); if(e!=ESP_OK) return e; } while(0)
#define BG 0x0000
#define WHITE 0xFFFF
#define CYAN 0x07FF
#define GREEN 0x07E0
#define RED 0xF800
#define YELLOW 0xFFE0
#define GRAY 0x8410
#define DARK 0x2104
static bool valid;
static lynra_display_state_t prev;
static bool portrait(void) { return st7735_get_width()==128; }
static esp_err_t text(int x,int y,const char *s,int scale,uint16_t color) {
    return st7735_draw_text(x,y,s,scale,color,BG);
}
static esp_err_t centered(int y,const char *s,int scale,uint16_t color) {
    return text((st7735_get_width()-6*(int)strlen(s)*scale)/2,y,s,scale,color);
}
static esp_err_t frame(void) {
    TRY(st7735_fill(BG));
    if(portrait()) {
        TRY(centered(5,"LYNRA CONTROL",1,WHITE));
        TRY(st7735_fill_rect(5,18,118,1,CYAN));
        TRY(text(14,53,"INPUTS",1,GRAY));
        TRY(text(77,53,"OUTPUTS",1,GRAY));
        TRY(st7735_fill_rect(5,133,118,1,CYAN));
    } else {
        TRY(text(6,5,"LYNRA CONTROL",1,WHITE));
        TRY(st7735_fill_rect(5,18,150,1,CYAN));
        TRY(text(6,53,"INPUTS",1,GRAY));
        TRY(text(6,86,"OUTPUTS",1,GRAY));
        TRY(st7735_fill_rect(5,116,150,1,CYAN));
    }
    return ESP_OK;
}
static esp_err_t cell(int output,int i,bool active) {
    int x=portrait()?6+64*output:6+38*i;
    int y=portrait()?65+16*i:62+33*output;
    int w=portrait()?52:34, h=portrait()?13:16;
    uint16_t color=output?CYAN:GREEN, bg=active?color:DARK;
    char s[3]={output?'Q':'I',(char)('1'+i),0};
    TRY(st7735_fill_rect(x,y,w,h,bg));
    TRY(st7735_draw_rect(x,y,w,h,active?color:GRAY));
    return st7735_draw_text(x+(w-12)/2,y+(h-8)/2,s,1,active?BG:WHITE,bg);
}
static esp_err_t wifi_icon(bool on) {
    uint16_t c=on?GREEN:GRAY;
    TRY(st7735_fill_rect(137,1,19,15,BG));
    TRY(st7735_draw_line(138,6,146,1,c));
    TRY(st7735_draw_line(146,1,154,6,c));
    TRY(st7735_draw_line(141,9,146,6,c));
    TRY(st7735_draw_line(146,6,151,9,c));
    return st7735_fill_rect(145,12,3,3,c);
}
esp_err_t lynra_display_set_rotation(uint8_t rotation) {
    valid=false;
    return st7735_set_rotation(rotation);
}
esp_err_t lynra_display_update(const lynra_display_state_t *s) {
    if(!s || (unsigned)s->mode>LYNRA_MANUAL || s->seconds_of_day>=86400)
        return ESP_ERR_INVALID_ARG;
    bool full=!valid;
    valid=false; /* Retry with full redraw if any transfer fails. */
    if(full) TRY(frame());
    if(full || s->mode!=prev.mode) {
        static const char *names[]={"RUN","STOP","MANUAL"};
        static const uint16_t colors[]={GREEN,RED,YELLOW};
        TRY(st7735_fill_rect(0,21,st7735_get_width(),25,BG));
        TRY(centered(22,names[s->mode],3,colors[s->mode]));
    }
    for(int i=0;i<4;i++) {
        if(full || ((s->inputs^prev.inputs)&(1u<<i)))
            TRY(cell(0,i,(s->inputs>>i)&1));
        if(full || ((s->outputs^prev.outputs)&(1u<<i)))
            TRY(cell(1,i,(s->outputs>>i)&1));
    }
    if(full || s->wifi!=prev.wifi) {
        if(portrait()) TRY(text(68,137,s->wifi?"WIFI: ON ":"WIFI: OFF",1,s->wifi?GREEN:GRAY));
        else TRY(wifi_icon(s->wifi));
    }
    if(full || s->ble!=prev.ble)
        TRY(text(6,portrait()?137:119,s->ble?"BLE: ON ":"BLE: OFF",1,s->ble?GREEN:GRAY));
    if(full || s->seconds_of_day!=prev.seconds_of_day) {
        char clock[9]; unsigned sec=s->seconds_of_day;
        snprintf(clock, sizeof clock, "%02u:%02u:%02u",
         (sec/3600)%24, (sec/60)%60, sec%60);
        if(portrait()) TRY(centered(150,clock,1,WHITE));
        else TRY(text(106,119,clock,1,WHITE));
    }
    prev=*s; valid=true;
    return ESP_OK;
}
