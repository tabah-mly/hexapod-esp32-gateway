#ifndef CONTROLLER_H
#define CONTROLLER_H

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>

#define BTN_UP (1 << 0)
#define BTN_RIGHT (1 << 1)
#define BTN_DOWN (1 << 2)
#define BTN_LEFT (1 << 3)

#define BTN_TRIANGLE (1 << 4)
#define BTN_CIRCLE (1 << 5)
#define BTN_CROSS (1 << 6)
#define BTN_SQUARE (1 << 7)

#define BTN_L1 (1 << 8)
#define BTN_L2 (1 << 9)
#define BTN_L3 (1 << 10)

#define BTN_R1 (1 << 11)
#define BTN_R2 (1 << 12)
#define BTN_R3 (1 << 13)

#define BTN_SELECT (1 << 14)
#define BTN_START (1 << 15)

struct ControllerFrame {
  int8_t lx;
  int8_t ly;
  int8_t rx;
  int8_t ry;

  uint16_t buttons;
};

extern ControllerFrame receivedFrame;
extern volatile bool newData;

void receiverBegin();

#endif