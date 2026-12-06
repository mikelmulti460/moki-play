#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <SPI.h>
#include <MFRC522.h>
#include "RegistroRFID.h"
#include "ConexionWifi.h"
#include "TarjetaColor.h"

// MOKI: aro LED + DFPlayer Mini + 3 botones + RFID RC522
// SIN adaptador microSD externo ni amplificador PAM8403.

// Aro NeoPixel
constexpr uint8_t PIN_LED = 16;
constexpr uint8_t NUM_LEDS = 24;
Adafruit_NeoPixel pixels(NUM_LEDS, PIN_LED, NEO_GRB + NEO_KHZ800);

// RFID RC522
constexpr uint8_t RFID_SS   = 5;  // SDA/SS del RC522
constexpr uint8_t RFID_RST  = 4;
constexpr uint8_t RFID_SCK  = 18;
constexpr uint8_t RFID_MISO = 19;
constexpr uint8_t RFID_MOSI = 25;
MFRC522 rfid(RFID_SS, RFID_RST);

// DFPlayer: ESP32 RX recibe desde TX del DFPlayer; ESP32 TX envia a RX.
constexpr uint8_t DF_RX = 22; // ESP32 GPIO22 <-- DFPlayer TX
constexpr uint8_t DF_TX = 23; // ESP32 GPIO23 --> 1k ohm --> DFPlayer RX
HardwareSerial dfSerial(2);

// Pulsadores activos en LOW (INPUT_PULLUP)
const uint8_t botones[3] = {26, 27, 32};
bool ultimoLeido[3] = {HIGH, HIGH, HIGH};
bool estadoEstable[3] = {HIGH, HIGH, HIGH};
unsigned long instanteCambio[3] = {0, 0, 0};
constexpr unsigned long REBOTE_MS = 40;
constexpr unsigned long PULSACION_WIFI_MS = 3000;
unsigned long inicioPulsacionWifi = 0;
bool pulsacionWifiProcesada = false;

// Estado de las luces
uint8_t baseR = 0, baseG = 0, baseB = 255;
bool destelloRFID = false;
unsigned long inicioDestello = 0;
constexpr unsigned long DESTELLO_MS = 500;

bool rfidListo = false;
MFRC522::Uid tarjetaEnCampo{};
unsigned long ultimaPresencia = 0;
unsigned long ultimoSondeo = 0;
unsigned long ultimoDiagnostico = 0;
unsigned long ultimaActividadRFID = 0;
constexpr unsigned long SONDEO_RFID_MS = 75;
constexpr unsigned long RETIRO_TARJETA_MS = 300;
constexpr unsigned long DIAGNOSTICO_MS = 2000;
constexpr unsigned long RECUPERACION_RFID_MS = 15000;
constexpr byte ANTENA_RFID_ACTIVA = 0x03;
constexpr byte TEMP_ERR_RFID = 0x40;
constexpr byte TEMP_SENS_CLEAR_RFID = 0x80;

void comandoDFPlayer(uint8_t comando, uint16_t parametro) {
  const uint8_t hi = (parametro >> 8) & 0xFF;
  const uint8_t lo = parametro & 0xFF;
  const uint16_t suma = uint16_t(0 - (0xFF + 0x06 + comando + hi + lo));
  const uint8_t trama[10] = {
    0x7E, 0xFF, 0x06, comando, 0x00, hi, lo,
    uint8_t((suma >> 8) & 0xFF), uint8_t(suma & 0xFF), 0xEF
  };
  dfSerial.write(trama, sizeof(trama));
  dfSerial.flush();
}

void ponerLEDs(uint8_t r, uint8_t g, uint8_t b) {
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    pixels.setPixelColor(i, pixels.Color(r, g, b));
  }
  pixels.show();
}

void colorBase(uint8_t r, uint8_t g, uint8_t b) {
  baseR = r;
  baseG = g;
  baseB = b;
  destelloRFID = false;
  ponerLEDs(r, g, b);
}

void accionBoton(uint8_t numero) {
  if (numero == 1) {
    Serial.println("BOTON 1: pista 0001 + verde");
    comandoDFPlayer(0x03, 1); // indice 1, no nombre literal
    colorBase(0, 255, 0);
  } else if (numero == 2) {
    Serial.println("BOTON 2: pista 0002 + rojo");
    comandoDFPlayer(0x03, 2);
    colorBase(255, 0, 0);
  } else if (numero == 3) {
    Serial.println("BOTON 3: detener audio + azul");
    comandoDFPlayer(0x16, 0);
    colorBase(0, 0, 255);
  }
}

void revisarBotones() {
  for (uint8_t i = 0; i < 3; i++) {
    const bool lectura = digitalRead(botones[i]);
    if (lectura != ultimoLeido[i]) instanteCambio[i] = millis();
    if (millis() - instanteCambio[i] > REBOTE_MS && lectura != estadoEstable[i]) {
      estadoEstable[i] = lectura;
      if (lectura == LOW) accionBoton(i + 1);
      if (i == 2) {
        inicioPulsacionWifi = millis();
        pulsacionWifiProcesada = false;
      }
    }
    ultimoLeido[i] = lectura;
  }
  if (estadoEstable[2] == LOW && !pulsacionWifiProcesada && millis() - inicioPulsacionWifi >= PULSACION_WIFI_MS) {
    pulsacionWifiProcesada = true;
    ConexionWifi::abrirEmparejamiento();
  }
}

bool comunicacionRFID() {
  const byte version = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  return version == 0x91 || version == 0x92 || version == 0x88;
}

bool antenaRFIDActiva() {
  return (rfid.PCD_ReadRegister(MFRC522::TxControlReg) & ANTENA_RFID_ACTIVA) == ANTENA_RFID_ACTIVA;
}

void verificarRFID(unsigned long ahora) {
  if (ahora - ultimoDiagnostico < DIAGNOSTICO_MS) return;
  ultimoDiagnostico = ahora;

  const bool comunica = comunicacionRFID();
  if (comunica && (rfid.PCD_ReadRegister(MFRC522::ErrorReg) & TEMP_ERR_RFID)) {
    rfid.PCD_SetRegisterBitMask(MFRC522::Status2Reg, TEMP_SENS_CLEAR_RFID);
    if (rfid.PCD_ReadRegister(MFRC522::ErrorReg) & TEMP_ERR_RFID) {
      if (rfidListo) Serial.println("RFID: lector pausado por temperatura");
      rfidListo = false;
      return;
    }
  }

  const bool configurado = comunica && antenaRFIDActiva() &&
      (rfid.PCD_ReadRegister(MFRC522::TModeReg) & 0x80);
  const bool sinRespuesta = ahora - ultimaActividadRFID >= RECUPERACION_RFID_MS;
  if (configurado && !sinRespuesta && rfidListo) return;

  // Reconfigura solo el lector. El ESP32 sigue conectado y conserva su reloj.
  const bool reportar = !configurado || !rfidListo;
  rfid.PCD_Init();
  ultimaActividadRFID = millis();
  rfidListo = comunicacionRFID() && antenaRFIDActiva();
  if (reportar) {
    Serial.println(rfidListo ? "RFID: lector recuperado" : "RFID: esperando comunicacion con el lector");
  }
}

void revisarRFID() {
  const unsigned long ahora = millis();
  if (!rfidListo || ahora - ultimoSondeo < SONDEO_RFID_MS) return;
  ultimoSondeo = ahora;

  // WUPA detecta también una tarjeta que sigue en el campo después de HALT.
  byte respuesta[2];
  byte longitud = sizeof(respuesta);
  const auto estado = rfid.PICC_WakeupA(respuesta, &longitud);
  if (estado == MFRC522::STATUS_TIMEOUT && ahora - ultimaPresencia >= RETIRO_TARJETA_MS) {
    tarjetaEnCampo.size = 0;
  }
  if (estado != MFRC522::STATUS_OK && estado != MFRC522::STATUS_COLLISION) return;
  if (!rfid.PICC_ReadCardSerial()) return;

  ultimaActividadRFID = ahora;
  ultimaPresencia = ahora;
  const bool mismaTarjeta = tarjetaEnCampo.size == rfid.uid.size &&
      memcmp(tarjetaEnCampo.uidByte, rfid.uid.uidByte, rfid.uid.size) == 0;
  if (mismaTarjeta) {
    rfid.PICC_HaltA();
    return;
  }

  tarjetaEnCampo = rfid.uid;
  const uint8_t color = TarjetaColor::leer(rfid);
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  if (color == 0) return;

  if (!RegistroRFID::guardar(tarjetaEnCampo.uidByte, tarjetaEnCampo.size, color)) {
    Serial.println("REGISTRO RFID error al guardar");
  }

  constexpr uint8_t COLORES_RFID[][3] = {
      {255, 0, 0}, {255, 180, 0}, {35, 170, 255}, {0, 255, 0}, {155, 45, 255}};
  const uint8_t *luz = COLORES_RFID[color - 1];
  ponerLEDs(luz[0], luz[1], luz[2]);
  destelloRFID = true;
  inicioDestello = millis();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("=== MOKI PRINCIPAL ===");
  RegistroRFID::iniciar();

  pixels.begin();
  pixels.setBrightness(25); // brillo reducido para prueba por USB
  pixels.clear();
  pixels.show();
  colorBase(0, 0, 255);

  for (uint8_t i = 0; i < 3; i++) {
    pinMode(botones[i], INPUT_PULLUP);
    estadoEstable[i] = digitalRead(botones[i]);
    ultimoLeido[i] = estadoEstable[i];
  }

  SPI.begin(RFID_SCK, RFID_MISO, RFID_MOSI, RFID_SS);
  rfid.PCD_Init();
  rfidListo = comunicacionRFID() && antenaRFIDActiva();
  Serial.println(rfidListo ? "RFID: lector listo" : "RFID: esperando comunicacion con el lector");

  dfSerial.begin(9600, SERIAL_8N1, DF_RX, DF_TX);
  delay(2500);
  comandoDFPlayer(0x09, 0x0002); // microSD del DFPlayer
  delay(1500);
  comandoDFPlayer(0x06, 22);     // volumen de 0 a 30
  delay(300);

  Serial.println("MOKI LISTO: GPIO26 audio 1/verde, GPIO27 audio 2/rojo, GPIO32 detener/azul");
  ConexionWifi::iniciar();
  ultimoDiagnostico = millis();
  ultimaActividadRFID = ultimoDiagnostico;
}

void loop() {
  revisarBotones();
  verificarRFID(millis());
  revisarRFID();
  if (Serial.available()) {
    const int comando = Serial.read();
    if (comando == 'h') RegistroRFID::mostrar();
    if (comando == 'b') ConexionWifi::abrirEmparejamiento();
    if (comando == 'p') ConexionWifi::mostrarCodigo();
#ifdef MOKI_PRUEBA_RFID
    if (comando == 'a') rfid.PCD_AntennaOff();
#endif
  }
  ConexionWifi::revisar();

  if (destelloRFID && millis() - inicioDestello >= DESTELLO_MS) {
    destelloRFID = false;
    ponerLEDs(baseR, baseG, baseB);
  }
  static bool indicadorWifi = false;
  const bool mostrarWifi = ConexionWifi::emparejando() && (millis() / 400) % 2;
  if (!destelloRFID && mostrarWifi != indicadorWifi) {
    indicadorWifi = mostrarWifi;
    if (mostrarWifi) ponerLEDs(150, 85, 255);
    else ponerLEDs(baseR, baseG, baseB);
  }
}
