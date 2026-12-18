#include <Arduino.h>

// ESP32-C6 IR Alıcı ve Verici Pin Konfigürasyonu
#define IR_RECEIVE_PIN 2 // VS1838B Alıcı Sinyal Pini (GPIO 2)
#define IR_SEND_PIN    3 // 2N2222 Transistörlü IR LED Pini (GPIO 3)

#include <IRremote.hpp>

// Hafızada tutulan son sinyal bilgileri
uint16_t lastCommand = 0;
uint16_t lastAddress = 0;
decode_type_t lastProtocol = UNKNOWN;

void setup() {
  Serial.begin(115200);

  // Native USB Seri Bağlantı Bekleme (ESP32-C6)
  unsigned long start = millis();
  while (!Serial && millis() - start < 3000);

  Serial.println("\n=================================================");
  Serial.println("   ESP32-C6 IR Alici-Verici (Kumanda Kopyalayici)");
  Serial.println("=================================================");
  Serial.println(" Pin Baglantilari:");
  Serial.println("   - VS1838B IR Alici (Sinyal) -> GPIO 2");
  Serial.println("   - Transistorlu IR LED (Base)-> GPIO 3");
  Serial.println("-------------------------------------------------");
  Serial.println(" Komutlar (Serial Monitor'e yazabilirsiniz):");
  Serial.println("   'T' veya 'SEND' -> Hafizadaki son kodu tekrar yay");
  Serial.println("   'TEST'         -> Ornek NEC Test Kodu Gonder");
  Serial.println("=================================================");
  Serial.println("Kumanda tusu bekleniyor...\n");

  // IR Alıcıyı Başlat (GPIO 2)
  IrReceiver.begin(IR_RECEIVE_PIN, DISABLE_LED_FEEDBACK);

  // IR Vericiyi Başlat (GPIO 3)
  IrSender.begin(IR_SEND_PIN);
}

void loop() {
  // 1. ALICI KISMI: Kumandadan sinyal geldi mi?
  if (IrReceiver.decode()) {
    if (IrReceiver.decodedIRData.protocol != UNKNOWN) {
      Serial.println("-------------------------------------------------");
      Serial.println("📡 [IR KODU ALGILANDI!]");
      
      // Protokol Adı
      Serial.print("  - Protokol   : ");
      Serial.println(getProtocolString(IrReceiver.decodedIRData.protocol));

      // Adres ve Komut HEX Değerleri
      Serial.print("  - Adres (Add) : 0x");
      Serial.println(IrReceiver.decodedIRData.address, HEX);

      Serial.print("  - Komut (Cmd) : 0x");
      Serial.println(IrReceiver.decodedIRData.command, HEX);

      Serial.print("  - Ham 32-Bit  : 0x");
      Serial.println(IrReceiver.decodedIRData.decodedRawData, HEX);

      // Hafızaya kaydet
      lastAddress = IrReceiver.decodedIRData.address;
      lastCommand = IrReceiver.decodedIRData.command;
      lastProtocol = IrReceiver.decodedIRData.protocol;

      // Örnek Gönderme Kodu
      Serial.println();
      Serial.print("  💡 Gondermek Icin C++ Kodu: ");
      Serial.print("IrSender.write(");
      Serial.print(getProtocolString(IrReceiver.decodedIRData.protocol));
      Serial.print(", 0x");
      Serial.print(lastAddress, HEX);
      Serial.print(", 0x");
      Serial.print(lastCommand, HEX);
      Serial.println(");");
      Serial.println("-------------------------------------------------");
    }

    IrReceiver.resume(); // Alıcıyı sonraki sinyal için sıfırla
  }

  // 2. VERİCİ KISMI: Seri Porttan Komut Geldi mi?
  if (Serial.available() > 0) {
    String input = Serial.readStringUntil('\n');
    input.trim();
    input.toUpperCase();

    if (input == "T" || input == "SEND") {
      if (lastProtocol != UNKNOWN) {
        Serial.print("🚀 Hafizadaki Kod Gonderiliyor -> Adres: 0x");
        Serial.print(lastAddress, HEX);
        Serial.print(" | Komut: 0x");
        Serial.println(lastCommand, HEX);

        // IR Verici Sinyali Gönder (GPIO 3)
        IrSender.write(lastProtocol, lastAddress, lastCommand);
        
        IrReceiver.start(); // Alıcıyı tekrar aktif et
        Serial.println("✅ Sinyal Gonderildi!");
      } else {
        Serial.println("⚠️ Henuz hafizada bir kumanda kodu yok! Önce bir tusa basin.");
      }
    } 
    else if (input == "TEST") {
      Serial.println("🚀 Ornek NEC Test Sinyali Gonderiliyor...");
      IrSender.sendNEC(0x00, 0x12, 0); // Address 0x00, Command 0x12
      IrReceiver.start();
      Serial.println("✅ Test Sinyali Gonderildi!");
    }
  }
}


