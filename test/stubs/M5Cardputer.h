#pragma once
#include <Arduino.h>
#include <vector>
#define TFT_BLACK 0
#define TFT_WHITE 0xFFFF
#define TFT_YELLOW 0xFFE0
#define TFT_GREEN 0x07E0
#define TFT_CYAN 0x07FF
#define TFT_LIGHTGREY 0xD69A
struct Gfx {
  void setRotation(int); void setBrightness(int);
  static uint16_t color565(uint8_t, uint8_t, uint8_t);
};
struct M5Canvas {
  M5Canvas(Gfx*);
  void setColorDepth(int); void createSprite(int,int); void setTextSize(int);
  void fillScreen(uint16_t); void fillRect(int,int,int,int,uint16_t); void drawRect(int,int,int,int,uint16_t);
  void setTextColor(uint16_t); void setTextColor(uint16_t,uint16_t); void drawString(const String&,int,int); void pushSprite(int,int);
};
struct KeysState { std::vector<char> word; bool enter, del, tab, fn; };
struct Kbd { bool isChange(); bool isPressed(); KeysState keysState(); };
struct M5CardputerClass { Gfx Display; Kbd Keyboard; void update(); template<class T> void begin(T, bool); };
extern M5CardputerClass M5Cardputer;
struct M5Cfg {};
struct M5Class { M5Cfg config(); };
extern M5Class M5;
