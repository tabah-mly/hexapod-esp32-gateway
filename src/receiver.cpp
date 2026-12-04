#include "receiver.h"

#define WEB_SERVER_USED 0

const int WIFI_CHANNEL = 1;

ControllerFrame receivedFrame = {};
volatile bool newData = false;
bool connectionNotified = false;

void onDataRecv(const uint8_t* mac_or_info, const uint8_t* data, int len) {
  if (len == sizeof(ControllerFrame)) {
    memcpy(&receivedFrame, data, sizeof(ControllerFrame));
    newData = true;
    if (!connectionNotified) {
      connectionNotified = true;
      Serial.println("Remote connected!");
    }
  } else if (data == NULL && mac_or_info != NULL) {
    memcpy(&receivedFrame, mac_or_info, sizeof(ControllerFrame));
    newData = true;
  }
}

void receiverBegin() {

#if WEB_SERVER_USED
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("Receiver_Track", "12345678", WIFI_CHANNEL, 1);
  WiFi.disconnect();
#else
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
#endif

  Serial.println();
  Serial.println("Receiver");

  Serial.print("Receiver MAC: ");
  Serial.println(WiFi.macAddress());

  uint8_t mac[6];
  WiFi.macAddress(mac);

  Serial.print("Receiver MAC (bytes): ");
  for (int i = 0; i < 6; i++) {
    Serial.printf("0x%02X", mac[i]);
    if (i < 5) Serial.print(", ");
  }
  Serial.println();

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW initialization failed!");
    return;
  }

  esp_now_register_recv_cb((esp_now_recv_cb_t)onDataRecv);

  Serial.println("Waiting for controller...");
}