# ESP32 WiFiManager + MQTT Topic Dinamis

Proyek ini berisi contoh firmware ESP32 berbasis Arduino/PlatformIO dengan fitur:

1. **WiFiManager** untuk memilih SSID secara fleksibel melalui captive portal.
2. **MQTT dinamis** dengan topic konfigurasi yang bisa diubah dari Node-RED/dashboard.
3. **Penyimpanan konfigurasi** ke NVS (`Preferences`) supaya topic tetap mengikuti konfigurasi terakhir setelah ESP32 restart.

## Library yang dipakai

- `WiFiManager`
- `PubSubClient`
- `ArduinoJson`

## Cara kerja topic dinamis

ESP32 menyimpan tiga topic penting:

- `config_topic`: topic khusus untuk menerima konfigurasi baru.
- `subscribe_topic`: topic command/perintah untuk ESP32.
- `publish_topic`: topic telemetry/status dari ESP32.

Secara default format topic adalah:

- `esp32/<DEVICE_ID>/config`
- `esp32/<DEVICE_ID>/command`
- `esp32/<DEVICE_ID>/telemetry`

Saat Node-RED mengirim payload JSON ke `config_topic`, ESP32 akan:

1. Parse payload dengan callback MQTT.
2. Update topic baru bila ada perubahan.
3. Menyimpan hasilnya ke NVS.
4. Subscribe ulang ke topic command yang baru.
5. Menggunakan topic baru lagi setelah restart.

> Supaya konfigurasi tetap diterima setelah perangkat restart, kirim pesan konfigurasi dari Node-RED sebagai **retained message**.

## Contoh payload konfigurasi dari Node-RED

Kirim ke `config_topic`:

```json
{
  "publish_topic": "gedung/lantai1/sensor/status",
  "subscribe_topic": "gedung/lantai1/sensor/cmd"
}
```

Atau sekalian ubah broker/topic lain:

```json
{
  "mqtt_host": "broker.emqx.io",
  "mqtt_port": 1883,
  "mqtt_user": "",
  "mqtt_password": "",
  "config_topic": "gedung/lantai1/device01/config",
  "publish_topic": "gedung/lantai1/device01/status",
  "subscribe_topic": "gedung/lantai1/device01/cmd"
}
```

## Contoh command MQTT

Kirim ke `subscribe_topic`:

- `ping` → ESP32 akan publish status `pong`
- `{"command":"restart"}` → ESP32 restart

## Cara upload

1. Install PlatformIO.
2. Buka folder project ini.
3. Build dan upload ke board ESP32.

```bash
pio run
pio run --target upload
pio device monitor
```

## WiFiManager

Saat ESP32 belum punya kredensial WiFi, akan muncul access point:

- **SSID**: `ESP32-Setup-<DEVICE_ID>`
- **Password**: `12345678`

Dari captive portal itu Anda bisa mengatur:

- SSID & password WiFi
- MQTT host
- MQTT port
- MQTT user
- MQTT password
- `config_topic`

## Catatan integrasi Node-RED

Agar perubahan topic benar-benar bertahan dan otomatis dipakai ulang setelah restart:

1. Node-RED publish JSON konfigurasi ke `config_topic`.
2. Aktifkan opsi **retain** pada node MQTT out.
3. Restart ESP32.
4. ESP32 subscribe ke `config_topic`, menerima retained config, lalu memuat topic terbaru.
