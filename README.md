# Moki Play

Monorepo de la app Android y el firmware del ESP32. Moki lee las tarjetas RFID, guarda las interacciones en su memoria interna y entrega el historial a la app por la red Wi‑Fi local.

| Componente | Código y preparación |
| --- | --- |
| App Android (React Native y Expo) | [`apps/mobile`](apps/mobile/README.md) |
| Firmware del ESP32 DevKitC V4 | [`firmware/Moki_Principal`](firmware/README.md) |

La app se compila localmente. Para comprobar el TypeScript desde la raíz del repositorio:

```sh
cd apps/mobile
npm ci
npm run typecheck
```

La guía de la app incluye la compilación del APK, la vinculación por QR y los códigos de las cinco tarjetas. La guía del firmware describe el cableado y la compilación para el ESP32.
