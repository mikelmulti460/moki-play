#include "RegistroRFID.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_crc.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

namespace {
constexpr char MONTAJE[] = "/littlefs";
constexpr char PARTICION[] = "spiffs"; // Particion de archivos del esquema Default de Arduino.
constexpr char ACTUAL[] = "/littlefs/rfid-v1.bin";
constexpr char ANTERIOR[] = "/littlefs/rfid-v1.prev";

struct Lectura {
  uint32_t secuencia;
  uint32_t msDesdeArranque;
  uint8_t longitud;
  uint8_t uid[10];
  uint8_t reservado;
  uint32_t crc;
};

static_assert(sizeof(Lectura) == 24 && offsetof(Lectura, crc) == 20, "Formato RFID v1");
constexpr size_t LIMITE_ARCHIVO = (256 * 1024) / sizeof(Lectura);
constexpr size_t LIMITE_CONSULTA = 20;
constexpr uint8_t MARCA_FECHA = 0x80;
constexpr uint8_t MARCA_ARRANQUE = 0x40;
constexpr uint8_t MASCARA_COLOR = 0x07;
constexpr uint32_t FECHA_MINIMA = 1577836800;
constexpr size_t MAX_EVENTOS_PAGINA = (RegistroRFID::MAX_BYTES_PAGINA - 5) / 9;

struct Tramo {
  size_t cantidad = 0;
  uint32_t ultima = 0;
};

Tramo actual;
Tramo anterior;
bool disponible = false;
uint32_t ultimaAlArrancar = 0;

uint32_t segundosArranque() {
  return esp_timer_get_time() / 1000000;
}

bool longitudValida(uint8_t longitud) {
  return longitud == 4 || longitud == 7 || longitud == 10;
}

uint32_t calcularCRC(const Lectura &lectura) {
  return esp_crc32_le(0, reinterpret_cast<const uint8_t *>(&lectura), offsetof(Lectura, crc));
}

bool leer(FILE *archivo, Lectura &lectura) {
  return fread(&lectura, sizeof(lectura), 1, archivo) == 1 &&
         lectura.secuencia != 0 && longitudValida(lectura.longitud) &&
         lectura.crc == calcularCRC(lectura);
}

bool cargarTramo(const char *ruta, Tramo &tramo) {
  tramo = {};
  struct stat info {};
  if (stat(ruta, &info) != 0) return errno == ENOENT;
  if (!S_ISREG(info.st_mode)) return false;

  // Una escritura interrumpida puede dejar bytes al final. La siguiente los sobrescribe.
  tramo.cantidad = info.st_size / sizeof(Lectura);
  if (tramo.cantidad == 0) return true;
  if (tramo.cantidad > LIMITE_ARCHIVO) return false;

  FILE *archivo = fopen(ruta, "rb");
  if (!archivo) return false;
  Lectura ultima{};
  const bool ok = fseek(archivo, (tramo.cantidad - 1) * sizeof(Lectura), SEEK_SET) == 0 &&
                  leer(archivo, ultima) && ultima.secuencia >= tramo.cantidad;
  fclose(archivo);
  if (ok) tramo.ultima = ultima.secuencia;
  return ok;
}

bool cargarHistorial() {
  if (!cargarTramo(ANTERIOR, anterior) || !cargarTramo(ACTUAL, actual)) return false;
  return anterior.cantidad == 0 || actual.cantidad == 0 ||
         actual.ultima - actual.cantidad == anterior.ultima;
}

bool particionVacia() {
  const esp_partition_t *particion = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, PARTICION);
  if (!particion) return false;
  uint8_t bloque[512];
  for (size_t posicion = 0; posicion < particion->size; posicion += sizeof(bloque)) {
    const size_t cantidad = std::min<size_t>(sizeof(bloque), particion->size - posicion);
    if (esp_partition_read(particion, posicion, bloque, cantidad) != ESP_OK) return false;
    for (size_t i = 0; i < cantidad; ++i) {
      if (bloque[i] != 0xff) return false;
    }
  }
  return true;
}

bool escribir(const Lectura &lectura) {
  const int archivo = open(ACTUAL, O_WRONLY | O_CREAT, 0600);
  if (archivo < 0) return false;
  const off_t posicion = actual.cantidad * sizeof(Lectura);
  const bool ok = lseek(archivo, posicion, SEEK_SET) == posicion &&
                  write(archivo, &lectura, sizeof(lectura)) == static_cast<ssize_t>(sizeof(lectura)) &&
                  fsync(archivo) == 0;
  const int cierre = close(archivo);
  return ok && cierre == 0;
}

uint32_t ultimaSecuencia() {
  return actual.cantidad ? actual.ultima : anterior.ultima;
}

void codificar32(uint8_t *destino, uint32_t valor) {
  for (uint8_t i = 0; i < 4; ++i) destino[i] = valor >> (8 * i);
}

uint32_t fechaLectura(const Lectura &lectura, uint32_t ahora, uint32_t inicio) {
  if (lectura.reservado & MARCA_FECHA) return lectura.msDesdeArranque;
  if ((lectura.reservado & MARCA_ARRANQUE) && lectura.secuencia > ultimaAlArrancar &&
      ahora >= FECHA_MINIMA && lectura.msDesdeArranque <= inicio) {
    return ahora - (inicio - lectura.msDesdeArranque);
  }
  return 0;
}

bool exportarTramo(const char *ruta, const Tramo &tramo, uint32_t despuesDe, uint32_t ahora,
                   uint32_t inicio, uint8_t *salida, size_t &cantidad) {
  if (!tramo.cantidad || despuesDe >= tramo.ultima || cantidad == MAX_EVENTOS_PAGINA) return true;
  const uint32_t antesDelTramo = tramo.ultima - tramo.cantidad;
  const size_t offset = despuesDe > antesDelTramo ? despuesDe - antesDelTramo : 0;
  FILE *archivo = fopen(ruta, "rb");
  if (!archivo) return false;
  bool ok = fseek(archivo, offset * sizeof(Lectura), SEEK_SET) == 0;
  for (size_t i = offset; ok && i < tramo.cantidad && cantidad < MAX_EVENTOS_PAGINA; ++i) {
    Lectura lectura;
    ok = leer(archivo, lectura) && lectura.secuencia == antesDelTramo + i + 1;
    if (!ok) break;
    uint8_t *destino = salida + 5 + 9 * cantidad++;
    codificar32(destino, lectura.secuencia);
    codificar32(destino + 4, fechaLectura(lectura, ahora, inicio));
    destino[8] = lectura.reservado & MASCARA_COLOR;
  }
  fclose(archivo);
  return ok;
}

bool mostrarTramo(const char *ruta, const Tramo &tramo, size_t omitir) {
  if (omitir >= tramo.cantidad) return true;
  FILE *archivo = fopen(ruta, "rb");
  if (!archivo) return false;
  bool ok = fseek(archivo, omitir * sizeof(Lectura), SEEK_SET) == 0;
  for (size_t i = omitir; ok && i < tramo.cantidad; ++i) {
    Lectura lectura;
    ok = leer(archivo, lectura) && lectura.secuencia == tramo.ultima - (tramo.cantidad - 1 - i);
    if (!ok) break;
    const uint8_t color = lectura.reservado & MASCARA_COLOR;
    if (lectura.reservado) {
      Serial.printf("LECTURA seq=%" PRIu32 " utc=%" PRIu32 " color=%u uid=", lectura.secuencia,
                    fechaLectura(lectura, time(nullptr), segundosArranque()), color);
    } else {
      Serial.printf("LECTURA seq=%" PRIu32 " ms=%" PRIu32 " uid=", lectura.secuencia, lectura.msDesdeArranque);
    }
    for (uint8_t j = 0; j < lectura.longitud; ++j) Serial.printf("%02X", lectura.uid[j]);
    Serial.println();
  }
  fclose(archivo);
  return ok;
}
}

void RegistroRFID::iniciar() {
  bool montado = LittleFS.begin(false, MONTAJE, 8, PARTICION);
  if (!montado && particionVacia()) montado = LittleFS.begin(true, MONTAJE, 8, PARTICION);
  disponible = montado && cargarHistorial();
  ultimaAlArrancar = ultimaSecuencia();
  if (disponible) {
    Serial.printf("REGISTRO RFID listo total=%u ultimo=%" PRIu32 "\n",
                  static_cast<unsigned>(anterior.cantidad + actual.cantidad), ultimaSecuencia());
  } else {
    Serial.println("REGISTRO RFID error al abrir el historial");
  }
}

bool RegistroRFID::guardar(const uint8_t *uid, uint8_t longitud, uint8_t color) {
  if (!disponible || !longitudValida(longitud) || ultimaSecuencia() == UINT32_MAX) return false;
  if (actual.cantidad == LIMITE_ARCHIVO) {
    // La rotacion conserva el archivo actual hasta que LittleFS confirma el cambio de nombre.
    if ((unlink(ANTERIOR) != 0 && errno != ENOENT) || rename(ACTUAL, ANTERIOR) != 0) {
      disponible = cargarHistorial();
      return false;
    }
    anterior = actual;
    actual = {};
  }

  Lectura lectura{};
  lectura.secuencia = ultimaSecuencia() + 1;
  const time_t ahora = time(nullptr);
  const bool tieneFecha = ahora >= FECHA_MINIMA;
  lectura.msDesdeArranque = tieneFecha ? ahora : segundosArranque();
  lectura.reservado = (tieneFecha ? MARCA_FECHA : MARCA_ARRANQUE) | (color & MASCARA_COLOR);
  lectura.longitud = longitud;
  memcpy(lectura.uid, uid, longitud);
  lectura.crc = calcularCRC(lectura);
  if (!escribir(lectura)) {
    disponible = cargarHistorial();
    return false;
  }

  ++actual.cantidad;
  actual.ultima = lectura.secuencia;
  Serial.printf("REGISTRO RFID guardado seq=%" PRIu32 "\n", lectura.secuencia);
  return true;
}

void RegistroRFID::mostrar() {
  if (!disponible) {
    Serial.println("HISTORIAL RFID no disponible");
    return;
  }
  const size_t cantidad = anterior.cantidad + actual.cantidad;
  const size_t omitir = cantidad > LIMITE_CONSULTA ? cantidad - LIMITE_CONSULTA : 0;
  const size_t omitirActual = omitir > anterior.cantidad ? omitir - anterior.cantidad : 0;
  Serial.printf("HISTORIAL total=%u ultimo=%" PRIu32 "\n", static_cast<unsigned>(cantidad), ultimaSecuencia());
  if (!mostrarTramo(ANTERIOR, anterior, omitir) || !mostrarTramo(ACTUAL, actual, omitirActual)) {
    Serial.println("HISTORIAL RFID error de lectura");
    return;
  }
  Serial.println("HISTORIAL FIN");
}

size_t RegistroRFID::exportar(uint32_t despuesDe, uint32_t ahora, uint8_t *salida) {
  if (!disponible) return 0;
  if (ahora >= FECHA_MINIMA) {
    const timeval reloj = {static_cast<time_t>(ahora), 0};
    if (settimeofday(&reloj, nullptr) != 0) return 0;
  }
  ahora = time(nullptr);
  const uint32_t inicio = segundosArranque();
  size_t cantidad = 0;
  codificar32(salida, ultimaSecuencia());
  if (!exportarTramo(ANTERIOR, anterior, despuesDe, ahora, inicio, salida, cantidad) ||
      !exportarTramo(ACTUAL, actual, despuesDe, ahora, inicio, salida, cantidad)) return 0;
  salida[4] = cantidad;
  return 5 + cantidad * 9;
}
