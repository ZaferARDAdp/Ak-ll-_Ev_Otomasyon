/*
 * ESP32-C6 Ana Kontrol Birimi - Akıllı Ev, Saksı Otomasyonu, Klima IR & Apple HomeKit (HomeSpan)
 * Proje: Akıllı Ev & Saksı & Klima Otomasyonu
 * 
 * Açıklama:
 * Bu kod ESP32-C6 kartını hem 7/24 Kesintisiz Web Sunucusu (Port 80) hem de
 * NATIVE APPLE HOMEKIT (HomeSpan Port 8080) aksesuarı olarak çalıştırır.
 * 
 * Eklenen Özellikler:
 * - Klima IR Kumandası (GPIO 15) Apple HomeKit ve Seri Port (1 / 0) entegrasyonu.
 * - `klima.h` sekmesi ile modüler yapı sağlandı.
 * 
 * Kurulum PIN Kodu: 381-42-918
 */

#include <WiFi.h>
#include <WebServer.h>
#include <esp_random.h>
#include <HomeSpan.h>
#include "index_html.h"
#include "klima.h" // Klima IR Verileri ve HomeSpan DEV_Klima Servisi (Yeni Sekme)

// ==========================================
// 📶 Wİ-Fİ AĞ BİLGİLERİ
// ==========================================
const char* ssid     = "WIFI_ADI";       // Telefonunuzun Hotspot Adı
const char* password = "WIFI_SIFRESI";   // Telefonunuzun Hotspot Şifresi

// ==========================================
// 💡 PIN & RGB LED TANIMLARI
// ==========================================
#ifndef LED_BUILTIN
  #define LED_BUILTIN 8 // ESP32-C6 Dahili LED / RGB Data Pin
#endif

#ifndef RGB_BUILTIN
  #define RGB_BUILTIN 8 // ESP32-C6 Dahili WS2812 RGB Pin (GPIO8)
#endif

const int ledPin = LED_BUILTIN;
bool ledState = false; // false: KAPALI, true: AÇIK

// Anlık RGB Renk Değerleri
uint8_t currentR = 0;
uint8_t currentG = 0;
uint8_t currentB = 0;

// NodeMCU Canlılık (Heartbeat) Takibi
unsigned long lastNodemcuHeartbeat = 0;
const unsigned long nodemcuTimeout = 15000; // 15 saniye

// Otomasyon Verileri
int plantMoisture = 68;      // % Toprak Nemi
float distanceCm = 24.5;      // cm Mesafe Okuması
bool tvPowerState = true;     // TV Açık/Kapalı
int tvVolume = 18;            // TV Ses Seviyesi

// Web Sunucusu (Port 80)
WebServer server(80);

// HSV - RGB Dönüştürücü Yardımcı Fonksiyon
void hsvToRgb(float h, float s, float v, uint8_t &r, uint8_t &g, uint8_t &b) {
  s /= 100.0f;
  v /= 100.0f;
  float c = v * s;
  float x = c * (1 - fabs(fmod(h / 60.0f, 2) - 1));
  float m = v - c;
  float r_f = 0, g_f = 0, b_f = 0;
  if (h >= 0 && h < 60) { r_f = c; g_f = x; b_f = 0; }
  else if (h >= 60 && h < 120) { r_f = x; g_f = c; b_f = 0; }
  else if (h >= 120 && h < 180) { r_f = 0; g_f = c; b_f = x; }
  else if (h >= 180 && h < 240) { r_f = 0; g_f = x; b_f = c; }
  else if (h >= 240 && h < 300) { r_f = x; g_f = 0; b_f = c; }
  else { r_f = c; g_f = 0; b_f = x; }
  r = (uint8_t)((r_f + m) * 255);
  g = (uint8_t)((g_f + m) * 255);
  b = (uint8_t)((b_f + m) * 255);
}

// RGB LED Ayarlama Fonksiyonu
void setRgbColor(uint8_t r, uint8_t g, uint8_t b) {
  currentR = r;
  currentG = g;
  currentB = b;

#ifdef RGB_BUILTIN
  neopixelWrite(RGB_BUILTIN, r, g, b);
#endif

  digitalWrite(ledPin, (r > 0 || g > 0 || b > 0) ? HIGH : LOW);
}

// ==========================================
// 🍏 HOMESPAN APPLE HOMEKIT SERVİSLERİ
// ==========================================

// 1. Apple HomeKit RGB Ampul Servisi
struct DEV_RgbLED : Service::LightBulb {
  SpanCharacteristic *power;
  SpanCharacteristic *H; // Hue (0-360)
  SpanCharacteristic *S; // Saturation (0-100)
  SpanCharacteristic *V; // Brightness (0-100)

  DEV_RgbLED() : Service::LightBulb() {
    power = new Characteristic::On();
    H = new Characteristic::Hue(0);
    S = new Characteristic::Saturation(0);
    V = new Characteristic::Brightness(100);
  }

  boolean update() override {
    if (power->getNewVal() == 0) {
      setRgbColor(0, 0, 0);
      ledState = false;
    } else {
      ledState = true;
      float hue = H->getNewVal();
      float sat = S->getNewVal();
      float val = V->getNewVal();
      uint8_t r, g, b;
      hsvToRgb(hue, sat, val, r, g, b);
      setRgbColor(r, g, b);
    }
    return true;
  }
};

// 2. Apple HomeKit Saksı Sulama Anahtarı
struct DEV_PlantWater : Service::Switch {
  SpanCharacteristic *power;
  DEV_PlantWater() : Service::Switch() {
    power = new Characteristic::On();
  }
  boolean update() override {
    if (power->getNewVal() == 1) {
      plantMoisture = min(100, plantMoisture + 15);
      Serial.println("🍏 Apple Home: Saksı Sulama Başlatıldı!");
      power->setVal(0);
    }
    return true;
  }
};

// 3. Apple HomeKit TV Güç Anahtarı
struct DEV_TvPower : Service::Switch {
  SpanCharacteristic *power;
  DEV_TvPower() : Service::Switch() {
    power = new Characteristic::On(true);
  }
  boolean update() override {
    tvPowerState = power->getNewVal();
    Serial.printf("🍏 Apple Home: TV Gücü -> %s\n", tvPowerState ? "AÇIK" : "KAPALI");
    return true;
  }
};

// HomeSpan Nesne Referansları
DEV_RgbLED *devRgbLed = nullptr;
DEV_PlantWater *devPlantWater = nullptr;
DEV_TvPower *devTvPower = nullptr;
DEV_Klima *devKlima = nullptr;

// ------------------------------------------
// Web Sunucu HTML Ana Sayfa Servis Etme
// ------------------------------------------
void handleRoot() {
  server.send(200, "text/html", INDEX_HTML);
}

// ------------------------------------------
// REST API ENDPOINTS
// ------------------------------------------

// 1. Tüm Sistem Durumunu Döndüren API (/api/status)
void handleApiStatus() {
  bool nodemcuOnline = (lastNodemcuHeartbeat > 0) && ((millis() - lastNodemcuHeartbeat) < nodemcuTimeout);
  int lastSeenSec = nodemcuOnline ? (int)((millis() - lastNodemcuHeartbeat) / 1000) : -1;

  String json = "{";
  json += "\"device\":\"ESP32-C6\",";
  json += "\"led\":" + String(ledState ? "true" : "false") + ",";
  json += "\"r\":" + String(currentR) + ",";
  json += "\"g\":" + String(currentG) + ",";
  json += "\"b\":" + String(currentB) + ",";
  json += "\"nodemcu_online\":" + String(nodemcuOnline ? "true" : "false") + ",";
  json += "\"nodemcu_last_seen_sec\":" + String(lastSeenSec) + ",";
  json += "\"moisture\":" + String(plantMoisture) + ",";
  json += "\"distance\":" + String(distanceCm, 1) + ",";
  json += "\"tv_power\":" + String(tvPowerState ? "true" : "false") + ",";
  json += "\"tv_vol\":" + String(tvVolume) + ",";
  json += "\"klima_power\":" + String(klimaPowerState ? "true" : "false") + ",";
  json += "\"homekit\":\"381-42-918\",";
  json += "\"rssi\":" + String(WiFi.RSSI()) + ",";
  json += "\"uptime_ms\":" + String(millis());
  json += "}";

  server.send(200, "application/json", json);
}

// 2. NodeMCU Heartbeat
void updateNodemcuHeartbeat() {
  lastNodemcuHeartbeat = millis();
}

void handleApiPing() {
  updateNodemcuHeartbeat();
  server.send(200, "application/json", "{\"status\":\"pong\"}");
}

// 3. NodeMCU Buton İletimi (/led/toggle)
void handleLedToggle() {
  updateNodemcuHeartbeat();
  ledState = !ledState;
  if (ledState) {
    uint8_t r = (esp_random() % 225) + 30;
    uint8_t g = (esp_random() % 225) + 30;
    uint8_t b = (esp_random() % 225) + 30;
    setRgbColor(r, g, b);
    Serial.printf("-> NodeMCU Buton: RGB AÇILDI (R=%d, G=%d, B=%d)\n", r, g, b);
  } else {
    setRgbColor(0, 0, 0);
    Serial.println("-> NodeMCU Buton: RGB KAPATILDI");
  }
  handleApiStatus();
}

// 4. RGB LED Kontrol API (/api/rgb)
void handleApiRgb() {
  if (server.hasArg("action") && server.arg("action") == "toggle") {
    ledState = !ledState;
    if (ledState) {
      uint8_t r = (esp_random() % 225) + 30;
      uint8_t g = (esp_random() % 225) + 30;
      uint8_t b = (esp_random() % 225) + 30;
      setRgbColor(r, g, b);
    } else {
      setRgbColor(0, 0, 0);
    }
  } else if (server.hasArg("r") && server.hasArg("g") && server.hasArg("b")) {
    uint8_t r = server.arg("r").toInt();
    uint8_t g = server.arg("g").toInt();
    uint8_t b = server.arg("b").toInt();
    ledState = (r > 0 || g > 0 || b > 0);
    setRgbColor(r, g, b);
  }
  handleApiStatus();
}

// 5. Saksı & Bitki Otomasyonu API (/api/plant)
void handleApiPlant() {
  if (server.hasArg("action") && server.arg("action") == "water") {
    plantMoisture = min(100, plantMoisture + 15);
  }
  handleApiStatus();
}

// 6. TV & Medya Kumandası API (/api/tv)
void handleApiTv() {
  if (server.hasArg("cmd")) {
    String cmd = server.arg("cmd");
    if (cmd == "power") tvPowerState = !tvPowerState;
    else if (cmd == "vol_up") tvVolume = min(100, tvVolume + 2);
    else if (cmd == "vol_down") tvVolume = max(0, tvVolume - 2);
  }
  handleApiStatus();
}

// 7. Mesafe Sensörü API (/api/distance)
void handleApiDistance() {
  if (server.hasArg("val")) {
    distanceCm = server.arg("val").toFloat();
  }
  handleApiStatus();
}

// 8. Klima IR Kumandası API (/api/klima)
void handleApiKlima() {
  if (server.hasArg("cmd")) {
    String cmd = server.arg("cmd");
    if (cmd == "1" || cmd == "on") {
      klimaAc();
      if (devKlima && devKlima->power) devKlima->power->setVal(1);
    } else if (cmd == "0" || cmd == "off") {
      klimaKapat();
      if (devKlima && devKlima->power) devKlima->power->setVal(0);
    } else if (cmd == "toggle") {
      if (klimaPowerState) {
        klimaKapat();
        if (devKlima && devKlima->power) devKlima->power->setVal(0);
      } else {
        klimaAc();
        if (devKlima && devKlima->power) devKlima->power->setVal(1);
      }
    }
  }
  handleApiStatus();
}

void handleNotFound() {
  server.send(404, "text/plain", "404: Bulunamadi");
}

// ------------------------------------------
// SETUP
// ------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n==========================================");
  Serial.println("🚀 ESP32-C6 7/24 Sunucu, Klima & Apple HomeKit (HomeSpan) Başlatılıyor...");
  Serial.println("==========================================");

  pinMode(ledPin, OUTPUT);
  setRgbColor(0, 0, 0);

  // IR LED Pin Ayarı (GPIO 15)
  pinMode(kIrLedPin, OUTPUT);
  digitalWrite(kIrLedPin, LOW);

  // 1. ÖNCE Wİ-Fİ BAĞLANTISI SAĞLANIR
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid, password);

  Serial.print("Wi-Fi Ağında Bağlanılıyor: ");
  Serial.println(ssid);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ Wi-Fi Bağlantısı Başarılı!");
    Serial.print("📌 ESP32-C6 IP Adresi: ");
    Serial.println(WiFi.localIP());
  }

  // 2. HOMESPAN HAP PORT ÇAKIŞMASI ENGELLEME & HOMESPAN BAŞLATMA
  homeSpan.setPortNum(8080);            // HomeKit Servisini Port 8080'e Al (WebServer Port 80 ile çakışmasın)
  homeSpan.setPairingCode("38142918");  // Apple Ev Kurulum Kodu: 381-42-918
  homeSpan.setControlPin(0);            // Flash Buton kontrolü
  homeSpan.begin(Category::Lighting, "ESP32 Akıllı Ev");

  // HomeKit Köprü Aksesuar Bilgisi
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Name("ESP32-C6 Hub");
      new Characteristic::Manufacturer("Zafer IoT");
      new Characteristic::SerialNumber("ESP32C6-001");
      new Characteristic::Model("Akıllı Ev Hub");
      new Characteristic::Identify();

  // Aksesuar 1: Salon RGB LED
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Name("Salon RGB LED");
    devRgbLed = new DEV_RgbLED();

  // Aksesuar 2: Saksı Sulama
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Name("Saksı Sulama");
    devPlantWater = new DEV_PlantWater();

  // Aksesuar 3: TV Güç Kumandası
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Name("TV Kumandası");
    devTvPower = new DEV_TvPower();

  // Aksesuar 4: Klima IR Kumandası
  new SpanAccessory();
    new Service::AccessoryInformation();
      new Characteristic::Name("Klima");
    devKlima = new DEV_Klima();

  // 3. Web Server Route Tanımlamaları (Port 80)
  server.on("/", handleRoot);
  server.on("/api/status", handleApiStatus);
  server.on("/api/ping", handleApiPing);
  server.on("/api/rgb", handleApiRgb);
  server.on("/api/plant", handleApiPlant);
  server.on("/api/tv", handleApiTv);
  server.on("/api/distance", handleApiDistance);
  server.on("/api/klima", handleApiKlima);
  server.on("/led/toggle", handleLedToggle);
  server.onNotFound(handleNotFound);

  server.begin();
  Serial.println("🌐 Web Sunucusu 80 Portunda Dinlemede!");
  Serial.println("🍏 Apple HomeKit Servisleri 8080 Portunda Dinlemede! (PIN: 381-42-918)");
  Serial.println("❄️ Klima IR Kumandası Aktif (GPIO 15 - Seri Port '1' / '0' veya Apple Home ile kontrol edilebilir)");
}

// ------------------------------------------
// LOOP (7/24 HomeKit + Web Server + Serial)
// ------------------------------------------
void loop() {
  homeSpan.poll();        // Apple HomeKit HAP Protokolünü İşle
  server.handleClient();  // Web Sunucusu İsteklerini İşle

  // Seri Porttan '1' veya '0' komut takibi
  if (Serial.available() > 0) {
    char komut = Serial.read();
    if (komut == '1') {
      klimaAc();
      if (devKlima && devKlima->power) devKlima->power->setVal(1);
    } else if (komut == '0') {
      klimaKapat();
      if (devKlima && devKlima->power) devKlima->power->setVal(0);
    }
  }
}


