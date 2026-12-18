/*
 * NodeMCU (ESP8266) Akıllı Sensör & Klima Otomasyon Modülü
 * Proje: Akıllı Ev & Saksı & Klima IR Entegrasyonu
 * 
 * Donanım:
 * - VL53L0X ToF Lazer Mesafe Sensörü: SCL -> D1 (GPIO5), SDA -> D2 (GPIO4), Adres: 0x29
 * - SHT3x Sıcaklık & Nem Sensörü:    SCL -> D1 (GPIO5), SDA -> D2 (GPIO4), Adres: 0x44 (veya 0x45)
 * - FLASH Butonu:                    GPIO0 (D3)
 * - Dahili Durum LED'i:              GPIO2 (D4 - Active-Low)
 * 
 * Otomasyon Kuralları:
 * 1. ✋ Yakın El Jest (< 10 cm):       ESP32'ye haber ver -> Klimayı AÇ
 * 2. 🖐️ Uzak El Jest (20 - 35 cm):    ESP32'ye haber ver -> Klimayı KAPAT
 * 3. 🌡️ Sıcaklık Eşiği (> 25.0 °C):    ESP32'ye haber ver -> Klimayı AÇ (Histerezis korumalı)
 * 4. 💓 Canlılık & Telemetri:         3 saniyede bir sıcaklık, nem ve mesafeyi ESP32'ye gönderir.
 */

#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClient.h>
#include <Wire.h>
#include <VL53L0X.h>
#include <Adafruit_SHT31.h>

// ==========================================
// 📶 Wİ-Fİ & ESP32 HEDEF IP BİLGİLERİ
// ==========================================
const char* ssid     = "WIFI_ADI";       // Hedef Wi-Fi Adı
const char* password = "WIFI_SIFRESI";   // Hedef Wi-Fi Şifresi

// ESP32 Hedef IP Adresi
const char* esp32_ip = "ESP32_IP_ADRESI"; // Wi-Fi ağı ağındaki ESP32 IP'si

// ==========================================
// 💡 PIN TANIMLARI
// ==========================================
#ifndef LED_BUILTIN
  #define LED_BUILTIN 2 // NodeMCU dahili LED (GPIO2 / D4)
#endif
const int ledPin    = LED_BUILTIN;
const int buttonPin = 0; // FLASH butonu (GPIO0 / D3)

#define I2C_SDA D2 // GPIO4
#define I2C_SCL D1 // GPIO5


// ==========================================
// 🔬 SENSÖR NESNELERİ & DURUM DEĞİŞKENLERİ
// ==========================================
VL53L0X tofSensor;
Adafruit_SHT31 sht31 = Adafruit_SHT31();

bool tofReady = false;
bool shtReady = false;

// Anlık Sensör Değerleri
float currentTemp = 0.0;
float currentHum  = 0.0;
float currentDistCm = 999.0;

// Otomasyon Eşikleri & Durumları
const float TEMP_AC_THRESHOLD = 25.0; // °C - Bu derecenin üzerine çıkarsa klima açılır
const float TEMP_HYSTERESIS   = 24.0; // °C - Eşiğin altına indiğinde tekrar tetiklemeye izin verilir
bool tempTriggered = false;

// El Hareketi (Jest) Durum Makinesi
unsigned long lastGestureTime = 0;
const unsigned long gestureCooldown = 2500; // 2.5 saniye cooldown (Yanlış çift tetiklemeyi önler)
bool gestureWaitingRelease = false;         // El sensörün önünden çekilene kadar yeni jest kilitlenir

// Telemetri Zamanlayıcısı (ESP32'ye düzenli veri aktarımı)
unsigned long lastTelemetryTime = 0;
const unsigned long telemetryInterval = 3000; // 3 saniyede bir

// Buton Debounce
int lastButtonState = HIGH;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 150;

// LED Sinyal Yardımcısı
void blinkLed(int ms = 60) {
  digitalWrite(ledPin, LOW);
  delay(ms);
  digitalWrite(ledPin, HIGH);
}

// ------------------------------------------
// ESP32'YE HTTP İSTEĞİ GÖNDERME
// ------------------------------------------
bool sendHttpRequest(String path) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("⚠️ Wi-Fi Bağlantısı Yok! Yeniden bağlanılıyor...");
    WiFi.begin(ssid, password);
    return false;
  }

  WiFiClient client;
  client.setNoDelay(true);
  client.setTimeout(1500);

  HTTPClient http;
  http.setTimeout(1500);

  String url = "http://" + String(esp32_ip) + path;
  Serial.print("📡 İstek Gönderiliyor -> ");
  Serial.println(url);

  http.begin(client, url);
  int httpCode = http.GET();

  bool success = false;
  if (httpCode > 0) {
    Serial.printf("✅ ESP32 Yanıt Kodu: %d\n", httpCode);
    blinkLed(70);
    success = true;
  } else {
    Serial.printf("❌ ESP32 İstek Hatası: %s\n", http.errorToString(httpCode).c_str());
  }

  http.end();
  return success;
}

// Klima Komutu Gönderme (cmd = "1" / "on" veya "0" / "off")
void sendKlimaCommand(const char* cmd) {
  Serial.println("\n------------------------------------------");
  if (strcmp(cmd, "1") == 0 || strcmp(cmd, "on") == 0) {
    Serial.println("❄️ KLİMA AÇMA Komutu Gönderiliyor...");
  } else {
    Serial.println("🛑 KLİMA KAPATMA Komutu Gönderiliyor...");
  }
  
  String path = "/api/klima?cmd=" + String(cmd);
  sendHttpRequest(path);
  Serial.println("------------------------------------------\n");
}

// Telemetri ve Mesafe Verisi Gönderme
void sendTelemetryData() {
  if (WiFi.status() != WL_CONNECTED) return;

  // 1. Sensör genel telemetrisi (temp, hum, dist)
  String sensorPath = "/api/sensor?temp=" + String(currentTemp, 1) +
                      "&hum=" + String(currentHum, 1) +
                      "&dist=" + String(currentDistCm, 1);
  sendHttpRequest(sensorPath);

  // 2. Geriye dönük uyumluluk için standart /api/distance
  String distPath = "/api/distance?val=" + String(currentDistCm, 1);
  sendHttpRequest(distPath);
}

// ------------------------------------------
// SETUP
// ------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n==========================================");
  Serial.println("🚀 NodeMCU ToF & SHT3x Klima Otomasyonu");
  Serial.println("==========================================");

  pinMode(ledPin, OUTPUT);
  digitalWrite(ledPin, HIGH); // Kapalı (Active-Low)
  pinMode(buttonPin, INPUT_PULLUP);

  // I2C Başlat
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000); // 100 kHz

  // 1. SHT3x Başlat (Önce 0x44, ardından 0x45)
  if (sht31.begin(0x44)) {
    Serial.println("✅ SHT3x Sıcaklık & Nem Sensörü Başlatıldı (Adres: 0x44)");
    shtReady = true;
  } else if (sht31.begin(0x45)) {
    Serial.println("✅ SHT3x Sıcaklık & Nem Sensörü Başlatıldı (Adres: 0x45)");
    shtReady = true;
  } else {
    Serial.println("❌ SHT3x Sensörü Bulunamadı!");
  }

  // 2. VL53L0X Başlat (Uzun Menzil & Yüksek Hassasiyet)
  tofSensor.setTimeout(500);
  if (tofSensor.init()) {
    // Uzun menzil hassasiyetini artır (Geri dönüş sinyal sınırını 0.1 yap)
    tofSensor.setSignalRateLimit(0.1);
    // Lazer darbe periyotlarını artır
    tofSensor.setVcselPulsePeriod(VL53L0X::VcselPeriodPreRange, 18);
    tofSensor.setVcselPulsePeriod(VL53L0X::VcselPeriodFinalRange, 14);
    // Ölçüm bütçesi (50 ms - Hızlı ve kararlı okuma)
    tofSensor.setMeasurementTimingBudget(50000);

    Serial.println("✅ VL53L0X ToF Lazer Sensörü Başlatıldı (Uzun Menzil Modu)");
    tofReady = true;
  } else {
    Serial.println("❌ VL53L0X ToF Sensörü Bulunamadı!");
  }

  // 3. Wi-Fi Bağlantısı ("Wi-Fi ağı" Ağı)
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid, password);

  Serial.printf("📡 Wi-Fi Ağına Bağlanılıyor: %s\n", ssid);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ Wi-Fi Bağlantısı Sağlandı!");
    Serial.printf("📶 Bağlı Ağ (SSID): %s\n", WiFi.SSID().c_str());
    Serial.print("📌 NodeMCU IP: ");
    Serial.println(WiFi.localIP());
    Serial.print("🎯 Hedef ESP32 IP: ");
    Serial.println(esp32_ip);
    blinkLed(300);
  } else {
    Serial.println("\n⚠️ Wi-Fi henüz bağlanamadı! Hotspot'un (2.4 GHz) açık olduğunu kontrol edin.");
  }

  Serial.println("==========================================\n");
}

// ------------------------------------------
// LOOP
// ------------------------------------------
void loop() {
  unsigned long now = millis();

  // ----------------------------------------
  // 1. SENSÖR OKUMALARI
  // ----------------------------------------

  // A. VL53L0X Mesafe Oku (Her 80ms'de bir taze lazer ölçümü)
  static unsigned long lastDistanceRead = 0;
  if (tofReady && (now - lastDistanceRead >= 80)) {
    lastDistanceRead = now;
    uint16_t distMm = tofSensor.readRangeSingleMillimeters();
    if (tofSensor.timeoutOccurred() || distMm >= 8190 || distMm > 1200) {
      currentDistCm = 999.0; // Menzil dışı / Boşta
    } else {
      currentDistCm = distMm / 10.0;
    }
  }

  // B. SHT3x Sıcaklık & Nem Oku (Her 1 saniyede bir güncelle)
  static unsigned long lastSensorRead = 0;
  if (shtReady && (now - lastSensorRead >= 1000)) {
    lastSensorRead = now;
    float t = sht31.readTemperature();
    float h = sht31.readHumidity();
    if (!isnan(t) && !isnan(h)) {
      currentTemp = t;
      currentHum  = h;
    }
  }

  // ----------------------------------------
  // 2. OTOMASYON KURALLARI
  // ----------------------------------------

  // A. EL HAREKETİ (JEST) İLE KLİMA KONTROLÜ
  // El sensörün önünden tamamen çekilince kilidi aç
  if (currentDistCm > 40.0 || currentDistCm >= 999.0) {
    gestureWaitingRelease = false;
  }

  if (!gestureWaitingRelease && (now - lastGestureTime >= gestureCooldown)) {
    // ✋ Kural 1: Yakın El (< 10 cm) -> Klimayı AÇ
    if (currentDistCm > 1.0 && currentDistCm < 10.0) {
      Serial.printf("✋ [YAKIN EL HAREKETİ ALGILANDI] Mesafe: %.1f cm -> Klimayı AÇIYORUM!\n", currentDistCm);
      sendKlimaCommand("1");
      lastGestureTime = now;
      gestureWaitingRelease = true;
    }
    // 🖐️ Kural 2: Uzak El (20 - 35 cm, ~30 cm) -> Klimayı KAPAT
    else if (currentDistCm >= 20.0 && currentDistCm <= 35.0) {
      Serial.printf("🖐️ [30 CM EL HAREKETİ ALGILANDI] Mesafe: %.1f cm -> Klimayı KAPATIYORUM!\n", currentDistCm);
      sendKlimaCommand("0");
      lastGestureTime = now;
      gestureWaitingRelease = true;
    }
  }

  // B. SICAKLIK EŞİK KONTROLÜ (> 25.0 °C)
  if (shtReady && currentTemp > 0) {
    // Sıcaklık 25°C üzerine çıktığında bir kez tetikle
    if (currentTemp >= TEMP_AC_THRESHOLD && !tempTriggered) {
      Serial.printf("🌡️ [SICAKLIK UYARISI] Oda Sıcaklığı: %.2f °C (Eşik: %.1f °C) -> Klima Otomatik AÇILIYOR!\n", 
                    currentTemp, TEMP_AC_THRESHOLD);
      sendKlimaCommand("1");
      tempTriggered = true; // Sıcaklık düşene kadar tekrar etme
    }
    // Histerezis: Sıcaklık 24°C altına düşünce kilidi aç
    else if (currentTemp < TEMP_HYSTERESIS && tempTriggered) {
      Serial.printf("❄️ [SICAKLIK NORMAL] Oda Sıcaklığı: %.2f °C'ye geriledi. Sıcaklık eşiği sıfırlandı.\n", currentTemp);
      tempTriggered = false;
    }
  }

  // ----------------------------------------
  // 3. FLASH BUTONU İLE MANUEL TEST (TOGGLE)
  // ----------------------------------------
  int currentButtonState = digitalRead(buttonPin);
  if (lastButtonState == HIGH && currentButtonState == LOW) {
    if (now - lastDebounceTime > debounceDelay) {
      lastDebounceTime = now;
      Serial.println("\n🔘 [FLASH BUTONUNA BASILDI] Manuel Klima Toggle İsteği Gönderiliyor...");
      sendHttpRequest("/api/klima?cmd=toggle");
    }
  }
  lastButtonState = currentButtonState;

  // ----------------------------------------
  // 4. PERİYODİK TELEMETRİ & SERİ PORT LOG
  // ----------------------------------------
  if (now - lastTelemetryTime >= telemetryInterval) {
    lastTelemetryTime = now;

    // Seri Porta Anlık Durum Bas
    Serial.printf("[CANLI] 🌡️ Sıcaklık: %.1f°C | 💧 Nem: %%%.1f | 📏 Mesafe: ", currentTemp, currentHum);
    if (currentDistCm >= 999.0) {
      Serial.print("Menzil Dışı");
    } else {
      Serial.printf("%.1f cm", currentDistCm);
    }
    Serial.printf(" | Wi-Fi: %s\n", (WiFi.status() == WL_CONNECTED) ? "Bağlı" : "Kopuk");

    // ESP32'ye telemetri gönder
    sendTelemetryData();
  }

  delay(30); // Küçük işlemci dinlenmesi (WDT besler)
}


