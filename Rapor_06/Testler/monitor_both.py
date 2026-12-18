import serial
import time
import sys
import threading
import serial.serialwin32

# Win32 pySerial SetCommState Error 31 Bypass
orig_reconfigure = serial.serialwin32.Serial._reconfigure_port
def patched_reconfigure(self):
    try:
        orig_reconfigure(self)
    except Exception:
        pass
serial.serialwin32.Serial._reconfigure_port = patched_reconfigure

def monitor_port(port_name, card_label, baud_rate=115200):
    try:
        s = serial.Serial(port_name, baud_rate, timeout=1)
        print(f"✅ {card_label} ({port_name}) bağlantısı sağlandı. Dinleniyor...\n")
        
        while True:
            line = s.readline()
            if line:
                txt = line.decode('utf-8', errors='ignore').strip()
                if txt:
                    formatted_msg = f"[{card_label}] {txt}\n"
                    sys.stdout.buffer.write(formatted_msg.encode('utf-8'))
                    sys.stdout.flush()
    except Exception as e:
        print(f"❌ {card_label} ({port_name}) bağlantı hatası: {e}\n")

if __name__ == "__main__":
    print("=" * 60)
    print("🚀 İKİLİ SERİ PORT İZLEYİCİ (NodeMCU & ESP32-C6)")
    print("=" * 60)

    # NodeMCU (COM5) Thread
    t1 = threading.Thread(target=monitor_port, args=("COM5", "NodeMCU-ESP8266"), daemon=True)
    # ESP32-C6 (COM6) Thread
    t2 = threading.Thread(target=monitor_port, args=("COM6", "ESP32-C6"), daemon=True)

    t1.start()
    t2.start()

    try:
        while True:
            time.sleep(0.5)
    except KeyboardInterrupt:
        print("\nİzleme durduruldu.")


