# Sincroniza tu Moki

App Android en React Native y Expo. La configuración se hace por Bluetooth LE con el ESP32 y Espressif Security 2. El ESP32 guarda la red y vuelve a conectarse al arrancar.

## Compilación local

Con Node 22, JDK 17 y el SDK Android configurados, ejecuta desde este directorio:

```sh
npm ci
npx expo prebuild --platform android
cd android
./gradlew :app:assembleRelease
```

El APK se genera en `android/app/build/outputs/apk/release/app-release.apk`. Esta variante incluye el JavaScript y usa la firma local de desarrollo del proyecto. Se puede instalar con `adb install -r`. La compilación inicial descarga las dependencias.

## Conectar el ESP32

1. Carga [Moki_Principal](../../firmware/Moki_Principal/Moki_Principal.ino) con Arduino-ESP32 3.3.7 para una placa ESP32 de 4 MB. El sketch incluye su tabla de particiones, con una ranura de aplicación de 2.5 MiB y el historial LittleFS en su ubicación original. Para Arduino CLI, añade `--build-property upload.maximum_size=2621440` al comando de compilación.
2. Mantén pulsado el botón 3 durante tres segundos. El aro alterna a morado al abrir la ventana de vinculación.
3. En la app toca **Escanear QR de mi Moki** y enfoca la etiqueta de la placa. Luego toca **Buscar Moki**, concede el permiso de Bluetooth y elige una red de 2.4 GHz. Escribe la contraseña de esa red en el teléfono.
4. Para una placa sin etiqueta, usa **Vincular con código**. El monitor serie a 115200 muestra el código local al enviar `p` con el emparejamiento activo. Si abrirlo reinicia la placa, envía primero `b`.
5. Cuando el ESP32 confirma la conexión, la app guarda la vinculación y abre el calendario. En las siguientes aperturas vuelve al calendario automáticamente. Por USB se puede observar `MOKI WIFI obtuvo IP` y consultar el historial RFID con `h`.

## Tarjetas y calendario

Graba un solo registro **NDEF de tipo Texto** en una tarjeta grabable. Escribe el código exacto, en mayúsculas y sin espacios.

| Color | Código | Etiqueta del calendario |
| --- | --- | --- |
| Rojo | `MOKI-ROJO` | Molesto |
| Amarillo | `MOKI-AMARILLO` | Feliz |
| Celeste | `MOKI-CELESTE` | Triste |
| Verde | `MOKI-VERDE` | Calmado |
| Morado | `MOKI-MORADO` | Miedo |

El lector acepta etiquetas NFC Forum Type 2, como NTAG213, y MIFARE Classic con formato NDEF y la zona de datos NFC en los primeros 15 sectores. El Moki solo guarda y señala las tarjetas con uno de los cinco códigos de la tabla.

Al leer un código conocido, el aro destella en el color de la tarjeta. En la app abre **Ver calendario** y toca **Descargar lecturas** con el teléfono y Moki en la misma red Wi‑Fi. La app descubre los Moki por mDNS y guarda solo las lecturas nuevas en SQLite. Los cinco colores funcionan como filtros y al pulsar un día aparece su lista de interacciones.

Se mantienen **24 bytes por lectura** en el ESP32. El color y el indicador de fecha usan el byte reservado que ya existía. El teléfono aporta la hora al descargar por primera vez tras encender Moki. Mientras Moki siga encendido, esa descarga puede fechar las lecturas del mismo arranque. Las lecturas antiguas sin referencia horaria se cuentan como **sin fecha**.

## Si Moki pierde el Wi‑Fi

- Moki sigue guardando las tarjetas y reintenta la red guardada con intervalos crecientes, hasta un minuto.
- La app conserva el calendario local e indica si el teléfono está fuera del Wi‑Fi o si no encuentra un Moki en la red. Al volver a la app o tocar **Descargar lecturas**, vuelve a buscarlo y descarga las pendientes.
- Usa **Cambiar Wi‑Fi de Moki** si cambian la red o su contraseña. Pulsa **Buscar mi Moki** para usar la credencial guardada en Android. Al cambiar de celular o reinstalar la app se puede escanear la misma etiqueta.
