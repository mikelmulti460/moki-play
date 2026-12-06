# Firmware de Moki

El sketch principal está en [`Moki_Principal`](Moki_Principal/Moki_Principal.ino). Requiere un ESP32 DevKitC V4 con 4 MB de flash, Arduino-ESP32 3.3.7 y las bibliotecas Adafruit NeoPixel y MFRC522.

## Compilación

Desde la raíz del repositorio:

```sh
arduino-cli compile \
  --fqbn 'esp32:esp32:esp32:FlashSize=4M,PartitionScheme=default' \
  --build-property upload.maximum_size=2621440 \
  firmware/Moki_Principal
```

El sketch incluye su tabla de particiones. Guarda el historial binario en LittleFS, con 24 bytes por lectura.

## Conexiones

| Componente | Conexión al ESP32 |
| --- | --- |
| RC522 SDA/SS, SCK, MISO, MOSI y RST | GPIO5, GPIO18, GPIO19, GPIO25 y GPIO4, respectivamente |
| RC522 alimentación | 3.3 V y GND |
| Aro NeoPixel DIN y alimentación | GPIO16, 5 V y GND |
| DFPlayer TX y RX | GPIO22 y GPIO23, respectivamente. Usa una resistencia en serie de 1 kΩ hacia RX. |
| DFPlayer alimentación | 5 V y GND |
| Botones 1, 2 y 3 | GPIO26, GPIO27 y GPIO32, respectivamente, con el otro terminal a GND |

Mantén presionado el botón 3 durante tres segundos para abrir el emparejamiento por Bluetooth. El monitor serie funciona a 115200 baudios. El comando `h` consulta el historial y `p` muestra el código local mientras el emparejamiento está activo.
