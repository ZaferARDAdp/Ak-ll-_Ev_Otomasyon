#include <Wire.h>
#include <VL53L0X.h>
#include <Adafruit_SHT31.h>

// NodeMCU I2C Pinleri
// D1 = GPIO5 (SCL)
// D2 = GPIO4 (SDA)
#define I2C_SDA D2
#define I2C_SCL D1

VL53L0X tofSensor;
Adafruit_SHT31 sht31 = Adafruit_SHT31();

bool tofFound = false;
bool shtFound = false;

void scanI2C() {
  Serial.println("\n--- I2C Veri Yolu Taraniyor ---");
  byte count = 0;
  for (byte i = 1; i < 127; i++) {
    Wire.beginTransmission(i);
    if (Wire.endTransmission() == 0) {
      Serial.print("  [BULUNDU] I2C Cihazi Adres: 0x");
      if (i < 16) Serial.print("0");
      Serial.print(i, HEX);
      if (i == 0x29) Serial.print(" (VL53L0X ToF Mesafe Sensöru)");
      if (i == 0x44 || i == 0x45) Serial.print(" (SHT3x Sicaklik/Nem Sensöru)");
      Serial.println();
      count++;
    }
  }
  if (count == 0) {
    Serial.println("  [UYARI] Hicbir I2C cihazi bulunamadi! Baglantilari (SDA, SCL, VCC, GND) kontrol edin.");
  } else {
    Serial.printf("  Toplam %d cihaz bulundu.\n", count);
  }
  Serial.println("-------------------------------\n");
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n==========================================");
  Serial.println("🚀 NodeMCU VL53L0X & SHT3x Sensor Testi");
  Serial.println("==========================================");
  Serial.printf("I2C Pinleri: SCL -> D1 (GPIO%d), SDA -> D2 (GPIO%d)\n", I2C_SCL, I2C_SDA);

  // I2C baslat (NodeMCU icin D2=SDA, D1=SCL)
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000); // 100 kHz Standart Hız

  scanI2C();

  // 1. SHT3x Baslatma (Once 0x44, olmazsa 0x45 dener)
  if (sht31.begin(0x44)) {
    Serial.println("✅ SHT3x Sicaklik/Nem Sensoru Baslatildi (Adres: 0x44)");
    shtFound = true;
  } else if (sht31.begin(0x45)) {
    Serial.println("✅ SHT3x Sicaklik/Nem Sensoru Baslatildi (Adres: 0x45)");
    shtFound = true;
  } else {
    Serial.println("❌ SHT3x Sensoru Baslatilamadi! Kablolari kontrol edin.");
  }

  // 2. VL53L0X Baslatma
  tofSensor.setTimeout(500);
  if (tofSensor.init()) {
    tofSensor.startContinuous(100); // 100ms araliklarla surekli olcum
    Serial.println("✅ VL53L0X ToF Mesafe Sensoru Baslatildi");
    tofFound = true;
  } else {
    Serial.println("❌ VL53L0X Sensoru Baslatilamadi! Kablolari kontrol edin.");
  }

  Serial.println("\n--- Canli Okuma Basliyor ---");
}

void loop() {
  // 1. Sicaklik ve Nem Oku
  if (shtFound) {
    float temp = sht31.readTemperature();
    float hum = sht31.readHumidity();
    if (!isnan(temp) && !isnan(hum)) {
      Serial.printf("🌡️ Sicaklik: %.2f °C | 💧 Nem: %.2f %%", temp, hum);
    } else {
      Serial.print("🌡️ Sicaklik: OKUMA HATASI");
    }
  } else {
    Serial.print("🌡️ SHT3x YOK");
  }

  Serial.print("  ||  ");

  // 2. Mesafe Oku
  if (tofFound) {
    uint16_t distMm = tofSensor.readRangeContinuousMillimeters();
    if (tofSensor.timeoutOccurred()) {
      Serial.print("📏 Mesafe: ZAMAN ASIMI");
    } else if (distMm >= 8190) {
      Serial.print("📏 Mesafe: MENZIL DISI");
    } else {
      float distCm = distMm / 10.0;
      Serial.printf("📏 Mesafe: %.1f cm (%d mm)", distCm, distMm);

      // Algılama durum testi
      if (distCm < 10.0) {
        Serial.print("  👉 [YAKIN - KLIMA AÇILIR]");
      } else if (distCm >= 20.0 && distCm <= 35.0) {
        Serial.print("  👉 [UZAK - KLIMA KAPANIR]");
      }
    }
  } else {
    Serial.print("📏 VL53L0X YOK");
  }

  Serial.println();
  delay(500);
}


