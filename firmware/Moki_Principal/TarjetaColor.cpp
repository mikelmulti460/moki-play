#include "TarjetaColor.h"

#include <MFRC522.h>
#include <string.h>

namespace {
constexpr const char *CODIGOS[] = {
    "MOKI-ROJO", "MOKI-AMARILLO", "MOKI-CELESTE", "MOKI-VERDE", "MOKI-MORADO"};

uint8_t colorDelTexto(const uint8_t *texto, size_t longitud) {
  for (uint8_t color = 0; color < sizeof(CODIGOS) / sizeof(CODIGOS[0]); ++color) {
    if (strlen(CODIGOS[color]) == longitud && memcmp(texto, CODIGOS[color], longitud) == 0) {
      return color + 1;
    }
  }
  return 0;
}

uint8_t colorNdef(const uint8_t *datos, size_t disponible) {
  size_t posicion = 0;
  while (posicion < disponible) {
    const uint8_t tipo = datos[posicion++];
    if (tipo == 0) continue;
    if (tipo == 0xfe || posicion == disponible) return 0;
    size_t longitud = datos[posicion++];
    if (longitud == 0xff) {
      if (disponible - posicion < 2) return 0;
      longitud = (size_t(datos[posicion]) << 8) | datos[posicion + 1];
      posicion += 2;
    }
    if (longitud > disponible - posicion) return 0;
    if (tipo != 0x03) {
      posicion += longitud;
      continue;
    }

    // Un único registro NDEF Text corto, UTF-8, sin ID.
    const uint8_t *mensaje = datos + posicion;
    if (longitud < 5 || mensaje[0] != 0xd1 || mensaje[1] != 1 ||
        longitud != size_t(mensaje[2]) + 4 || mensaje[3] != 'T' ||
        (mensaje[4] & 0xc0) != 0) return 0;
    const size_t inicioTexto = 5 + (mensaje[4] & 0x3f);
    if (inicioTexto > longitud) return 0;
    return colorDelTexto(mensaje + inicioTexto, longitud - inicioTexto);
  }
  return 0;
}

bool leerBloque(MFRC522 &lector, uint8_t bloque, uint8_t *datos) {
  uint8_t lectura[18];
  uint8_t cantidad = sizeof(lectura);
  if (lector.MIFARE_Read(bloque, lectura, &cantidad) != MFRC522::STATUS_OK) return false;
  memcpy(datos, lectura, 16);
  return true;
}

bool autenticar(MFRC522 &lector, uint8_t bloque, MFRC522::MIFARE_Key clave) {
  return lector.PCD_Authenticate(MFRC522::PICC_CMD_MF_AUTH_KEY_A, bloque, &clave, &lector.uid) ==
         MFRC522::STATUS_OK;
}

uint8_t primerSectorNdef(MFRC522 &lector, uint8_t maxSector) {
  MFRC522::MIFARE_Key claveDirectorio = {{0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5}};
  uint8_t directorio[32];
  if (!autenticar(lector, 1, claveDirectorio) || !leerBloque(lector, 1, directorio) ||
      !leerBloque(lector, 2, directorio + 16)) return 0;
  for (uint8_t sector = 1; sector <= maxSector; ++sector) {
    const uint8_t posicion = sector * 2;
    if (directorio[posicion] == 0x03 && directorio[posicion + 1] == 0xe1) return sector;
  }
  return 0;
}

uint8_t leerClassic(MFRC522 &lector, uint8_t maxSector) {
  const uint8_t sector = primerSectorNdef(lector, maxSector);
  if (!sector) return 0;
  const uint8_t bloque = sector * 4;
  MFRC522::MIFARE_Key claveNdef = {{0xd3, 0xf7, 0xd3, 0xf7, 0xd3, 0xf7}};
  uint8_t datos[48];
  if (!autenticar(lector, bloque, claveNdef)) return 0;
  for (uint8_t index = 0; index < 3; ++index) {
    if (!leerBloque(lector, bloque + index, datos + 16 * index)) return 0;
  }
  return colorNdef(datos, sizeof(datos));
}
}

uint8_t TarjetaColor::leer(MFRC522 &lector) {
  switch (lector.PICC_GetType(lector.uid.sak)) {
    case MFRC522::PICC_TYPE_MIFARE_UL: {
      uint8_t datos[48];
      for (uint8_t i = 0; i < sizeof(datos) / 16; ++i) {
        if (!leerBloque(lector, 4 + 4 * i, datos + 16 * i)) return 0;
      }
      return colorNdef(datos, sizeof(datos));
    }
    case MFRC522::PICC_TYPE_MIFARE_MINI:
      return leerClassic(lector, 4);
    case MFRC522::PICC_TYPE_MIFARE_1K:
    case MFRC522::PICC_TYPE_MIFARE_4K:
      return leerClassic(lector, 15);
    default:
      return 0;
  }
}
