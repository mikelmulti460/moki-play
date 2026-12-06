#pragma once

#include <stdint.h>

class MFRC522;

namespace TarjetaColor {
uint8_t leer(MFRC522 &lector);
}
