#include "receiver.h"
#include <Arduino.h>

#define UART_RX 16
#define UART_TX 17

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, UART_RX, UART_TX);

  Serial.println("INITIALIZE");

  pinMode(LED_BUILTIN, OUTPUT);

  receiverBegin();

  Serial.println("START");
  digitalWrite(LED_BUILTIN, HIGH);

  delay(1000);
}

// <L1;L2;R1;R2;SELECT;START;UP;RIGHT;DOWN;LEFT;TRIANGLE;CIRCLE;CROSS;SQUARE;LX;LY;RX;RY>

void loop() {
  static ControllerFrame lastFrame = {};
  static bool firstData = true;

  if (newData) {
    newData = false;
    digitalWrite(LED_BUILTIN, LOW);

    bool changed =
      firstData ||
      memcmp(&receivedFrame, &lastFrame, sizeof(ControllerFrame)) != 0;

    if (changed) {
      uint16_t buttons = receivedFrame.buttons;

      char buffer[100];

      snprintf(
        buffer, sizeof(buffer),
        "<%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d;%d>\n",
        !!(buttons & BTN_L1),
        !!(buttons & BTN_L2),
        !!(buttons & BTN_R1),
        !!(buttons & BTN_R2),
        !!(buttons & BTN_SELECT),
        !!(buttons & BTN_START),
        !!(buttons & BTN_UP),
        !!(buttons & BTN_RIGHT),
        !!(buttons & BTN_DOWN),
        !!(buttons & BTN_LEFT),
        !!(buttons & BTN_TRIANGLE),
        !!(buttons & BTN_CIRCLE),
        !!(buttons & BTN_CROSS),
        !!(buttons & BTN_SQUARE),
        receivedFrame.lx,
        receivedFrame.ly,
        receivedFrame.rx,
        receivedFrame.ry);

      Serial.print(buffer);
      Serial2.print(buffer);

      lastFrame = receivedFrame;
      firstData = false;
    }
    digitalWrite(LED_BUILTIN, HIGH);
  }
}