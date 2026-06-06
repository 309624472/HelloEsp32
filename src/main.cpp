#include <Arduino.h>
#include <WiFi.h>
#include <Update.h>
#include <BluetoothSerial.h>

#define LED_PIN 2   // D2 对应 GPIO2

const char* ssid = "CMCC-hYz2";
const char* password = "bq74kc2s";

// put function declarations here:
void ledFash(int);

void setup() {
  // put your setup code here, to run once:
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);

  Serial.println("正在连接Wi-Fi...");
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(1000);
    Serial.print(".");
  }
  Serial.println("\nWi-Fi连接成功！");
  Serial.print("ESP32 的 IP 地址是: ");
  Serial.println(WiFi.localIP());

  // OTA 无线升级的初始设置
  //ArduinoOTA.setHostname("my-esp32-ota");   // 设置设备网络名称
  //ArduinoOTA.begin();
  //Serial.println("OTA 功能已就绪");
}

void loop() {
  // put your main code here, to run repeatedly:
  ledFash(500);

}

// void loop() {
//   ArduinoOTA.handle(); // 必须放在 loop 中，以监听可能的OTA升级请求
//   if (WiFi.status() == WL_CONNECTED) {
//     HTTPClient http;
//     // 这里以一个公开的API为例，建议替换成你自己的API地址
//     http.begin("http://httpbin.org/ip");
//     int httpCode = http.GET();
//     if (httpCode > 0) {
//       if (httpCode == HTTP_CODE_OK) {
//         String payload = http.getString();
//         Serial.println("请求到的数据是: " + payload);
//       }
//     } else {
//       Serial.printf("HTTP请求出错，错误码: %s\n", http.errorToString(httpCode).c_str());
//     }
//     http.end();
//   } else {
//     Serial.println("Wi-Fi未连接");
//   }
//   Serial.println("等待10秒后发起下一次请求...");
//   delay(10000);
// }

void ledFash(int x) {
  digitalWrite(LED_PIN, HIGH);   // 点亮 LED
  delay(x);
  digitalWrite(LED_PIN, LOW);    // 熄灭 LED
  delay(x);
  Serial.println(WiFi.localIP()); 
}