export type EtiquetaMoki = { nombre: string; codigo: string };

export const CLAVE_ETIQUETA_MOKI = 'etiqueta-moki.v1';
const prefijo = 'moki://pair/v1/';

export function leerEtiquetaMoki(datos: string): EtiquetaMoki | null {
  const partes = /^moki:\/\/pair\/v1\/(Moki-[0-9A-F]{6})\/([0-9A-F]{16})$/.exec(datos);
  if (!partes || partes[0] !== datos) return null;
  return { nombre: partes[1], codigo: partes[2] };
}

export function codificarEtiquetaMoki({ nombre, codigo }: EtiquetaMoki): string {
  return `${prefijo}${nombre}/${codigo}`;
}
