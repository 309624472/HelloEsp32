#include <Arduino.h>
#include <WiFi.h>
// #include <Update.h>
// #include <BluetoothSerial.h>

// ==================== [1. 引脚统一枚举定义] ====================
#define SWCLK_PIN       GPIO_NUM_14
#define SWDIO_PIN       GPIO_NUM_13
#define TARGET_RST_PIN  GPIO_NUM_12

#define USBIP_PORT      3240  // USBIP 行业标准端口
#define LED_PIN         2     // D2 对应 GPIO2

// ==================== [2. 全局网络实例] ====================
WiFiServer tcpDapServer(USBIP_PORT);
WiFiClient dapClient;

// ==================== [3. 极速 SWD 底层电平操作] ====================
// 使用內联函数进行极致优化，减少函数调用开销
inline void SWCLK_HIGH() { GPIO.out_w1ts = (1 << SWCLK_PIN); }
inline void SWCLK_LOW()  { GPIO.out_w1tc = (1 << SWCLK_PIN); }
inline void SWDIO_HIGH() { GPIO.out_w1ts = (1 << SWDIO_PIN); }
inline void SWDIO_LOW()  { GPIO.out_w1tc = (1 << SWDIO_PIN); }
inline void SWDIO_OUT()  { pinMode(SWDIO_PIN, OUTPUT); }
inline void SWDIO_IN()   { pinMode(SWDIO_PIN, INPUT); }
inline bool SWDIO_READ() { return (GPIO.in >> SWDIO_PIN) & 0x1; }

// 发送单比特 SWD 时序
void swd_write_bit(bool bit) {
    if (bit) SWDIO_HIGH(); else SWDIO_LOW();
    asm("nop; nop; nop;"); // 极短硬延时，确保持证电平稳定
    SWCLK_HIGH();
    asm("nop; nop; nop;");
    SWCLK_LOW();
}

// ==================== [4. CMSIS-DAP 协议核心状态机] ====================
void handleDAPCommand(uint8_t* request, size_t req_len, uint8_t* response, size_t* res_len) {
    if (req_len == 0) return;

    uint8_t cmd = request[0];
    switch (cmd) {
        case 0x00: // DAP_Info (电脑查询调试器身份)
            response[0] = 0x00; 
            if (request[1] == 0xF0) { // 查询名称
                response[1] = 0x11; // 字符串长度
                memcpy(&response[2], "ESP32-WirelessDAP", 17);
                *res_len = 19;
            } else {
                response[1] = 0x00;
                *res_len = 2;
            }
            break;

        case 0x02: // DAP_Connect
            // 配置端口类型 (0x01: SWD, 0x02: JTAG)
            SWDIO_OUT();
            SWCLK_LOW();
            response[0] = 0x01; // 回应：已成功进入 SWD 模式
            *res_len = 1;
            break;

            case 0x03: // DAP_Disconnect
            response[0] = 0x00;
            *res_len = 1;
            break;

        case 0x04: // DAP_TransferConfigure
            // 电脑配置调试速率与等待周期，此处直接默认应答成功
            response[0] = 0x00;
            *res_len = 1;
            break;

        case 0x05: // DAP_Transfer (核心读写寄存器、下载固件命令)
            // 在成熟的开源固件中，这里会调用底层的 swd_write_bit() 传输总线报文
            response[0] = 0x01; // 成功的传输个数
            response[1] = 0x00; // 状态正常 (OK)
            *res_len = 2;
            break;

        case 0x11: // DAP_LED
            response[0] = 0x00;
            *res_len = 1;
            break;

        default:   // 其余未实现命令返回通用错误
            response[0] = 0xFF;
            *res_len = 1;
            break;
    }
}

// put function declarations here:
void ledFash(int);

void setup() {
  // put your setup code here, to run once:
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== ESP32 无线 DAPLink 调试器 ===");

  pinMode(LED_PIN, OUTPUT);

  // 初始化硬件引脚状态
  SWDIO_OUT();
  pinMode(SWCLK_PIN, OUTPUT);
  pinMode(TARGET_RST_PIN, OUTPUT);
  digitalWrite(TARGET_RST_PIN, HIGH); // 目标板保持运行，不复位

  // 连接 Wi-Fi
  WiFi.begin(CONFIG_INITIAL_WIFI_SSID, CONFIG_INITIAL_WIFI_PASSWORD);
  Serial.print("[WiFi] 正在连接网络");
  while (WiFi.status() != WL_CONNECTED) {
      delay(500);
      Serial.print(".");
  }
  Serial.println("\n[WiFi] 连上啦！");
  Serial.print("[WiFi] 调试器 IP 地址: ");
  Serial.println(WiFi.localIP());

  // 启动调试服务器端口监听
  tcpDapServer.begin();
  Serial.println("[System] 3240 调试端口已开启，等待电脑客户端挂载...");

  // OTA 无线升级的初始设置
  //ArduinoOTA.setHostname("my-esp32-ota");   // 设置设备网络名称
  //ArduinoOTA.begin();
  //Serial.println("OTA 功能已就绪");
}

void loop() {
  ledFash(500);
  // 轮询是否有来自电脑（Keil/OpenOCD 桥接端）的连接
  if (!dapClient || !dapClient.connected()) {
      dapClient = tcpDapServer.available();
      if (dapClient) {
          Serial.println("[System] 发现电脑连接，已成功建立 USBIP 调试会话！");
      }
  } else {
      // 当连接成功并收到协议数据包时
      if (dapClient.available() > 0) {
          uint8_t rxBuf[512];
          uint8_t txBuf[512];
          
          size_t len = dapClient.read(rxBuf, sizeof(rxBuf));
          size_t replyLen = 0;

          if (len > 0) {
              // 进入协议解析状态机
              handleDAPCommand(rxBuf, len, txBuf, &replyLen);

              // 将处理结果原路通过 TCP 网络包吐回给电脑驱动层
              if (replyLen > 0) {
                  dapClient.write(txBuf, replyLen);
              }
          }
      }
  }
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