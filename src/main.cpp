#include <Arduino.h>

#include "receiver.h"

int count = 0;

void setup() {
  Serial.begin(115200);
  Serial.println("INITIALIZE");

  receiverBegin();

  Serial.println("START");
}

void loop() {
  if (newData) {
    newData = false;

    bool L2Pressed = (receivedFrame.buttons & BTN_L2) != 0;

    if (L2Pressed) {
      count++;
      Serial.println(count);
    }
  }
}