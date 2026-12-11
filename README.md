# Módulo de Notificaciones y Descanso Visual (`ESP32-S3 + RLCD 4.2" + LVGL + FreeRTOS`)

Firmware embebido en C sobre **ESP-IDF**, **FreeRTOS** y **LVGL** para un nodo **ESP32-S3** con pantalla **Reflective LCD (RLCD) monocroma de 4,2"** (300×400 px, controlador ST7305), recepción de notificaciones locales por HTTP/REST (`POST /api/v1/notification`), filtrado por lista blanca (*whitelist*) persistida en NVS, panel web local y gestión de pausas de **descanso visual**.

## Estructura del Repositorio

```text
modulo-notificaciones-rlcd/
├── .gitignore
├── CMakeLists.txt
├── partitions.csv
├── sdkconfig.defaults
├── README.md
├── docs/
│   ├── Documento_Arquitectura_SAD.pdf
│   └── Especificacion_Requerimientos_SRS.pdf
├── main/
│   ├── CMakeLists.txt
│   ├── idf_component.yml
│   ├── lv_conf.h
│   └── main.c
└── components/
    ├── gui_rlcd/
    │   ├── CMakeLists.txt
    │   ├── gui_rlcd.c
    │   └── include/gui_rlcd.h
    ├── http_server/
    │   ├── CMakeLists.txt
    │   ├── http_server.c
    │   └── include/http_server.h
    ├── peripherals/
    │   ├── CMakeLists.txt
    │   ├── peripherals.c
    │   └── include/peripherals.h
    ├── power_mgmt/
    │   ├── CMakeLists.txt
    │   ├── power_mgmt.c
    │   └── include/power_mgmt.h
    ├── visual_rest/
    │   ├── CMakeLists.txt
    │   ├── visual_rest.c
    │   └── include/visual_rest.h
    └── wifi_manager/
        ├── CMakeLists.txt
        ├── wifi_manager.c
        └── include/wifi_manager.h
```

## Pines y Buses Configurados (ESP32-S3)

* **Display RLCD 4.2" (ST7305, 300×400 px, SPI 4 hilos):** `SCK = GPIO 11`, `MOSI/DIN = GPIO 12`, `CS = GPIO 40`, `DC/DS = GPIO 5`, `TE = GPIO 6`, `RST = GPIO 41`.
* **Bus I2C Master (SHTC3 `0x70` / PCF85063 `0x51`):** `SDA = GPIO 13`, `SCL = GPIO 14` (protegido con mutex `xSemaphoreI2C`).
* **Interrupción RTC:** `GPIO 15`.
* **Audio / Pulso Prioridad 5 (`PA_CTRL`):** `GPIO 46` (y bus I2S configurado en `SCLK = GPIO 9`, `LRCK = GPIO 45`, `ASOUT = GPIO 10`, `DSDIN = GPIO 8`, `MCLK = GPIO 16`).
* **Batería (ADC1):** `GPIO 1` (`ADC1_CH0`).

## Endpoints HTTP Locales (Puerto 80)

* `GET /` — Panel web local para enviar notificaciones, confirmar descanso visual y consultar historial/estado.
* `POST /api/v1/notification` — Valida JSON (`app`, `sender`, `message`, `priority`, `timestamp`), aplica lista blanca (hasta 10 apps en NVS + sistema) y encola en `xQueueNotif`.
* `GET /api/v1/notifications` — Devuelve en JSON las últimas 20 notificaciones recibidas.
* `GET /api/v1/status` — Informa estado Wi-Fi, RSSI, temperatura, humedad, batería, memoria libre, modo de energía y tiempo restante de descanso visual.
* `POST /api/v1/visual-rest/ack` — Confirma y reinicia el ciclo de descanso visual y registra actividad.

## Compilación y Flasheo (ESP-IDF)

```bash
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```
*(Reemplazar `COMx` por el puerto serie correspondiente, por ejemplo `COM4` en Windows o `/dev/ttyUSB0` en Linux).*
