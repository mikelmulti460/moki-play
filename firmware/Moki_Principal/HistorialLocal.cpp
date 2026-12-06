#include "HistorialLocal.h"
#include "RegistroRFID.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <cerrno>
#include <lwip/sockets.h>

namespace {
constexpr uint16_t PUERTO = 8765;
constexpr unsigned long LIMITE_MS = 2000;
WiFiServer servidor(PUERTO);
WiFiClient cliente;
bool activo = false;
uint8_t peticion[12]{};
size_t recibido = 0;
uint8_t respuesta[RegistroRFID::MAX_BYTES_PAGINA];
size_t longitudRespuesta = 0;
size_t enviado = 0;
unsigned long inicioCliente = 0;

uint32_t decodificar32(const uint8_t *origen) {
  uint32_t valor = 0;
  for (uint8_t i = 0; i < 4; ++i) valor |= uint32_t(origen[i]) << (8 * i);
  return valor;
}

void cerrarCliente() {
  cliente.stop();
  recibido = 0;
  longitudRespuesta = 0;
  enviado = 0;
}

bool esperarSocket(int resultado) {
  return resultado < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
}

bool prepararRespuesta() {
  const int lectura = recv(cliente.fd(), peticion + recibido, sizeof(peticion) - recibido, MSG_DONTWAIT);
  if (lectura <= 0) {
    if (!esperarSocket(lectura)) cerrarCliente();
    return false;
  }
  recibido += lectura;
  if (recibido < sizeof(peticion)) return false;
  if (memcmp(peticion, "MOKI", 4) == 0) {
    longitudRespuesta = RegistroRFID::exportar(decodificar32(peticion + 4), decodificar32(peticion + 8), respuesta);
  }
  if (longitudRespuesta == 0) {
    cerrarCliente();
    return false;
  }
  return true;
}

bool mismaRed(const IPAddress &origen) {
  const uint32_t mascara = WiFi.STA.subnetMask();
  const uint32_t local = WiFi.STA.localIP();
  return mascara != 0 && local != 0 && ((uint32_t(origen) ^ local) & mascara) == 0;
}

void arrancar() {
  const uint64_t mac = ESP.getEfuseMac();
  char nombre[16];
  char id[13];
  char servicio[] = "moki";
  char protocolo[] = "tcp";
  char clave[] = "id";
  snprintf(nombre, sizeof(nombre), "Moki-%06lX", static_cast<unsigned long>((mac >> 24) & 0xffffff));
  snprintf(id, sizeof(id), "%012llx", static_cast<unsigned long long>(mac));
  if (!MDNS.begin(nombre)) {
    Serial.println("MOKI LAN no se pudo anunciar");
    return;
  }
  MDNS.setInstanceName(nombre);
  if (!MDNS.addService(servicio, protocolo, PUERTO) || !MDNS.addServiceTxt(servicio, protocolo, clave, id)) {
    MDNS.end();
    Serial.println("MOKI LAN no se pudo publicar el servicio");
    return;
  }
  servidor.begin();
  activo = true;
  Serial.println("MOKI LAN historial disponible");
}
}

void HistorialLocal::revisar(bool enWifi) {
  if (!enWifi) {
    if (activo) {
      cerrarCliente();
      servidor.end();
      MDNS.end();
      activo = false;
    }
    return;
  }
  if (!activo) {
    static unsigned long ultimoIntento = 0;
    if (ultimoIntento == 0 || millis() - ultimoIntento >= 5000) {
      ultimoIntento = millis();
      arrancar();
    }
    return;
  }
  if (cliente.fd() < 0) {
    cliente = servidor.accept();
    if (cliente.fd() < 0) return;
    if (!mismaRed(cliente.remoteIP())) {
      cerrarCliente();
      return;
    }
    inicioCliente = millis();
  }
  if (millis() - inicioCliente > LIMITE_MS) {
    cerrarCliente();
    return;
  }
  if (recibido < sizeof(peticion) && !prepararRespuesta()) return;

  // Ceder el loop al lector RFID mientras el socket no pueda enviar más datos.
  const int escritura = send(cliente.fd(), respuesta + enviado, longitudRespuesta - enviado, MSG_DONTWAIT);
  if (escritura <= 0) {
    if (!esperarSocket(escritura)) cerrarCliente();
    return;
  }
  enviado += escritura;
  if (enviado == longitudRespuesta) cerrarCliente();
}
