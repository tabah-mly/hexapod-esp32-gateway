#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <LittleFS.h>
#include <esp_wifi.h>
#include <stdio.h>
#include <string.h>

// -----------------------------------------------------------------------------
// HEXA CONTROL - ESP32 WROOM32 network gateway
// Phone <-> Wi-Fi AP/WebSocket <-> UART <-> Arduino Mega
// USB Serial (115200) is used for diagnostics only.
// -----------------------------------------------------------------------------

#define HEXA_DEBUG 1

static const char *AP_SSID = "HEXA_CONTROL";
static const char *AP_PASSWORD = "hexarobot"; // At least 8 characters.
static constexpr uint8_t AP_CHANNEL = 6;
static constexpr uint8_t AP_MAX_CLIENTS = 1;

static constexpr int UART_RX_PIN = 16; // ESP32 RX2 <- Mega TX1 (pin 18)
static constexpr int UART_TX_PIN = 17; // ESP32 TX2 -> Mega RX1 (pin 19)
static constexpr uint32_t UART_BAUD = 115200;

WebServer httpServer(80);
WebSocketsServer webSocket(81);

static constexpr uint8_t NO_CLIENT = 0xFF;
uint8_t activeClient = NO_CLIENT;

char megaLine[220];
size_t megaLineLength = 0;
unsigned long lastRadioReport = 0;
unsigned long lastControlDebug = 0;
unsigned long lastMegaDebug = 0;
unsigned long lastServoDebug = 0;
uint32_t controlFramesThisInterval = 0;
uint32_t servoFramesThisInterval = 0;
char lastControlFrame[100] = {0};

#if HEXA_DEBUG
  #define DBG_BEGIN() do { Serial.begin(115200); delay(250); } while (0)
  #define DBG_PRINT(...) Serial.print(__VA_ARGS__)
  #define DBG_PRINTLN(...) Serial.println(__VA_ARGS__)
  #define DBG_PRINTF(...) Serial.printf(__VA_ARGS__)
#else
  #define DBG_BEGIN() do {} while (0)
  #define DBG_PRINT(...) do {} while (0)
  #define DBG_PRINTLN(...) do {} while (0)
  #define DBG_PRINTF(...) do {} while (0)
#endif

String contentTypeFor(const String &path) {
  if (path.endsWith(".html")) return "text/html; charset=utf-8";
  if (path.endsWith(".css")) return "text/css; charset=utf-8";
  if (path.endsWith(".js")) return "application/javascript; charset=utf-8";
  if (path.endsWith(".webp")) return "image/webp";
  if (path.endsWith(".png")) return "image/png";
  if (path.endsWith(".svg")) return "image/svg+xml";
  if (path.endsWith(".json")) return "application/json";
  if (path.endsWith(".ico")) return "image/x-icon";
  return "application/octet-stream";
}

void handleStaticFile() {
  String path = httpServer.uri();
  if (path == "/") path = "/index.html";
  DBG_PRINTF("[HTTP] GET %s\n", path.c_str());

  if (path.indexOf("..") >= 0) {
    DBG_PRINTLN("[HTTP] Rejected path traversal request");
    httpServer.send(400, "text/plain", "Bad path");
    return;
  }

  if (!LittleFS.exists(path)) {
    DBG_PRINTF("[HTTP] 404 - file not found: %s\n", path.c_str());
    httpServer.send(404, "text/plain", "File not found");
    return;
  }

  File file = LittleFS.open(path, "r");
  if (!file || file.isDirectory()) {
    DBG_PRINTF("[HTTP] 404 - not a file: %s\n", path.c_str());
    httpServer.send(404, "text/plain", "File not found");
    return;
  }

  const size_t fileSize = file.size();
  httpServer.sendHeader("Cache-Control", "no-cache");
  httpServer.streamFile(file, contentTypeFor(path));
  file.close();
  DBG_PRINTF("[HTTP] Served %s (%u bytes)\n", path.c_str(), (unsigned)fileSize);
}

void sendBrowserText(const char *text) {
  if (activeClient != NO_CLIENT) {
    webSocket.sendTXT(activeClient, text);
  }
}

void handleWebSocketEvent(uint8_t clientNum, WStype_t type,
                          uint8_t *payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED: {
      if (activeClient != NO_CLIENT && activeClient != clientNum) {
        DBG_PRINTF("[WS] Rejecting client %u: controller slot already occupied\n", clientNum);
        webSocket.sendTXT(clientNum, "{\"type\":\"error\",\"message\":\"Controller already connected\"}");
        webSocket.disconnect(clientNum);
        return;
      }

      activeClient = clientNum;
      IPAddress remoteIp = webSocket.remoteIP(clientNum);
      DBG_PRINTF("[WS] Client %u connected from %s\n", clientNum, remoteIp.toString().c_str());
      sendBrowserText("{\"type\":\"connected\",\"device\":\"HEXA_CONTROL\"}");
      break;
    }

    case WStype_DISCONNECTED:
      DBG_PRINTF("[WS] Client %u disconnected\n", clientNum);
      if (activeClient == clientNum) {
        activeClient = NO_CLIENT;
        DBG_PRINTLN("[SAFE] Web controller lost - forwarding E,STOP to Mega");
        Serial2.println("E,STOP");
      }
      break;

    case WStype_TEXT: {
      if (activeClient != clientNum || length == 0 || length >= 100) {
        DBG_PRINTF("[WS] Ignored text frame from client %u (length=%u)\n", clientNum, (unsigned)length);
        return;
      }

      char message[100];
      memcpy(message, payload, length);
      message[length] = '\0';

      // Browser latency probe: echo the timestamp without adding processing delay.
      if (strncmp(message, "P,", 2) == 0) {
        char response[40];
        snprintf(response, sizeof(response), "PONG,%s", message + 2);
        webSocket.sendTXT(clientNum, response);
        return;
      }

      if (strncmp(message, "C,", 2) == 0) {
        Serial2.println(message);
        ++controlFramesThisInterval;
        strncpy(lastControlFrame, message, sizeof(lastControlFrame) - 1);
        lastControlFrame[sizeof(lastControlFrame) - 1] = '\0';
        return;
      }

      if (strncmp(message, "E,", 2) == 0) {
        DBG_PRINTF("[WS->UART] Event: %s\n", message + 2);
        Serial2.println(message);
        return;
      }

      DBG_PRINTF("[WS] Unknown command: %s\n", message);
      break;
    }

    default:
      break;
  }
}

void forwardMegaLine(char *line) {
  if (line[0] == '\0') return;

  // Diagnostic output is rate-limited so 10 Hz power/status and servo frames
  // do not flood the USB Serial Monitor.
  const unsigned long now = millis();
  if (line[0] == 'S' && line[1] == ',') {
    ++servoFramesThisInterval;
    if (now - lastServoDebug >= 2000) {
      DBG_PRINTF("[UART<-MEGA] Servo telemetry: %lu frame(s) in 2 s\n",
                 (unsigned long)servoFramesThisInterval);
      servoFramesThisInterval = 0;
      lastServoDebug = now;
    }
  } else if (now - lastMegaDebug >= 1000) {
    DBG_PRINTF("[UART<-MEGA] %s\n", line);
    lastMegaDebug = now;
  }

  if (activeClient == NO_CLIENT) return;

  // Mega power telemetry: P,battery_millivolts,current_milliamps
  if (line[0] == 'P' && line[1] == ',') {
    long batteryMillivolts = 0;
    long currentMilliamps = 0;
    if (sscanf(line, "P,%ld,%ld", &batteryMillivolts, &currentMilliamps) == 2 &&
        batteryMillivolts >= 0 && batteryMillivolts <= 20000 &&
        currentMilliamps >= 0 && currentMilliamps <= 40000) {
      char json[120];
      snprintf(json, sizeof(json),
               "{\"type\":\"power\",\"voltage\":%ld.%03ld,\"current\":%ld.%03ld}",
               batteryMillivolts / 1000, batteryMillivolts % 1000,
               currentMilliamps / 1000, currentMilliamps % 1000);
      sendBrowserText(json);
    } else {
      DBG_PRINTF("[UART] Invalid power telemetry: %s\n", line);
    }
    return;
  }

  // Mega status: T,mode,gait,speed,stopped
  if (line[0] == 'T' && line[1] == ',') {
    int mode = 0, gait = 0, speed = 0, stopped = 1;
    if (sscanf(line, "T,%d,%d,%d,%d", &mode, &gait, &speed, &stopped) == 4) {
      char json[140];
      snprintf(json, sizeof(json),
               "{\"type\":\"robot\",\"mode\":%d,\"gait\":%d,\"speed\":%d,\"stopped\":%s}",
               mode, gait, speed, stopped ? "true" : "false");
      sendBrowserText(json);
    } else {
      DBG_PRINTF("[UART] Invalid robot status: %s\n", line);
    }
    return;
  }

  // Mega servo telemetry: S,a0,a1,...,a17
  if (line[0] == 'S' && line[1] == ',') {
    int angles[18];
    uint8_t count = 0;
    char *token = strtok(line + 2, ",");
    while (token && count < 18) {
      angles[count++] = atoi(token);
      token = strtok(nullptr, ",");
    }
    if (count == 18 && token == nullptr) {
      char json[260];
      int used = snprintf(json, sizeof(json), "{\"type\":\"servos\",\"angles\":[");
      for (uint8_t i = 0; i < 18 && used > 0 && (size_t)used < sizeof(json); ++i) {
        used += snprintf(json + used, sizeof(json) - used,
                         "%s%d", (i ? "," : ""), angles[i]);
      }
      if (used > 0 && (size_t)used + 3 < sizeof(json)) {
        snprintf(json + used, sizeof(json) - used, "]}");
        sendBrowserText(json);
      }
    } else {
      DBG_PRINTF("[UART] Invalid servo telemetry (expected 18 values): %s\n", line);
    }
  }
}

void readMegaTelemetry() {
  while (Serial2.available()) {
    const char c = (char)Serial2.read();
    if (c == '\r') continue;

    if (c == '\n') {
      megaLine[megaLineLength] = '\0';
      forwardMegaLine(megaLine);
      megaLineLength = 0;
      continue;
    }

    if (megaLineLength < sizeof(megaLine) - 1) {
      megaLine[megaLineLength++] = c;
    } else {
      DBG_PRINTLN("[UART] RX line too long; discarding until next newline");
      megaLineLength = 0;
    }
  }
}

void reportAccessPointSignal() {
  const unsigned long now = millis();
  if (now - lastRadioReport < 2000) return;
  lastRadioReport = now;
  if (activeClient == NO_CLIENT) return;

  const int clients = WiFi.softAPgetStationNum();
  wifi_sta_list_t stationList = {};
  const bool gotList = (esp_wifi_ap_get_sta_list(&stationList) == ESP_OK);
  const bool hasRssi = gotList && stationList.num > 0;
  const int rssi = hasRssi ? stationList.sta[0].rssi : 0;

  DBG_PRINTF("[WIFI] Connected stations=%d, phone RSSI=%s%d dBm\n",
             clients, hasRssi ? "" : "unavailable ", hasRssi ? rssi : 0);

  char json[120];
  snprintf(json, sizeof(json),
           "{\"type\":\"radio\",\"clients\":%d,\"hasRssi\":%s,\"rssi\":%d}",
           clients, hasRssi ? "true" : "false", rssi);
  sendBrowserText(json);
}

void printLittleFsFiles() {
  File root = LittleFS.open("/");
  if (!root || !root.isDirectory()) {
    DBG_PRINTLN("[FS] Could not open LittleFS root directory");
    return;
  }

  DBG_PRINTLN("[FS] Files:");
  File file = root.openNextFile();
  while (file) {
    DBG_PRINTF("      %s (%u bytes)\n", file.name(), (unsigned)file.size());
    file = root.openNextFile();
  }
}

void setup() {
  DBG_BEGIN();
  DBG_PRINTLN();
  DBG_PRINTLN("========================================");
  DBG_PRINTLN("       HEXA CONTROL - ESP32 BOOT");
  DBG_PRINTLN("========================================");

  Serial2.begin(UART_BAUD, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);
  DBG_PRINTF("[UART] Serial2 started at %lu baud, RX=GPIO%d, TX=GPIO%d\n",
             (unsigned long)UART_BAUD, UART_RX_PIN, UART_TX_PIN);

  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  if (!LittleFS.begin(false)) {
    DBG_PRINTLN("[FS] ERROR: LittleFS mount failed. Run: pio run -t uploadfs");
  } else {
    DBG_PRINTF("[FS] LittleFS mounted. Total=%u bytes, used=%u bytes\n",
               (unsigned)LittleFS.totalBytes(), (unsigned)LittleFS.usedBytes());
    printLittleFsFiles();
  }

  WiFi.mode(WIFI_AP);
  const bool apStarted = WiFi.softAP(AP_SSID, AP_PASSWORD, AP_CHANNEL, false, AP_MAX_CLIENTS);
  if (!apStarted) {
    DBG_PRINTLN("[WIFI] ERROR: Failed to start access point");
  } else {
    String apMac = WiFi.softAPmacAddress();
    DBG_PRINTF("[WIFI] AP started: SSID=%s, channel=%u, max clients=%u\n",
               AP_SSID, AP_CHANNEL, AP_MAX_CLIENTS);
    DBG_PRINTF("[WIFI] Password: %s\n", AP_PASSWORD);
    DBG_PRINTF("[WIFI] IP address: %s\n", WiFi.softAPIP().toString().c_str());
    DBG_PRINTF("[WIFI] MAC address: %s\n", apMac.c_str());
  }

  httpServer.on("/", HTTP_GET, handleStaticFile);
  httpServer.onNotFound(handleStaticFile);
  httpServer.begin();
  DBG_PRINTLN("[HTTP] Server started on port 80");
  DBG_PRINTLN("[HTTP] Open http://192.168.4.1/ on the phone");

  webSocket.begin();
  webSocket.onEvent(handleWebSocketEvent);
  DBG_PRINTLN("[WS] WebSocket server started on port 81");

  digitalWrite(LED_BUILTIN, HIGH);
  DBG_PRINTLN("[READY] ESP32 gateway initialized");
  DBG_PRINTLN("[DEBUG] Serial Monitor speed: 115200 baud");
}

void loop() {
  httpServer.handleClient();
  webSocket.loop();
  readMegaTelemetry();
  reportAccessPointSignal();

  // A compact control-frame summary, once per second (not 50 log lines/sec).
  const unsigned long now = millis();
  if (now - lastControlDebug >= 1000) {
    if (controlFramesThisInterval > 0) {
      DBG_PRINTF("[WS->UART] %lu control frame(s)/s; latest: %s\n",
                 (unsigned long)controlFramesThisInterval, lastControlFrame);
      controlFramesThisInterval = 0;
    }
    lastControlDebug = now;
  }

  delay(1);
}
