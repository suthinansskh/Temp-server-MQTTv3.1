# คู่มือการตั้งค่า HiveMQ Cloud สำหรับระบบ Cold Chain

## ภาพรวมระบบ

ระบบ Cold Chain Monitoring ของโรงพยาบาลศรีสะเกษ ใช้ ESP8266 จำนวน 30 เครื่อง ส่งข้อมูลอุณหภูมิผ่าน MQTT ไปยัง HiveMQ Cloud Broker โดยมี Dashboard บนเว็บเบราว์เซอร์แสดงผลแบบ Real-time

```
┌─────────────────────────────────────────────────────────────────────┐
│                       HiveMQ Cloud Broker                          │
│            4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud     │
│                                                                     │
│   Port 8883 (MQTTS/TLS)              Port 8884 (WSS/TLS)          │
│        ▲                                      ▲                     │
│        │                                      │                     │
│   ┌────┴─────────────┐              ┌─────────┴──────────┐         │
│   │  ESP8266 x 30    │              │  Web Dashboard     │         │
│   │  (Publish Only)  │              │  (Subscribe Only)  │         │
│   │  factory/zone-X/ │              │  factory/#          │         │
│   │  temp/DEVICE-ID  │              │                    │         │
│   └──────────────────┘              └────────────────────┘         │
└─────────────────────────────────────────────────────────────────────┘
```

---

## 1. การจัดการสิทธิ์การเข้าถึง (Access Management)

> **สำคัญที่สุด:** HiveMQ Cloud **ไม่อนุญาต** การเชื่อมต่อแบบ Anonymous ทุก Client ต้องมี Username/Password

### ขั้นตอนการสร้าง User

1. เข้าสู่ระบบ [HiveMQ Cloud Console](https://console.hivemq.cloud/)
2. เลือก Cluster ของคุณ
3. ไปที่เมนู **"Access Management"**
4. คลิก **"Add Credentials"** หรือ **"Create User"**

### User สำหรับทดสอบ (Development)

| รายการ       | ค่า            |
|-------------|----------------|
| Username    | `admin`        |
| Password    | `Admin10700`   |
| Permission  | Publish & Subscribe |
| Topic Filter | `factory/#`   |

### User สำหรับ Production (แนะนำ)

เพื่อความปลอดภัยสูงสุด ควรแยก User ดังนี้:

| User            | Username         | Permission     | Topic Filter           | ใช้งานโดย           |
|----------------|------------------|---------------|------------------------|---------------------|
| Dashboard      | `dashboard_read` | Subscribe Only | `factory/#`           | Web Dashboard       |
| ESP8266 Devices | `esp_publish`   | Publish Only   | `factory/#`           | ESP8266 ทั้ง 30 เครื่อง |
| Admin/Debug    | `admin`          | Publish & Subscribe | `factory/#`     | การทดสอบ / Debug    |

> **สำคัญ** ตั้งแต่ firmware 7.2.0 อุปกรณ์ publish 3 topic ไม่ใช่แค่ temp เดียว
> ถ้าจำกัดสิทธิ์ `esp_publish` ไว้แค่ `factory/+/temp/+` ตามคู่มือเดิม **อุปกรณ์จะเชื่อมต่อไม่ได้**
> เพราะ Last Will ชี้ไปที่ topic ที่ไม่มีสิทธิ์ (broker ปฏิเสธตั้งแต่ CONNECT)
> ถ้าต้องการจำกัดสิทธิ์แบบละเอียดแทน `factory/#` ให้ใส่ทั้ง 3 filter นี้:
>
> | Topic Filter | ใช้ทำอะไร |
> |---|---|
> | `factory/+/temp/+` | ค่าอุณหภูมิ ทุก 10 วินาที |
> | `factory/+/status/+` | Last Will + สถานะ online/offline (retained) |
> | `factory/+/ip/+` | ประกาศ IP/MAC/RSSI จากปุ่มในหน้าเว็บอุปกรณ์ |

### การตั้งค่า Topic Permissions

```
Topic Pattern:  factory/#
Permissions:    Publish & Subscribe
```

- `factory/#` จะอนุญาตให้เข้าถึง **ทุก Topic** ที่ขึ้นต้นด้วย `factory/` เช่น:
  - `factory/zone-A/temp/ESP-01`
  - `factory/zone-B/temp/ESP-15`
  - `factory/zone-C/temp/ESP-30`

---

## 2. ข้อมูลการเชื่อมต่อ (Connection Details)

### ข้อมูล Cluster

| รายการ               | ค่า                                                              |
|---------------------|------------------------------------------------------------------|
| Cluster URL         | `4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud`          |
| MQTT Port (TLS)     | `8883`                                                           |
| WebSocket Port (TLS)| `8884`                                                           |
| WebSocket Path      | `/mqtt`                                                          |
| Protocol            | TLS 1.2+ (บังคับ)                                                |

### Full Connection URLs

```
# สำหรับ ESP8266 (MQTTS over TLS)
mqtts://4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud:8883

# สำหรับ Dashboard (WebSocket Secure)
wss://4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud:8884/mqtt
```

### การตั้งค่าใน ESP8266 Firmware (`config.json`)

แก้ไขไฟล์ `data/config.json`:

```json
{
  "mqtt_server": "4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud",
  "mqtt_port": "8883",
  "mqtt_user": "admin",
  "mqtt_pass": "Admin10700",
  "device_id": "ESP-01",
  "device_zone": "zone-A"
}
```

### การตั้งค่าใน Firmware (`main.cpp`)

เปลี่ยนจาก `WiFiClient` เป็น `WiFiClientSecure` เพื่อรองรับ TLS:

```cpp
#include <WiFiClientSecure.h>

// เปลี่ยนจาก:
// WiFiClient espClient;

// เป็น:
WiFiClientSecure espClient;

void setup() {
  // ...
  espClient.setInsecure(); // ใช้ TLS โดยไม่ตรวจสอบ Certificate (สำหรับ ESP8266)
  // หรือใช้ Root CA Certificate สำหรับความปลอดภัยเพิ่ม:
  // espClient.setTrustAnchors(&hivemqCA);

  client.setClient(espClient);
  client.setServer(mqtt_server, atoi(mqtt_port)); // Port 8883
  // ...
}
```

### การตั้งค่า Topic Structure ใน Firmware

เปลี่ยน Topic prefix จาก `hospital/` เป็น `factory/`:

```cpp
// เปลี่ยนจาก:
// snprintf(topic, sizeof(topic), "hospital/temp/%s", device_id);

// เป็น:
snprintf(topic, sizeof(topic), "factory/%s/temp/%s", device_zone, device_id);

// ตัวอย่างผลลัพธ์: factory/zone-A/temp/ESP-01
```

### การตั้งค่าใน Dashboard (`dashboard.html`)

ตั้งค่าได้จากหน้าเว็บโดยตรง ไม่ต้องแก้ไฟล์ — เมนู **ตั้งค่าระบบ (Config)** ที่แถบด้านซ้าย
ค่าที่กรอกจะถูกเก็บไว้ใน `localStorage` ของเบราว์เซอร์เครื่องนั้น

| ช่อง | ค่าที่ใช้ |
| --- | --- |
| HiveMQ host (WSS) | `4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud` |
| Port | `8884` |
| Base topic | `factory` — dashboard subscribe `factory/+/temp/+`, `factory/+/ip/+`, `factory/+/status/+` |
| Username | `admin` หรือ `dashboard_read` สำหรับ Production |
| Password | รหัสผ่านของ user นั้น (ค่าเริ่มต้นฝังไว้ในไฟล์แล้ว เชื่อมต่อได้ทันที) |
| Google Sheets /exec URL | ใช้ดึงกราฟย้อนหลังรายวัน/รายเดือน และข้อมูลรายงาน |

สำหรับการติดตั้งหลายเครื่อง สามารถส่งค่าผ่าน URL hash ได้ครั้งเดียว (ระบบจะบันทึกลง
`localStorage` แล้วลบ hash ทิ้งทันทีเพื่อไม่ให้ค้างในประวัติเบราว์เซอร์):

```
dashboard.html#host=xxx.s1.eu.hivemq.cloud&port=8884&user=dashboard_read&pass=...&gs=https://script.google.com/macros/s/.../exec
```

> แนะนำให้สร้าง user แยกที่มีสิทธิ์ **Subscribe อย่างเดียว** สำหรับ Dashboard
> เพราะรหัสผ่านจะอยู่ในเบราว์เซอร์ของผู้ใช้ทุกคนที่เปิดหน้านี้

---

## 3. โครงสร้าง MQTT Topic

### Topic Hierarchy

```
factory/
├── zone-A/
│   └── temp/
│       ├── ESP-01    → ข้อมูลอุณหภูมิ (เช่น 5.5)
│       ├── ESP-02
│       └── ...
├── zone-B/
│   └── temp/
│       ├── ESP-11
│       └── ...
├── zone-C/
│   └── temp/
│       ├── ESP-21
│       └── ...
└── {zone}/
    ├── temp/{device_name}    → ค่าอุณหภูมิ (JSON) ทุก 10 วินาที
    ├── status/{device_name}  → online / offline (retained, เป็น Last Will)
    └── ip/{device_name}      → ประกาศ IP/MAC จากปุ่มในหน้าเว็บอุปกรณ์
```

### ตัวอย่าง Payload

**Temperature Data** — publish ทุก 10 วินาที (firmware 7.2.0 ขึ้นไป):
```
Topic:   factory/zone-A/temp/MED-FRIDGE-01
Payload: {"t":4.52,"ip":"192.168.1.50","rssi":-63,"fw":"7.2.0"}
```
> แดชบอร์ดยังอ่าน payload แบบตัวเลขล้วน (`5.5`) ของเฟิร์มแวร์รุ่นเก่าได้ด้วย

**Device Status** — retained, ตั้งเป็น Last Will ตอน CONNECT:
```
Topic:   factory/zone-A/status/MED-FRIDGE-01
Payload: online          ← publish เองเมื่อต่อสำเร็จ
         offline         ← broker publish ให้เมื่อสายหลุด, หรืออุปกรณ์ publish เองก่อน reboot/OTA
```

**IP Announcement** — เมื่อกดปุ่ม "Send IP via MQTT" ในหน้าเว็บอุปกรณ์:
```
Topic:   factory/zone-A/ip/MED-FRIDGE-01
Payload: {"name":"MED-FRIDGE-01","ip":"192.168.1.50","mac":"A1:B2:...","rssi":-63,"fw":"7.2.0"}
```

---

## 4. การทดสอบการเชื่อมต่อ (Web Client Test)

### ทดสอบผ่าน HiveMQ Web Client

1. เข้าไปที่เมนู **"Web Client"** ใน HiveMQ Cloud Console
2. ตรวจสอบข้อมูลการเชื่อมต่อ:
   - **Host:** `4bdec66bf5984176a4d9eba86f41c7e9.s1.eu.hivemq.cloud`
   - **Port:** `8884`
   - **Path:** `/mqtt`
3. ใส่ Username & Password ที่สร้างไว้
4. กด **"Connect"**

### ทดสอบ Publish ข้อมูล

| รายการ  | ค่า                              |
|--------|----------------------------------|
| Topic  | `factory/zone-A/temp/TEST-01`   |
| Payload| `5.5`                            |
| QoS    | 0                                |
| Retain | false                            |

### ขั้นตอนการทดสอบ

```
1. เปิด Dashboard ในเบราว์เซอร์
2. ตรวจสอบว่า Dashboard เชื่อมต่อ MQTT สำเร็จ (สถานะ: Connected)
3. ไปที่ HiveMQ Web Client
4. Publish ข้อมูลไปที่ Topic: factory/zone-A/temp/TEST-01
5. ใส่ Payload: 5.5
6. กด Publish
7. ตรวจสอบว่า Dashboard แสดง Card ของ TEST-01 พร้อมอุณหภูมิ 5.5°C
8. ลอง Publish ค่าที่เกินขีดจำกัด เช่น 12.0 เพื่อทดสอบการแจ้งเตือน
```

---

## 5. ข้อควรระวังสำหรับ 30 อุปกรณ์

### ขีดจำกัดของ HiveMQ Cloud (แผน Serverless / Free)

| รายการ                     | ขีดจำกัด       | การใช้งานของเรา         |
|---------------------------|---------------|------------------------|
| Concurrent Connections    | 100           | 30 ESP + 1 Dashboard = **31** ✅ |
| Messages / เดือน           | 10 GB         | ขึ้นกับ Publish Rate     |
| Persistent Sessions       | รองรับ         | ใช้ Clean Session       |

### การตั้งค่า Keep Alive

```cpp
// ใน main.cpp - แนะนำ 60 วินาที
client.setKeepAlive(60);

// หรือใน PubSubClient
#define MQTT_KEEPALIVE 60
```

- **Keep Alive = 60 วินาที** ป้องกัน Broker ตัดการเชื่อมต่อ
- HiveMQ Cloud จะ disconnect หาก Client ไม่ส่ง PING ภายใน 1.5x ของ Keep Alive (90 วินาที)

### การป้องกัน Connection Storm

เมื่อ ESP8266 ทั้ง 30 เครื่องเปิดพร้อมกัน (เช่น หลังไฟดับ) อาจเกิด Connection Storm:

```cpp
// ใน reconnect() - เพิ่ม Random Jitter (มีอยู่แล้วใน Code ปัจจุบัน)
if (now - lastReconnectAttempt > (unsigned long)(5000 + random(0, 2000))) {
  // Reconnect logic...
}
```

### ข้อจำกัดของ ESP8266 กับ TLS

- ESP8266 มี RAM จำกัด (~80KB) การใช้ TLS จะใช้ RAM เพิ่มอีก ~20-30KB
- แนะนำใช้ `espClient.setInsecure()` แทน Full Certificate Validation
- หากพบปัญหา Out of Memory ให้ลด `MQTT_MAX_PACKET_SIZE` ใน `PubSubClient.h`

```cpp
// ใน platformio.ini เพิ่ม:
build_flags =
  -DMQTT_MAX_PACKET_SIZE=512
```

---

## 6. Security Best Practices

### ⚠️ สิ่งที่ต้องทำก่อนใช้งานจริง

1. **เปลี่ยน Password** — ห้ามใช้ `Admin10700` หรือ Password ง่ายๆ ใน Production
2. **แยก User** — ใช้ User แยกสำหรับ Dashboard (Subscribe Only) และ ESP8266 (Publish Only)
3. **จำกัด Topic** — ใช้ Topic Filter ที่แคบที่สุดเท่าที่เป็นไปได้
4. **อย่าเก็บ Credentials ใน Source Code** — ใช้ไฟล์ config แยก และอย่า commit ขึ้น Git

### ตัวอย่างการแยก Permissions (Production)

```
User: esp_publish
  Topic: factory/+/temp/+      → Publish Only
  Topic: factory/+/status/+    → Publish Only   (ต้องมี ไม่งั้น Last Will ทำให้ CONNECT ถูกปฏิเสธ)
  Topic: factory/+/ip/+        → Publish Only

User: dashboard_read
  Topic: factory/#             → Subscribe Only
```

### ตัวอย่าง .gitignore

```gitignore
# ห้าม commit ไฟล์ที่มี credentials
data/config.json
```

---

## 7. Checklist ก่อนเปิดใช้งาน

- [ ] สร้าง User ใน HiveMQ Cloud Console
- [ ] ตั้งค่า Topic Permission เป็น `factory/#` (Publish & Subscribe)
- [ ] แก้ไข `config.json` — เปลี่ยน `mqtt_server` และ `mqtt_port`
- [ ] แก้ไข `main.cpp` — เปลี่ยนเป็น `WiFiClientSecure` + Port 8883
- [ ] แก้ไข `main.cpp` — เปลี่ยน Topic prefix เป็น `factory/`
- [ ] ตรวจค่าเริ่มต้นใน `dashboard.html` (`CFG_DEFAULTS`) — host, port 8884, base topic `factory`, user/pass
- [ ] กรอก Google Sheets `/exec` URL ในหน้า Config เพื่อเปิดใช้กราฟย้อนหลัง/รายงาน
- [ ] ทดสอบผ่าน HiveMQ Web Client — Publish ข้อมูลและตรวจสอบ Dashboard
- [ ] ทดสอบด้วย ESP8266 จริง 1 เครื่อง
- [ ] ทดสอบด้วย ESP8266 ทั้ง 30 เครื่องพร้อมกัน
- [ ] เปลี่ยน Password เป็นค่าที่ปลอดภัยสำหรับ Production
- [ ] แยก User สำหรับ Dashboard และ ESP8266

---

## 8. Troubleshooting

| อาการ                          | สาเหตุที่เป็นไปได้                          | วิธีแก้ไข                                   |
|-------------------------------|--------------------------------------------|--------------------------------------------|
| ESP8266 เชื่อมต่อ MQTT ไม่ได้   | ใช้ WiFiClient แทน WiFiClientSecure        | เปลี่ยนเป็น WiFiClientSecure + setInsecure() |
| Dashboard เชื่อมต่อไม่ได้       | URL ไม่ถูกต้อง / ไม่มี `/mqtt` path         | ตรวจสอบ URL: `wss://....:8884/mqtt`        |
| Authentication Failed          | Username/Password ไม่ตรง                   | ตรวจสอบใน Access Management                |
| ไม่เห็นข้อมูลใน Dashboard      | Topic ไม่ตรงกัน (hospital/ vs factory/)     | ตรวจสอบ Topic prefix ทั้ง Firmware และ Dashboard |
| ESP8266 Disconnect บ่อย        | Keep Alive ต่ำเกินไป / RAM ไม่พอ           | เพิ่ม Keep Alive เป็น 60s / ลด Packet Size |
| Connection Refused             | เกิน Connection Limit (100)                | ตรวจสอบจำนวน Client ที่เชื่อมต่ออยู่         |
| ESP8266 Crash / Reboot Loop   | TLS ใช้ RAM มากเกินไป                       | ใช้ setInsecure() + ลด MQTT_MAX_PACKET_SIZE |
