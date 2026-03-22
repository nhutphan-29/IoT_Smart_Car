#include <BluetoothSerial.h>
#include <LiquidCrystal_I2C.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <NewPing.h>
#include <Preferences.h>

// Lưu cấu hình vào Flash
Preferences preferences;

// WiFi và ThingSpeak
String savedSSID = "Nhut";
String savedPassword = "123456";
const char* thingSpeakServer = "http://api.thingspeak.com/update";
String thingSpeakAPIKey = "GABZSM6IN8H5AWGV";
unsigned long lastSend = 0;
const unsigned long SEND_INTERVAL = 20000;

// Cảm biến siêu âm (Đúng theo sơ đồ GPIO 5, 18)
#define TRIGGER_PIN 5
#define ECHO_PIN 18
#define MAX_DISTANCE 400
NewPing sonar(TRIGGER_PIN, ECHO_PIN, MAX_DISTANCE);

// Motor pins (Đúng theo sơ đồ bạn gửi)
const int LEFT_IN1 = 27;  // GPIO 27
const int LEFT_IN2 = 26;  // GPIO 26
const int RIGHT_IN3 = 25; // GPIO 25
const int RIGHT_IN4 = 33; // GPIO 33

int PWM_SPEED = 180;  // Tốc độ mặc định (0-255), để 180 cho an toàn L298N
const int freq = 5000;
const int resolution = 8;

// Cấu hình kênh PWM cho ESP32
const int ch_L1 = 0, ch_L2 = 1, ch_R3 = 2, ch_R4 = 3;

// LCD (Địa chỉ 0x27)
LiquidCrystal_I2C lcd(0x27, 16, 2);

// Bluetooth
BluetoothSerial SerialBT;
char data = 'S';
String btCommand = "";
unsigned long lastCommandTime = 0;
const unsigned long AUTO_STOP_TIME = 5000;

bool wifiConnected = false;
int distance = 0;

void setup() {
  Serial.begin(115200);
  SerialBT.begin("ESP32_SmartCar");
  
  loadSettings();
  
  // Thiết lập PWM cho các chân điều khiển
  ledcSetup(ch_L1, freq, resolution);
  ledcSetup(ch_L2, freq, resolution);
  ledcSetup(ch_R3, freq, resolution);
  ledcSetup(ch_R4, freq, resolution);
  
  ledcAttachPin(LEFT_IN1, ch_L1);
  ledcAttachPin(LEFT_IN2, ch_L2);
  ledcAttachPin(RIGHT_IN3, ch_R3);
  ledcAttachPin(RIGHT_IN4, ch_R4);

  lcd.init();
  lcd.backlight();
  lcd.print("Xe ESP32 Ready");

  connectWiFi();
  stopCar();
}

void loop() {
  distance = sonar.ping_cm();
  if (distance == 0) distance = MAX_DISTANCE;

  handleBluetoothCommand();

  if (millis() - lastCommandTime > AUTO_STOP_TIME && data != 'S') {
    data = 'S';
  }

  controlMotors(data);
  updateLCD();

  if (wifiConnected && millis() - lastSend > SEND_INTERVAL) {
    sendToThingSpeak();
    lastSend = millis();
  }
  delay(50);
}

void controlMotors(char cmd) {
  switch (cmd) {
    case 'F': // Tiến
      move(PWM_SPEED, 0, PWM_SPEED, 0);
      break;
    case 'B': // Lùi
      move(0, PWM_SPEED, 0, PWM_SPEED);
      break;
    case 'L': // Xoay trái
      move(0, PWM_SPEED, PWM_SPEED, 0);
      break;
    case 'R': // Xoay phải
      move(PWM_SPEED, 0, 0, PWM_SPEED);
      break;
    default:
      stopCar();
  }
}

void move(int l1, int l2, int r3, int r4) {
  ledcWrite(ch_L1, l1);
  ledcWrite(ch_L2, l2);
  ledcWrite(ch_R3, r3);
  ledcWrite(ch_R4, r4);
}

void stopCar() {
  move(0, 0, 0, 0);
}

// --- CÁC HÀM PHỤ TRỢ (GIỮ NGUYÊN LOGIC CỦA BẠN) ---

void handleBluetoothCommand() {
  while (SerialBT.available()) {
    char c = SerialBT.read();
    if (c == '\n' || c == '\r') {
      if (btCommand.length() > 0) {
        processCommand(btCommand);
        btCommand = "";
      }
    } else { btCommand += c; }
  }
}

void processCommand(String cmd) {
  cmd.trim(); cmd.toUpperCase();
  if (cmd.length() == 1) {
    char c = cmd.charAt(0);
    if (strchr("FBLRS", c)) {
      data = c;
      lastCommandTime = millis();
      SerialBT.println("OK: " + getCommandName(c));
    }
  } else if (cmd == "INFO") { sendInfo(); }
    else if (cmd.startsWith("SPEED:")) { updateSpeed(cmd); }
}

void updateSpeed(String cmd) {
  int newSpeed = cmd.substring(6).toInt();
  if (newSpeed >= 0 && newSpeed <= 255) {
    PWM_SPEED = newSpeed;
    saveSettings();
    SerialBT.println("Speed: " + String(PWM_SPEED));
  }
}

void updateLCD() {
  static unsigned long lastLCD = 0;
  if (millis() - lastLCD < 500) return; 
  lastLCD = millis();
  lcd.setCursor(0, 0);
  lcd.print("Dist: "); lcd.print(distance); lcd.print("cm  ");
  lcd.setCursor(0, 1);
  lcd.print("Mode: "); lcd.print(getCommandName(data));
}

String getCommandName(char cmd) {
  if (cmd == 'F') return "Tien";
  if (cmd == 'B') return "Lui";
  if (cmd == 'L') return "Trai";
  if (cmd == 'R') return "Phai";
  return "Dung";
}

void loadSettings() {
  preferences.begin("car-config", false);
  PWM_SPEED = preferences.getInt("speed", 180);
  preferences.end();
}

void saveSettings() {
  preferences.begin("car-config", false);
  preferences.putInt("speed", PWM_SPEED);
  preferences.end();
}

void connectWiFi() {
  WiFi.begin(savedSSID.c_str(), savedPassword.c_str());
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 10) { delay(500); attempts++; }
  wifiConnected = (WiFi.status() == WL_CONNECTED);
}

void sendToThingSpeak() {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    int code = (data == 'F' ? 1 : data == 'B' ? 2 : data == 'L' ? 3 : data == 'R' ? 4 : 0);
    String url = String(thingSpeakServer) + "?api_key=" + thingSpeakAPIKey + "&field1=" + distance + "&field2=" + code;
    http.begin(url);
    http.GET();
    http.end();
  }
}

void sendInfo() {
  SerialBT.println("KC: " + String(distance) + "cm");
  SerialBT.println("Speed: " + String(PWM_SPEED));
  SerialBT.println("Lệnh: F, B, L, R, S");
}