#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include "mbedtls/aes.h"
#include <base64.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <HTTPClient.h> // 用于 HTTPS
#include "mbedtls/md.h" // 👈 引入 mbedtls 的消息摘要模块（用于 SHA256）
// #include <Update.h>
// #include <BluetoothSerial.h>

// ==================== [1. 引脚统一枚举定义] ====================
#define SWCLK_PIN       GPIO_NUM_14
#define SWDIO_PIN       GPIO_NUM_13
#define TARGET_RST_PIN  GPIO_NUM_12

#define USBIP_PORT      3240  // USBIP 行业标准端口
#define LED_PIN         2     // D2 对应 GPIO2

// MQTT Broker 配置 (这里可以用腾讯云、阿里云，或者本地搭建的 EMQX / Mosquitto)
#define MQTT_SERVER       "broker.hivemq.com" // 免费测试公共服务器
#define MQTT_PORT         1883
#define MQTT_CLIENT_ID    "ESP32_Gateway_001"
// MQTT Topic 定义
#define TOPIC_STATUS      "gateway/001/status"  // 上报网关状态
#define TOPIC_CAN_TX      "gateway/001/can/tx"  // 接收远程下发的 CAN 控制指令
#define TOPIC_485_TX      "gateway/001/485/tx"  // 接收远程下发的 485 控制指令

// ==================== [2. 全局网络实例] ====================
WiFiServer tcpDapServer(USBIP_PORT);
WiFiClient dapClient;
PubSubClient mqttClient(dapClient);
long lastMsgTime = 0;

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

// ==================== [3. MQTT 消息下发回调（接收命令）] ====================
void mqttCallback(char* topic, uint8_t* payload, unsigned int length) {
    Serial.printf("[MQTT RX] 收到主题消息 [%s]\n", topic);

    // 解析收到的 JSON 指令
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload, length);
    if (error) {
        Serial.print("JSON 解析失败: ");
        Serial.println(error.c_str());
        return;
    }

    String topicStr = String(topic);

    // 1. 远程控制发送 CAN 报文
    if (topicStr == TOPIC_CAN_TX) {
        // 期望格式: {"id": 640, "data": [1, 2, 3, 4, 5, 6, 7, 8]}
        uint32_t id = doc["id"];
        JsonArray dataArray = doc["data"];
        uint8_t canData[8] = {0};
        uint8_t len = min((size_t)8, dataArray.size());
        
        for (int i = 0; i < len; i++) {
            canData[i] = dataArray[i];
        }
        //sendCANMsg(id, canData, len);
        Serial.printf("[MQTT -> CAN] 成功转发至 CAN 总线，ID: 0x%03X\n", id);
    } 
    // 2. 远程控制发送 RS-485 报文
    else if (topicStr == TOPIC_485_TX) {
        // 期望格式: {"data": [1, 3, 0, 0, 0, 2, 196, 11]} (Modbus 数组)
        JsonArray dataArray = doc["data"];
        size_t len = dataArray.size();
        uint8_t* rs485Data = new uint8_t[len];
        
        for (size_t i = 0; i < len; i++) {
            rs485Data[i] = dataArray[i];
        }
        //send485Msg(rs485Data, len);
        delete[] rs485Data; // 释放内存
        Serial.println("[MQTT -> 485] 成功转发至 RS-485 总线.");
    }
}

// ==================== [4. MQTT 断线自愈重连机制] ====================
void reconnectMQTT() {
    // 只要没连上，且 Wi-Fi 正常，就非阻塞式尝试重连
    while (!mqttClient.connected()) {
        Serial.print("[MQTT] 正在尝试连接至 Broker... ");
        
        // 尝试连接
        if (mqttClient.connect(MQTT_CLIENT_ID)) {
            Serial.println("连接成功！");
            
            // 连上后，必须重新订阅接收下发指令的主题
            mqttClient.subscribe(TOPIC_CAN_TX);
            mqttClient.subscribe(TOPIC_485_TX);
            
            // 发布上线通知
            mqttClient.publish(TOPIC_STATUS, "{\"status\":\"online\",\"device\":\"ESP32_Gateway\"}");
        } else {
            Serial.printf("失败, rc=%d. 5秒后重试...\n", mqttClient.state());
            delay(5000); 
        }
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

  // 配置 MQTT 服务器及回调函数
  // mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
  // mqttClient.setCallback(mqttCallback);
  // 调大 MQTT 底层缓冲区以支持大 JSON 或者是小型透传数据（默认只有256字节）
  // mqttClient.setBufferSize(1024);
    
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

  // 1. 确保 MQTT 在线
    // if (!mqttClient.connected()) {
    //     reconnectMQTT();
    // }
    // mqttClient.loop(); // 保持 MQTT 底层心跳与内部队列处理（关键！）

    // 2. 定时上报本地总线抓包数据（示例：每 2 秒上报一次状态心跳）
    // long now = millis();
    // if (now - lastMsgTime > 2000) {
    //     lastMsgTime = now;

    //     // 创建一个 JSON 状态包
    //     JsonDocument doc;
    //     doc["uptime"] = millis() / 1000;
    //     doc["heap"] = ESP.getFreeHeap();       // 当前剩余内存
    //     doc["wifi_rssi"] = WiFi.RSSI();         // 信号强度
        
    //     char jsonBuffer[256];
    //     serializeJson(doc, jsonBuffer);
        
    //     // 隔空推送到云端主题
    //     mqttClient.publish(TOPIC_STATUS, jsonBuffer);
    // }
}

void ledFash(int x) {
  digitalWrite(LED_PIN, HIGH);   // 点亮 LED
  delay(x);
  digitalWrite(LED_PIN, LOW);    // 熄灭 LED
  delay(x);
  Serial.println(WiFi.localIP()); 
}