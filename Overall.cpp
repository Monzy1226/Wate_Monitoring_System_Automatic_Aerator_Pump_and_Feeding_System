// === Blynk Template & Auth ===
#define BLYNK_TEMPLATE_ID   "TMPL6uT0xF-tg"
#define BLYNK_TEMPLATE_NAME "Fish Pond Monitor"
#define BLYNK_AUTH_TOKEN    "i15tNEMqIZNFCbN9k67glxcBQUlObzLE"

#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <Wire.h>
#include <SPI.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>
#include <stdio.h>     // for sprintf
#include <time.h>      // for NTP

// === Static Wi‑Fi Credentials ===
const char* ssid = "ZTE_2.4G_3tFaHp";
const char* pass = "4peUmQhk";

// === Pin Definitions ===
#define DS18B20_PIN    19
#define DO_PIN         32
#define SSR_PIN        27
#define SERVO_PIN      13
#define SDA_PIN        21
#define SCL_PIN        22

// === OLED Setup ===
#define SCREEN_WIDTH   128
#define SCREEN_HEIGHT   64
#define OLED_RESET     -1
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// === Sensors & Actuators ===
OneWire oneWire(DS18B20_PIN);
DallasTemperature tempSensor(&oneWire);
Servo myServo;

// === Feeding Cycle ===
bool          servoFeeding      = false;
unsigned long feedStartMillis   = 0;
const long    feedPhaseDuration = 30UL * 1000UL; // 30 Seconds

// === Servo Limits ===
#defin e SERVO_OPEN_ANGLE 60

// === DO Calibration ===
const float minVoltage = 0.45f;
const float maxVoltage = 1.80f;
const float minDO      = 0.0f;
const float maxDO      = 20.0f;

// === Temperature threshold for pump ===
const float pumpThreshold = 26.0f;

// === Blynk Virtual Pins ===
#define VPIN_TEMP      V0
#define VPIN_PUMP      V1
#define VPIN_DO        V2
#define VPIN_FEED      V3
#define VPIN_LCD       V4

BlynkTimer timer;

// === Schedule Times in Seconds Since Midnight ===
const int scheduleCount = 3;
int scheduleSeconds[scheduleCount] = {
  8 * 3600,            // 08:00:00
  11 * 3600 + 30 * 60, // 11:30:00
  17 * 3600            // 17:00:00
};
unsigned long lastTriggerTime = 0;

// === Function Prototypes ===
float mapVoltageToDO(float voltage);
float readDOVoltage();
void  sendSensorData();
void  updateOLED(float tempC, float doC);
void  toggleFeedingPhase();

void setup() {
  Serial.begin(115200);

  // Init I2C for OLED
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("SSD1306 allocation failed");
    while (true);
  }
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);

  // Init sensors/actuators
  tempSensor.begin();
  pinMode(DO_PIN, INPUT);
  pinMode(SSR_PIN, OUTPUT);
  digitalWrite(SSR_PIN, LOW);
  myServo.attach(SERVO_PIN);
  myServo.write(0);

  // ADC setup
  analogSetWidth(12);
  analogSetPinAttenuation(DO_PIN, ADC_11db);

  // Connect to Wi-Fi and Blynk
  Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass);

  // Set up NTP
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  Serial.print("Waiting for NTP time sync...");
  while (time(nullptr) < 100000) {
    delay(100);
    Serial.print(".");
  }
  Serial.println("Time synced.");

  // Schedule sensor updates every second
  timer.setInterval(1000L, sendSensorData);
}

void loop() {
  Blynk.run();
  timer.run();

  time_t now = time(nullptr);
  struct tm *timeInfo = localtime(&now);
  int currentSec = timeInfo->tm_hour * 3600 + timeInfo->tm_min * 60 + timeInfo->tm_sec;

  for (int i = 0; i < scheduleCount; i++) {
    if (abs(currentSec - scheduleSeconds[i]) < 2 && now != lastTriggerTime) {
      toggleFeedingPhase();  // Start feeding (open)
      lastTriggerTime = now;
    }
  }

  // Close after 30 seconds
  if (servoFeeding && millis() - feedStartMillis >= feedPhaseDuration) {
    toggleFeedingPhase();  // Stop feeding (close)
  }
}

void sendSensorData() {
  tempSensor.requestTemperatures();
  float tempC = tempSensor.getTempCByIndex(0);

  float voltage = readDOVoltage();
  float doC = mapVoltageToDO(voltage);

  bool pumpOn = (tempC > pumpThreshold);
  digitalWrite(SSR_PIN, pumpOn ? HIGH : LOW);
  Blynk.virtualWrite(VPIN_PUMP, pumpOn);
  Blynk.virtualWrite(VPIN_TEMP, tempC);
  Blynk.virtualWrite(VPIN_DO,   doC);

  updateOLED(tempC, doC);
}

void toggleFeedingPhase() {
  servoFeeding = !servoFeeding;
  myServo.write(servoFeeding ? SERVO_OPEN_ANGLE : 0);
  feedStartMillis = millis();
  Blynk.virtualWrite(VPIN_FEED, servoFeeding);
}

void updateOLED(float tempC, float doC) {
  display.clearDisplay();
  display.setCursor(0, 0);
  display.printf("Temp: %.1f C", tempC);
  display.setCursor(0, 12);
  display.printf("DO:   %.2f mg/L", doC);
  display.setCursor(0, 24);
  display.printf("Pump: %s", digitalRead(SSR_PIN) ? "ON" : "OFF");
  display.setCursor(0, 36);
  display.printf("Phase: %s", servoFeeding ? "Open" : "Closed");

  unsigned long elapsed   = millis() - feedStartMillis;
  unsigned long remaining = (elapsed < feedPhaseDuration) ? (feedPhaseDuration - elapsed) / 1000 : 0;
  display.setCursor(0, 48);
  display.printf("Time: %lus", remaining);
  display.display();

  Blynk.virtualWrite(VPIN_LCD, 0, 0, servoFeeding ? "Open   " : "Closed ");
}

float readDOVoltage() {
  const int samples = 10;
  long sum = 0;
  for (int i = 0; i < samples; i++) {
    sum += analogRead(DO_PIN);
    delay(5);
  }
  float avgCount = sum / (float)samples;
  float voltage = avgCount * (3.3f / 4095.0f);
  Serial.print("DO raw avg = "); Serial.print(avgCount);
  Serial.print("  voltage = "); Serial.println(voltage, 3);
  return voltage;
}

float mapVoltageToDO(float voltage) {
  voltage = constrain(voltage, minVoltage, maxVoltage);
  float m = (maxDO - minDO) / (maxVoltage - minVoltage);
  float b = minDO - m * minVoltage;
  return m * voltage + b;
}
