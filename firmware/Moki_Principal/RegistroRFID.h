#pragma once

#include <stdint.h>
#include <stddef.h>

namespace RegistroRFID {
void iniciar();
bool guardar(const uint8_t *uid, uint8_t longitud, uint8_t color);
void mostrar();
constexpr size_t MAX_BYTES_PAGINA = 5 + 24 * 9;
size_t exportar(uint32_t despuesDe, uint32_t ahora, uint8_t *salida);
}
