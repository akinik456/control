#include "modbus_slave.h"
#include "device_api.h"
#include <Arduino.h>
#include "driver/uart.h"
#include "driver/gpio.h"
#include "sdkconfig.h"
#include <cstring>

namespace {
constexpr uart_port_t port = UART_NUM_1;
constexpr int rxPin = 13, txPin = 14;
#if defined(CONFIG_IDF_TARGET_ESP32)
constexpr int dePin = 23;
#else
constexpr int dePin = 12;
#endif
constexpr uint8_t slave = 1;
QueueHandle_t events = nullptr;
uint16_t crc16(const uint8_t *p, size_t n) {
    uint16_t crc = 0xffff;
    while (n--) { crc ^= *p++; for (int b=0;b<8;++b) crc = (crc & 1) ? (crc >> 1) ^ 0xa001 : crc >> 1; }
    return crc;
}
uint16_t word(const uint8_t *p) { return (uint16_t(p[0]) << 8) | p[1]; }
void putWord(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v & 255; }
void send(uint8_t *p, size_t n) {
    const uint16_t crc = crc16(p,n); p[n++] = crc & 255; p[n++] = crc >> 8;
    uart_write_bytes(port, reinterpret_cast<const char *>(p), n);
    uart_wait_tx_done(port, pdMS_TO_TICKS(500));
}
bool range(uint16_t addr, uint16_t count, uint16_t base, uint16_t size) {
    return count && addr >= base && uint32_t(addr) + count <= uint32_t(base) + size;
}
uint16_t asciiWord(const char *s, unsigned i) {
    const size_t n = strlen(s); const size_t j = i*2;
    return (uint16_t(j<n ? uint8_t(s[j]) : 0) << 8) | (j+1<n ? uint8_t(s[j+1]) : 0);
}
uint16_t infoWord(const DeviceApi::DeviceInfo &d, unsigned a) {
    if (a<8) return asciiWord(d.model,a);
    if (a<24) return asciiWord(d.serial,a-8);
    if (a<32) return asciiWord(d.firmware,a-24);
    if (a<40) return asciiWord(d.hardware,a-32);
    return a==40 ? d.inputs : d.outputs;
}
// Return Modbus exception code, or zero and response length (without CRC).
uint8_t execute(const uint8_t *p, size_t n, uint8_t *r, size_t &len) {
    const uint8_t fc=p[1];
    if (fc!=1 && fc!=2 && fc!=3 && fc!=4 && fc!=5 && fc!=6 && fc!=15 && fc!=16) return 1;
    if (n<8 || ((fc!=15 && fc!=16) && n!=8)) return 3;
    const uint16_t a=word(p+2), q=word(p+4);
    DeviceApi::DeviceInfo d{}; if (!DeviceApi::readInfo(d)) return 4;
    if (d.inputs>32 || d.outputs>32) return 4;
    r[0]=p[0]; r[1]=fc;
    if (fc<=4) {
        if (!q || q>(fc<=2 ? 2000 : 125)) return 3;
        bool output=false, info=false; uint16_t base=0;
        if (fc<=2) { output=fc==1; if (!range(a,q,0,output?d.outputs:d.inputs)) return 2; }
        else if (fc==3 && range(a,q,0,42)) info=true;
        else if (range(a,q,0x100,d.inputs)) base=0x100;
        else if (range(a,q,0x200,d.outputs)) {base=0x200; output=true;}
        else return 2;
        DeviceApi::IoSnapshot snap{}; if (!info && !DeviceApi::readIo(snap)) return 4;
        const uint32_t bits=output?snap.outputs:snap.inputs;
        if (fc<=2) {
            r[2]=(q+7)/8; memset(r+3,0,r[2]);
            for (unsigned i=0;i<q;++i) if (bits & (uint32_t(1)<<(a+i))) r[3+i/8] |= 1U<<(i%8);
        } else {
            r[2]=q*2;
            for (unsigned i=0;i<q;++i) putWord(r+3+2*i,info?infoWord(d,a+i):((bits>>(a-base+i))&1));
        }
        len=3+r[2]; return 0;
    }
    const bool multiple=fc==15 || fc==16;
    const bool coils=fc==5 || fc==15;
    const uint16_t count=multiple?q:1;
    if (!count || (multiple && count>(coils?1968:123))) return 3;
    if (multiple) {
        const unsigned bytes=coils?(count+7)/8:count*2;
        if (n<9 || p[6]!=bytes || n!=9+bytes) return 3;
    }
    bool output=coils; uint16_t base=0;
    if (coils) { if (!range(a,count,0,d.outputs)) return 2; }
    else if (range(a,count,0x100,d.inputs)) base=0x100;
    else if (range(a,count,0x200,d.outputs)) {base=0x200;output=true;}
    else return 2;
    uint32_t mask=0, values=0;
    for (unsigned i=0;i<count;++i) {
        uint16_t v=multiple?(coils?((p[7+i/8]>>(i%8))&1):word(p+7+2*i)):q;
        if (fc==5) { if (v!=0 && v!=0xff00) return 3; v=v!=0; }
        if (v>1) return 3;
        const uint32_t bit=uint32_t(1)<<(a-base+i); mask|=bit; if(v) values|=bit;
    }
    switch (DeviceApi::setModbusBatch(output,mask,values)) {
        case DeviceApi::ModbusWriteResult::Denied: return 2;
        case DeviceApi::ModbusWriteResult::Busy: return 6;
        case DeviceApi::ModbusWriteResult::Failed: return 4;
        case DeviceApi::ModbusWriteResult::Ok: break;
    }
    memcpy(r,p,6); len=6; return 0;
}
void frame(const uint8_t *p,size_t n) {
    if (n<4 || (p[0]!=slave && p[0]!=0) || crc16(p,n)!=0) return;
    const bool broadcast=p[0]==0;
    if (broadcast && p[1]!=5 && p[1]!=6 && p[1]!=15 && p[1]!=16) return;
    uint8_t response[256]; size_t len=0;
    const uint8_t error=execute(p,n,response,len);
    if (broadcast) return;
    if (error) {response[0]=slave;response[1]=p[1]|0x80;response[2]=error;len=3;}
    send(response,len);
}
void task(void *) {
    uint8_t buffer[256], chunk[128]; size_t used=0; bool bad=false;
    uart_event_t e{};
    for (;;) {
        if (xQueueReceive(events,&e,portMAX_DELAY)!=pdTRUE) continue;
        if (e.type==UART_DATA) {
            size_t left=e.size;
            while(left) {
                const int got=uart_read_bytes(port,chunk,left>sizeof(chunk)?sizeof(chunk):left,pdMS_TO_TICKS(20));
                if(got<=0){bad=true;break;}
                left-=got;
                if(!bad && used+got<=sizeof(buffer)){memcpy(buffer+used,chunk,got);used+=got;}else bad=true;
            }
            if(e.timeout_flag){if(!bad)frame(buffer,used);used=0;bad=false;}
        } else if(e.type==UART_FIFO_OVF || e.type==UART_BUFFER_FULL) {
            uart_flush_input(port);xQueueReset(events);used=0;bad=true;
        } else if(e.type==UART_FRAME_ERR || e.type==UART_PARITY_ERR || e.type==UART_BREAK) {bad=true;}
    }
}
}
bool modbusSlaveInit() {
    gpio_set_direction(static_cast<gpio_num_t>(dePin),GPIO_MODE_OUTPUT);
    gpio_set_level(static_cast<gpio_num_t>(dePin),0);
    uart_config_t config{};
    config.baud_rate=9600;config.data_bits=UART_DATA_8_BITS;config.parity=UART_PARITY_DISABLE;
    config.stop_bits=UART_STOP_BITS_1;config.flow_ctrl=UART_HW_FLOWCTRL_DISABLE;config.source_clk=UART_SCLK_APB;
    if(uart_param_config(port,&config)!=ESP_OK) return false;
    if(uart_set_pin(port,txPin,rxPin,dePin,UART_PIN_NO_CHANGE)!=ESP_OK) return false;
    if(uart_driver_install(port,1024,0,24,&events,0)!=ESP_OK) return false;
    if(uart_set_mode(port,UART_MODE_UART)!=ESP_OK ||
       uart_set_rx_timeout(port,4)!=ESP_OK || uart_set_rx_full_threshold(port,64)!=ESP_OK ||
       xTaskCreate(task,"modbus_slave",4096,nullptr,1,nullptr)!=pdPASS) {
        uart_driver_delete(port);gpio_set_level(static_cast<gpio_num_t>(dePin),0);return false;
    }
    Serial.printf("MODBUS RTU READY: ID=%u 9600 8N1 RX=%d TX=%d DE=%d\n",slave,rxPin,txPin,dePin);
    return true;
}
