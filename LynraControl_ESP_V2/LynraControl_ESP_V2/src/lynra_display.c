#include "lynra_display.h"
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <math.h>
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
static lynra_display_state_t latest;
static bool have_latest;
static lynra_screen_t screen = LYNRA_SCREEN_STANDARD;
static lynra_layout_t layout = LYNRA_LAYOUT_2;
static bool custom_valid;
static lynra_display_state_t custom_prev;
typedef struct {
    bool configured, has_value, dirty_config;
    lynra_field_config_t config;
    union { uint32_t u; int32_t i; float f; bool b; char text[LYNRA_TEXT_CAP]; } value;
    char drawn[LYNRA_TEXT_CAP];
    uint16_t drawn_color;
} field_t;
static field_t fields[LYNRA_FIELD_COUNT];
static bool portrait(void) { return st7735_get_width()==128; }
static esp_err_t text(int x,int y,const char *s,int scale,uint16_t color) {
    return st7735_draw_text(x,y,s,scale,color,BG);
}
static esp_err_t centered(int y,const char *s,int scale,uint16_t color) {
    return text((st7735_get_width()-6*(int)st7735_text_length(s)*scale)/2,y,s,scale,color);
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
    if(rotation>3) return ESP_ERR_INVALID_ARG;
    valid=false;
    custom_valid=false;
    return st7735_set_rotation(rotation);
}
static esp_err_t render_standard(const lynra_display_state_t *s) {
    if(!s || (unsigned)s->mode>LYNRA_TEST ||
       (s->seconds_of_day>=86400 && s->seconds_of_day!=LYNRA_CLOCK_UNAVAILABLE))
        return ESP_ERR_INVALID_ARG;
    bool full=!valid;
    valid=false; /* Retry with full redraw if any transfer fails. */
    if(full) TRY(frame());
    if(full || s->mode!=prev.mode) {
        static const char *names[]={"RUN","STOP","MANUAL","PROG","TEST"};
        static const uint16_t colors[]={GREEN,RED,YELLOW,CYAN,YELLOW};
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
        if(sec==LYNRA_CLOCK_UNAVAILABLE) memcpy(clock,"--:--:--",sizeof clock);
        else snprintf(clock, sizeof clock, "%02u:%02u:%02u",
         (sec/3600)%24, (sec/60)%60, sec%60);
        if(portrait()) TRY(centered(150,clock,1,WHITE));
        else TRY(text(106,119,clock,1,WHITE));
    }
    prev=*s; valid=true;
    return ESP_OK;
}

/* CUSTOM: only render data supplied by the caller. */
static bool supported_string(const char *s,size_t cap,size_t max_glyphs) {
    if(!s) return false;
    size_t pos=0,count=0;
    while(pos<cap) {
        if(!s[pos]) return true;
        /* A supported multibyte lead must have a second byte in bounds. */
        if((unsigned char)s[pos]>=128 && pos+1>=cap) return false;
        size_t n=st7735_utf8_char_size(s+pos);
        if(!n || ++count>max_glyphs) return false;
        pos+=n;
    }
    return false;
}
esp_err_t lynra_display_set_layout(lynra_layout_t n) {
    if(n!=LYNRA_LAYOUT_1 && n!=LYNRA_LAYOUT_2 && n!=LYNRA_LAYOUT_3 && n!=LYNRA_LAYOUT_4)
        return ESP_ERR_INVALID_ARG;
    if(layout!=n) { layout=n; custom_valid=false; }
    return ESP_OK;
}
esp_err_t lynra_display_config_field(uint8_t i,const lynra_field_config_t *c) {
    if(i>=LYNRA_FIELD_COUNT || !c || (unsigned)c->type>LYNRA_VALUE_TEXT ||
       c->decimals>6 || c->font_size<1 || c->font_size>3 ||
       !supported_string(c->title,sizeof c->title,LYNRA_TITLE_MAX) || !supported_string(c->unit,sizeof c->unit,LYNRA_UNIT_MAX))
        return ESP_ERR_INVALID_ARG;
    fields[i].config=*c;
    fields[i].configured=true;
    fields[i].has_value=false;
    fields[i].dirty_config=true;
    return ESP_OK;
}
static esp_err_t check_type(uint8_t i,lynra_value_type_t type) {
    if(i>=LYNRA_FIELD_COUNT) return ESP_ERR_INVALID_ARG;
    if(!fields[i].configured) return ESP_ERR_INVALID_STATE;
    if(fields[i].config.type!=type) return ESP_ERR_INVALID_ARG;
    return ESP_OK;
}
esp_err_t lynra_display_set_uint32(uint8_t i,uint32_t v) {
    TRY(check_type(i,LYNRA_VALUE_UINT32)); fields[i].value.u=v; fields[i].has_value=true; return ESP_OK;
}
esp_err_t lynra_display_set_int32(uint8_t i,int32_t v) {
    TRY(check_type(i,LYNRA_VALUE_INT32)); fields[i].value.i=v; fields[i].has_value=true; return ESP_OK;
}
esp_err_t lynra_display_set_float(uint8_t i,float v) {
    TRY(check_type(i,LYNRA_VALUE_FLOAT)); fields[i].value.f=v; fields[i].has_value=true; return ESP_OK;
}
esp_err_t lynra_display_set_bool(uint8_t i,bool v) {
    TRY(check_type(i,LYNRA_VALUE_BOOL)); fields[i].value.b=v; fields[i].has_value=true; return ESP_OK;
}
esp_err_t lynra_display_set_text(uint8_t i,const char *v) {
    TRY(check_type(i,LYNRA_VALUE_TEXT));
    if(!supported_string(v,LYNRA_TEXT_CAP,LYNRA_TEXT_MAX)) return ESP_ERR_INVALID_ARG;
    strcpy(fields[i].value.text,v); fields[i].has_value=true; return ESP_OK;
}
esp_err_t lynra_display_clear_field_value(uint8_t i) {
    if(i>=LYNRA_FIELD_COUNT) return ESP_ERR_INVALID_ARG;
    if(!fields[i].configured) return ESP_ERR_INVALID_STATE;
    fields[i].has_value=false; return ESP_OK;
}
esp_err_t lynra_display_set_color(uint8_t i,uint16_t color) {
    if(i>=LYNRA_FIELD_COUNT) return ESP_ERR_INVALID_ARG;
    if(!fields[i].configured) return ESP_ERR_INVALID_STATE;
    fields[i].config.color=color;
    return ESP_OK;
}
typedef struct { int x,y,w,h; } rect_t;
static rect_t field_rect(unsigned i) {
    int w=st7735_get_width(), top=22, bottom=portrait()?132:112;
    if(layout==LYNRA_LAYOUT_3) {
        int upper=(bottom-top-4)/2+5;
        int lower=bottom-top-upper-4;
        int half=(w-12)/2;
        if(i==0) return (rect_t){4,top,w-8,upper};
        return (rect_t){4+(int)(i-1)*(half+4),top+upper+4,half,lower};
    }
    int columns=layout==LYNRA_LAYOUT_4?2:1;
    int rows=(int)layout/columns;
    int cellw=(w-8-(columns-1)*4)/columns;
    int cellh=(bottom-top-(rows-1)*4)/rows;
    return (rect_t){4+(int)(i%columns)*(cellw+4),top+(int)(i/columns)*(cellh+4),cellw,cellh};
}
/* Clip labels within their field, not the screen. */
static esp_err_t label_fit(int x,int y,int width,const char *s,uint16_t color,bool right) {
    char buf[LYNRA_TITLE_CAP];
    size_t cap=(size_t)(width/6), n=st7735_text_length(s);
    if(n>cap) {
        if(cap<3) return ESP_OK;
        size_t bytes=0;
        for(size_t i=0;i<cap-3;i++) bytes+=st7735_utf8_char_size(s+bytes);
        memcpy(buf,s,bytes); memcpy(buf+bytes,"...",4);
        s=buf; n=cap;
    }
    if(right) x+=width-(int)n*6;
    return text(x,y,s,1,color);
}
static void format_value(const field_t *f,char *buf,size_t cap) {
    int n=0;
    if(!f->configured || !f->has_value) { strcpy(buf,"--"); return; }
    switch(f->config.type) {
        case LYNRA_VALUE_UINT32: n=snprintf(buf,cap,"%" PRIu32,f->value.u); break;
        case LYNRA_VALUE_INT32: n=snprintf(buf,cap,"%" PRId32,f->value.i); break;
        case LYNRA_VALUE_FLOAT: {
            if(!isfinite(f->value.f)) { strcpy(buf,"ERR"); return; }
            /* Bound precision explicitly for GCC's format-truncation analysis.
             * Temporary buffer also fits the maximum finite double in fixed form. */
            char tmp[384];
            n=snprintf(tmp,sizeof tmp,"%.*f",(int)(f->config.decimals%7),(double)f->value.f);
            if(n<0 || (size_t)n>=sizeof tmp || (size_t)n>=cap) strcpy(buf,"OVF");
            else memcpy(buf,tmp,(size_t)n+1);
            return;
        }
        case LYNRA_VALUE_BOOL: strcpy(buf,f->value.b?"ON":"OFF"); return;
        case LYNRA_VALUE_TEXT: strcpy(buf,f->value.text); return;
        default: strcpy(buf,"ERR"); return;
    }
    if(n<0 || (size_t)n>=cap) strcpy(buf,"OVF");
}
static esp_err_t render_field(unsigned i,bool full) {
    field_t *f=&fields[i];
    rect_t r=field_rect(i);
    char value[LYNRA_TEXT_CAP];
    format_value(f,value,sizeof value);
    const char *title=f->configured?f->config.title:"";
    const char *unit=f->configured?f->config.unit:"";
    int value_top=r.y+12, value_bottom=r.y+r.h-(*unit?12:3);
    int vw=r.w-6, vh=value_bottom-value_top;
    int scale=f->configured?f->config.font_size:1;
    while(scale>1 && ((int)st7735_text_length(value)*6*scale>vw || 8*scale>vh)) scale--;
    if((int)st7735_text_length(value)*6>vw || vh<8) strcpy(value,"OVF");
    bool redraw=full||f->dirty_config;
    uint16_t color=f->configured?f->config.color:GRAY;
    if(!redraw && color==f->drawn_color && !strcmp(value,f->drawn)) return ESP_OK;
    if(redraw) {
        TRY(st7735_fill_rect(r.x,r.y,r.w,r.h,BG));
        TRY(st7735_draw_rect(r.x,r.y,r.w,r.h,GRAY));
        TRY(label_fit(r.x+3,r.y+3,vw,title,GRAY,false));
        if(*unit) TRY(label_fit(r.x+3,r.y+r.h-11,vw,unit,WHITE,true));
    }
    TRY(st7735_fill_rect(r.x+3,value_top,vw,vh,BG));
    int x=r.x+(r.w-(int)st7735_text_length(value)*6*scale)/2;
    int y=value_top+(vh-8*scale)/2;
    TRY(text(x,y,value,scale,color));
    f->drawn_color=color;
    strcpy(f->drawn,value); f->dirty_config=false;
    return ESP_OK;
}
static esp_err_t render_custom(const lynra_display_state_t *s) {
    bool full=!custom_valid;
    custom_valid=false;
    int w=st7735_get_width(), footer=portrait()?136:116;
    if(full) {
        TRY(st7735_fill(BG));
        TRY(text(5,5,"LYNRA",1,WHITE));
        TRY(st7735_fill_rect(4,18,w-8,1,CYAN));
        TRY(st7735_fill_rect(4,footer-2,w-8,1,CYAN));
    }
    if(full||s->mode!=custom_prev.mode) {
        static const char *names[]={"RUN","STOP","MANUAL","PROG","TEST"};
        static const uint16_t colors[]={GREEN,RED,YELLOW,CYAN,YELLOW};
        TRY(st7735_fill_rect(w-43,3,39,12,BG));
        TRY(text(w-5-6*(int)strlen(names[s->mode]),5,names[s->mode],1,colors[s->mode]));
    }
    for(unsigned i=0;i<(unsigned)layout;i++) TRY(render_field(i,full));
    if(full||s->wifi!=custom_prev.wifi) TRY(text(5,footer+3,"WIFI",1,s->wifi?GREEN:GRAY));
    if(full||s->ble!=custom_prev.ble) TRY(text(35,footer+3,"BLE",1,s->ble?GREEN:GRAY));
    if(full||s->seconds_of_day!=custom_prev.seconds_of_day) {
        char clock[9]; unsigned sec=s->seconds_of_day;
        if(sec==LYNRA_CLOCK_UNAVAILABLE) memcpy(clock,"--:--:--",sizeof clock);
        else snprintf(clock,sizeof clock,"%02u:%02u:%02u",(sec/3600)%24,(sec/60)%60,sec%60);
        TRY(text(w-53,footer+3,clock,1,WHITE));
    }
    custom_prev=*s; custom_valid=true;
    return ESP_OK;
}
static esp_err_t render_selected(void) {
    if(!have_latest) return ESP_OK;
    if(screen==LYNRA_SCREEN_CUSTOM) return render_custom(&latest);
    return render_standard(&latest);
}
esp_err_t lynra_display_show(lynra_screen_t page) {
    if(page!=LYNRA_SCREEN_STANDARD && page!=LYNRA_SCREEN_CUSTOM) return ESP_ERR_INVALID_ARG;
    if(page!=screen) { screen=page; valid=false; custom_valid=false; }
    return render_selected();
}
esp_err_t lynra_display_update_page(lynra_screen_t page,const lynra_display_state_t *s) {
    if((page!=LYNRA_SCREEN_STANDARD && page!=LYNRA_SCREEN_CUSTOM) ||
       !s || (unsigned)s->mode>LYNRA_TEST ||
       (s->seconds_of_day>=86400 && s->seconds_of_day!=LYNRA_CLOCK_UNAVAILABLE))
        return ESP_ERR_INVALID_ARG;
    // Cache the new state and select the page before rendering once.
    if(page!=screen) { screen=page; valid=false; custom_valid=false; }
    latest=*s; have_latest=true;
    return render_selected();
}
esp_err_t lynra_display_update(const lynra_display_state_t *s) {
    return lynra_display_update_page(screen,s);
}
