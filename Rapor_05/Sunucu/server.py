import os
import sys
import time
import json
import re
import threading
import urllib.request
import urllib.parse

# UTF-8 Konsol Çıktısı (Windows cp1254 Emoji Hatasını Önler)
if hasattr(sys.stdout, 'reconfigure'):
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
if hasattr(sys.stderr, 'reconfigure'):
    sys.stderr.reconfigure(encoding='utf-8', errors='replace')

from flask import Flask, jsonify, request, send_from_directory

# Windows pySerial Fix for CH340 Error 31
try:
    import serial
    import serial.serialwin32
    orig_reconf = serial.serialwin32.Serial._reconfigure_port
    def patched_reconf(self):
        try:
            orig_reconf(self)
        except Exception:
            pass
    serial.serialwin32.Serial._reconfigure_port = patched_reconf
except Exception:
    serial = None

app = Flask(__name__, static_folder='web', static_url_path='')

ESP32_IP = "ESP32_IP_ADRESI"
PORT = 3000

# Global Paylaşılan Durum
state = {
    "klima_power": False,
    "distance": 0.0,
    "temp": 28.8,
    "humidity": 44.2,
    "esp32_online": False,
    "nodemcu_online": False,
    "nodemcu_source": "Bekleniyor",
    "esp32_ip": ESP32_IP,
    "last_seen_esp32": 0,
    "last_seen_nodemcu": 0,
    "threshold_temp": 25.0,
    "events": []
}
state_lock = threading.Lock()

def add_event(icon, text, category="info"):
    timestamp = time.strftime("%H:%M:%S")
    evt = {
        "time": timestamp,
        "icon": icon,
        "text": text,
        "category": category
    }
    with state_lock:
        state["events"].insert(0, evt)
        if len(state["events"]) > 40:
            state["events"].pop()
    print(f"[{timestamp}] {icon} {text}")

# -------------------------------------------------------------
# 1. ESP32 POLLING THREAD (Arka Planda ESP32 ile Senkronizasyon)
# -------------------------------------------------------------
def esp32_poller():
    while True:
        try:
            url = f"http://{ESP32_IP}/api/status"
            req = urllib.request.Request(url, headers={'User-Agent': 'DashboardHub/1.0'})
            with urllib.request.urlopen(req, timeout=1.5) as resp:
                data = json.loads(resp.read().decode('utf-8'))
                with state_lock:
                    prev_klima = state["klima_power"]
                    curr_klima = bool(data.get("klima_power", False))
                    state["klima_power"] = curr_klima
                    state["esp32_online"] = True
                    state["last_seen_esp32"] = time.time()
                    
                    # Eğer NodeMCU mesafeyi ESP32'ye gönderdiyse al
                    if "distance" in data and float(data["distance"]) > 0:
                        state["distance"] = float(data["distance"])
                    
                if prev_klima != curr_klima:
                    if curr_klima:
                        add_event("❄️", "Klima AÇIK konuma geçti (ESP32 Onayladı)", "success")
                    else:
                        add_event("🛑", "Klima KAPALI konuma geçti (ESP32 Onayladı)", "warning")
        except Exception:
            with state_lock:
                state["esp32_online"] = False
        time.sleep(1.8)

# -------------------------------------------------------------
# 2. NODEMCU SERİ PORT (COM3) DİNLEYİCİ THREAD
# -------------------------------------------------------------
def nodemcu_serial_reader():
    if not serial:
        return
    while True:
        try:
            s = serial.Serial('COM3', 115200, timeout=1)
            print("✅ NodeMCU COM3 portuna bağlandı. Canlı veriler okunuyor...")
            with state_lock:
                state["nodemcu_online"] = True
                state["nodemcu_source"] = "USB (COM3)"
            
            while True:
                line = s.readline()
                if line:
                    txt = line.decode('utf-8', errors='ignore').strip()
                    if not txt:
                        continue
                    
                    with state_lock:
                        state["nodemcu_online"] = True
                        state["last_seen_nodemcu"] = time.time()
                        state["nodemcu_source"] = "USB (COM3)"

                    # Sıcaklık & Nem Yakala
                    # [CANLI] 🌡️ Sıcaklık: 28.8°C | 💧 Nem: %44.4 | 📏 Mesafe: 4.0 cm
                    temp_match = re.search(r'S[ıi]cakl[ıi]k:\s*([\d\.]+)', txt, re.IGNORECASE)
                    hum_match  = re.search(r'Nem:\s*%?([\d\.]+)', txt, re.IGNORECASE)
                    dist_match = re.search(r'Mesafe:\s*([\d\.]+)\s*cm', txt, re.IGNORECASE)

                    with state_lock:
                        if temp_match:
                            state["temp"] = float(temp_match.group(1))
                        if hum_match:
                            state["humidity"] = float(hum_match.group(1))
                        if dist_match:
                            state["distance"] = float(dist_match.group(1))

                    # Jest ve Olay Yakalama
                    if "YAKIN EL HAREKET" in txt:
                        add_event("✋", f"Yakın El Hareketi Algılandı ({state.get('distance')} cm) -> Klima Açılıyor", "success")
                    elif "30 CM EL HAREKET" in txt or "UZAK EL HAREKET" in txt:
                        add_event("🖐️", f"30 cm Uzak El Hareketi Algılandı ({state.get('distance')} cm) -> Klima Kapatılıyor", "warning")
                    elif "SICAKLIK UYARISI" in txt:
                        add_event("🔥", f"Sıcaklık 25°C Eşiğini Aştı ({state.get('temp')} °C) -> Otomatik Klima Açma Sinyali", "danger")

        except Exception as e:
            # Port meşgul veya takılı değilse bekle
            time.sleep(3.0)

# -------------------------------------------------------------
# 3. REST API ENDPOINTS
# -------------------------------------------------------------

@app.after_request
def add_cors(response):
    response.headers['Access-Control-Allow-Origin'] = '*'
    response.headers['Access-Control-Allow-Headers'] = '*'
    response.headers['Access-Control-Allow-Methods'] = '*'
    return response

@app.route('/')
def serve_index():
    return send_from_directory('web', 'index.html')

@app.route('/api/status')
def get_status():
    now = time.time()
    with state_lock:
        state["esp32_online"] = (now - state["last_seen_esp32"] < 6) if state["last_seen_esp32"] > 0 else False
        state["nodemcu_online"] = (now - state["last_seen_nodemcu"] < 8) if state["last_seen_nodemcu"] > 0 else False
        return jsonify(state)

@app.route('/api/klima')
def control_klima():
    cmd = request.args.get('cmd', 'toggle').lower()
    
    # ESP32 formatına dönüştür: "1", "0", "toggle"
    esp_cmd = cmd
    if cmd in ['on', '1', 'ac']:
        esp_cmd = "1"
    elif cmd in ['off', '0', 'kapat']:
        esp_cmd = "0"
    elif cmd in ['toggle']:
        esp_cmd = "toggle"

    try:
        url = f"http://{ESP32_IP}/api/klima?cmd={esp_cmd}"
        req = urllib.request.Request(url, headers={'User-Agent': 'DashboardHub/1.0'})
        with urllib.request.urlopen(req, timeout=2.5) as resp:
            data = json.loads(resp.read().decode('utf-8'))
            with state_lock:
                state["klima_power"] = bool(data.get("klima_power", False))
                state["esp32_online"] = True
                state["last_seen_esp32"] = time.time()
                
            status_txt = "AÇIK" if state["klima_power"] else "KAPALI"
            add_event("⚡", f"Web Arayüzünden Klima Komutu Gönderildi: {status_txt}", "action")
            return jsonify({"success": True, "klima_power": state["klima_power"]})
    except Exception as e:
        return jsonify({"success": False, "error": str(e)}), 500

@app.route('/api/sensor')
@app.route('/api/telemetry')
def receive_telemetry():
    # NodeMCU Wi-Fi üzerinden buraya veri atarsa: /api/sensor?temp=...&hum=...&dist=...
    with state_lock:
        state["nodemcu_online"] = True
        state["last_seen_nodemcu"] = time.time()
        state["nodemcu_source"] = "Wi-Fi HTTP"

        if "temp" in request.args:
            try: state["temp"] = float(request.args.get("temp"))
            except: pass
        if "hum" in request.args:
            try: state["humidity"] = float(request.args.get("hum"))
            except: pass
        if "dist" in request.args:
            try: state["distance"] = float(request.args.get("dist"))
            except: pass

    return jsonify({"status": "ok"})

if __name__ == '__main__':
    add_event("🚀", "Akıllı Ev Hub ve Web Dashboard Başlatıldı (Port 3000)", "info")
    
    # Thread'leri Başlat
    t1 = threading.Thread(target=esp32_poller, daemon=True)
    t1.start()

    t2 = threading.Thread(target=nodemcu_serial_reader, daemon=True)
    t2.start()

    print("=" * 60)
    print(f"🌐 AKILLI EV WEB ARAYÜZÜ YAYINDA!")
    print(f"💻 Bilgisayardan Giriş:   http://localhost:{PORT}")
    print(f"📱 Telefondan Giriş:     http://BILGISAYAR_IP_ADRESI:{PORT}")
    print(f"🎯 Hedef ESP32 IP:       {ESP32_IP}")
    print("=" * 60)

    # 0.0.0.0 ile hem yerelden hem telefondan erişime aç
    app.run(host='0.0.0.0', port=PORT, debug=False)


