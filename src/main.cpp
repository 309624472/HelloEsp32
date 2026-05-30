#include <Arduino.h>

#define LED_PIN 2   // D2 对应 GPIO2

// put function declarations here:
int myFunction(int, int);

void setup() {
  // put your setup code here, to run once:
  int result = myFunction(2, 3);
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  Serial.println("LED 闪烁程序已启动");
}

void loop() {
  // put your main code here, to run repeatedly:
  digitalWrite(LED_PIN, HIGH);   // 点亮 LED
  delay(500);                    // 等待 500 毫秒
  digitalWrite(LED_PIN, LOW);    // 熄灭 LED
  delay(500);                    // 等待 500 毫秒
}

// put function definitions here:
int myFunction(int x, int y) {
  return x + y;
}