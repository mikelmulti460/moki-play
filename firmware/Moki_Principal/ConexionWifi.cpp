#include "ConexionWifi.h"
#include "HistorialLocal.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include <esp_random.h>
#include <esp_srp.h>
#include <esp_wifi.h>
#include <network_provisioning/manager.h>
#include <network_provisioning/scheme_ble.h>

// El core Arduino libera la memoria BT al arrancar si ningun modulo la reserva.
#if __has_include(<esp32-hal-alloc-ble-mem.h>)
#include <esp32-hal-alloc-ble-mem.h>
#elif __has_include(<esp32-hal-bt-mem.h>)
#include <esp32-hal-bt-mem.h>
#endif

namespace {
constexpr char USUARIO[] = "moki";
constexpr unsigned long VENTANA_MS = 180000;
constexpr unsigned long REINTENTO_INICIAL_MS = 10000;
constexpr unsigned long REINTENTO_MAXIMO_MS = 60000;
// UUID 9f7e2ad1-8d92-4cec-9b28-ce64228085c6, en orden BLE.
uint8_t servicio[] = {0xc6, 0x85, 0x80, 0x22, 0x64, 0xce, 0x28, 0x9b,
                      0xec, 0x4c, 0x92, 0x8d, 0xd1, 0x2a, 0x7e, 0x9f};
char nombre[16]{};
char codigo[17]{};
char *sal = nullptr;
char *verificador = nullptr;
network_prov_security2_params_t seguridad{};
wifi_config_t redAnterior{};
std::atomic<bool> fin{false};
std::atomic<bool> conectado{false};
bool activo = false;
bool cerrando = false;
bool volverAAbrir = false;
bool wifiDisponible = false;
bool teniaIP = false;
bool redGuardada = false;
bool reintentarAhora = true;
unsigned long ultimoIntento = 0;
unsigned long intervaloReintento = REINTENTO_INICIAL_MS;
unsigned long inicioVentana = 0;

void evento(void *, network_prov_cb_event_t evento, void *) {
  if (evento == NETWORK_PROV_WIFI_CRED_SUCCESS) conectado = true;
  if (evento == NETWORK_PROV_END) fin = true;
}

void liberarSesion() {
  free(sal);
  free(verificador);
  sal = nullptr;
  verificador = nullptr;
  seguridad = {};
  memset(codigo, 0, sizeof(codigo));
}

bool crearSesion() {
  Preferences preferencias;
  if (!preferencias.begin("moki-setup")) return false;
  if (preferencias.isKey("codigo")) {
    if (preferencias.getString("codigo", codigo, sizeof(codigo)) != sizeof(codigo)) return false;
  } else {
    uint8_t datos[8];
    esp_fill_random(datos, sizeof(datos));
    for (size_t i = 0; i < sizeof(datos); ++i) {
      snprintf(codigo + i * 2, 3, "%02X", datos[i]);
    }
    if (preferencias.putString("codigo", codigo) != sizeof(codigo) - 1) return false;
  }
  preferencias.end();
  constexpr int longitudSal = 16;
  int longitudVerificador = 0;
  const esp_err_t error = esp_srp_gen_salt_verifier(
      USUARIO, sizeof(USUARIO) - 1, codigo, strlen(codigo),
      &sal, longitudSal, &verificador, &longitudVerificador);
  if (error != ESP_OK) {
    Serial.printf("MOKI WIFI no se pudo crear SRP (%s)\n", esp_err_to_name(error));
    return false;
  }
  seguridad = {sal, longitudSal, verificador, static_cast<uint16_t>(longitudVerificador)};
  return true;
}

void restaurarConexion() {
  redGuardada = conectado || redAnterior.sta.ssid[0];
  if (!conectado) {
    esp_wifi_disconnect();
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);
    if (esp_wifi_set_config(WIFI_IF_STA, &redAnterior) != ESP_OK) {
      Serial.println("MOKI WIFI no se pudo restaurar la configuracion anterior");
    }
  }
  intervaloReintento = REINTENTO_INICIAL_MS;
  reintentarAhora = true;
  memset(&redAnterior, 0, sizeof(redAnterior));
}

void reintentarConexion() {
  if (!redGuardada || activo) return;
  const unsigned long ahora = millis();
  if (!reintentarAhora && ahora - ultimoIntento < intervaloReintento) return;
  if (!reintentarAhora) intervaloReintento = std::min(intervaloReintento * 2, REINTENTO_MAXIMO_MS);
  reintentarAhora = false;
  ultimoIntento = ahora;
  esp_wifi_connect();
}
}

void ConexionWifi::iniciar() {
  wifiDisponible = WiFi.STA.begin(false);
  if (!wifiDisponible) {
    Serial.println("MOKI WIFI no disponible");
    return;
  }
  wifi_config_t configuracion{};
  WiFi.setAutoReconnect(false);
  redGuardada = esp_wifi_get_config(WIFI_IF_STA, &configuracion) == ESP_OK && configuracion.sta.ssid[0];
}

void ConexionWifi::abrirEmparejamiento() {
  if (!wifiDisponible) return;
  if (activo) {
    volverAAbrir = true;
    if (!cerrando) network_prov_mgr_stop_provisioning();
    cerrando = true;
    return;
  }

  if (esp_wifi_get_config(WIFI_IF_STA, &redAnterior) != ESP_OK) {
    Serial.println("MOKI WIFI no se pudo leer el estado de la red");
    return;
  }
  conectado = false;
  fin = false;
  WiFi.setAutoReconnect(false);
  // El gestor vuelve a arrancar el driver con su propia configuracion.
  const esp_err_t paro = esp_wifi_stop();
  if (paro != ESP_OK && paro != ESP_ERR_WIFI_NOT_STARTED) {
    restaurarConexion();
    Serial.printf("MOKI WIFI no se pudo detener Wi-Fi (%s)\n", esp_err_to_name(paro));
    return;
  }
  const uint64_t mac = ESP.getEfuseMac();
  snprintf(nombre, sizeof(nombre), "Moki-%06lX", static_cast<unsigned long>((mac >> 24) & 0xffffff));
  const network_prov_mgr_config_t config = {
      network_prov_scheme_ble, NETWORK_PROV_EVENT_HANDLER_NONE, {evento, nullptr}};
  const char *etapa = "gestor";
  esp_err_t error = crearSesion() ? network_prov_mgr_init(config) : ESP_FAIL;
  if (error == ESP_OK) {
    etapa = "servicio";
    error = network_prov_scheme_ble_set_service_uuid(servicio);
    if (error == ESP_OK) {
      etapa = "radio";
      error = network_prov_mgr_start_provisioning(NETWORK_PROV_SECURITY_2, &seguridad, nombre, nullptr);
    }
    if (error == ESP_OK) {
      activo = true;
      inicioVentana = millis();
      Serial.println("MOKI WIFI emparejamiento activo; p muestra el codigo local");
      return;
    }
    network_prov_mgr_deinit();
  }
  liberarSesion();
  esp_wifi_start();
  restaurarConexion();
  Serial.printf("MOKI WIFI no se pudo iniciar Bluetooth en %s (%s)\n", etapa, esp_err_to_name(error));
}

void ConexionWifi::revisar() {
  if (wifiDisponible) {
    const bool tieneIP = WiFi.STA.hasIP();
    if (tieneIP && !teniaIP) {
      Serial.println("MOKI WIFI obtuvo IP");
      intervaloReintento = REINTENTO_INICIAL_MS;
      reintentarAhora = true;
    }
    teniaIP = tieneIP;
    if (!tieneIP) reintentarConexion();
    HistorialLocal::revisar(tieneIP && !emparejando());
  }
  if (!activo) return;
  if (fin) {
    network_prov_mgr_deinit();
    liberarSesion();
    restaurarConexion();
    activo = false;
    cerrando = false;
    Serial.println(conectado ? "MOKI WIFI conectado" : "MOKI WIFI emparejamiento cerrado");
    if (volverAAbrir) {
      volverAAbrir = false;
      abrirEmparejamiento();
    }
  } else if (!cerrando && millis() - inicioVentana >= VENTANA_MS) {
    cerrando = true;
    network_prov_mgr_stop_provisioning();
  }
}

bool ConexionWifi::emparejando() {
  return activo && !cerrando && !conectado;
}

void ConexionWifi::mostrarCodigo() {
  if (emparejando()) {
    Serial.printf("%s codigo de vinculacion %s\n", nombre, codigo);
  } else {
    Serial.println("MOKI WIFI activa el emparejamiento para ver el codigo");
  }
}
