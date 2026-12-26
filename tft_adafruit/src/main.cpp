#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

// Software SPI: CS, DC, MOSI, SCK, RESET
Adafruit_ST7735 tft(5, 19, 23, 18, -1);

void setup() {
    Serial.begin(115200);
		SPI.begin(18, -1, 23, 5);
    tft.initR(INITR_GREENTAB);
    tft.setRotation(1);
    Serial.println("TFT initialized");
}

void loop() {
    const uint16_t colors[] = {ST77XX_RED, ST77XX_GREEN, ST77XX_BLUE, ST77XX_WHITE, ST77XX_BLACK};
    const char *names[] = {"RED", "GREEN", "BLUE", "WHITE", "BLACK"};
    for (int i = 0; i < 5; ++i) {
        Serial.println(names[i]);
        tft.fillScreen(colors[i]);
        delay(1500);
    }
}
