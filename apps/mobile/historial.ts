import { openDatabaseAsync, type SQLiteDatabase } from 'expo-sqlite';

import { MokiLocal } from './modules/moki-bluetooth';

export const tarjetas = [
  { id: 1, color: 'Rojo', nombre: 'Molesto', punto: '#CD5757' },
  { id: 2, color: 'Amarillo', nombre: 'Feliz', punto: '#D4A529' },
  { id: 3, color: 'Celeste', nombre: 'Triste', punto: '#5796CA' },
  { id: 4, color: 'Verde', nombre: 'Calmado', punto: '#538D73' },
  { id: 5, color: 'Morado', nombre: 'Miedo', punto: '#8264B4' },
] as const;

export const idsTarjetas = tarjetas.map(({ id }): number => id);

let database: Promise<SQLiteDatabase> | undefined;

export function abrirHistorial() {
  database ??= (async () => {
    const db = await openDatabaseAsync('moki.db');
    await db.execAsync(`
      PRAGMA journal_mode = WAL;
      CREATE TABLE IF NOT EXISTS lecturas (
        dispositivo TEXT NOT NULL,
        secuencia INTEGER NOT NULL,
        fecha INTEGER NOT NULL,
        color INTEGER NOT NULL,
        PRIMARY KEY (dispositivo, secuencia)
      );
      CREATE INDEX IF NOT EXISTS lecturas_fecha ON lecturas (fecha);
      CREATE TABLE IF NOT EXISTS configuracion (clave TEXT PRIMARY KEY);
    `);
    return db;
  })().catch((error: unknown) => {
    database = undefined;
    throw error;
  });
  return database;
}

export async function mokiConfigurado() {
  const db = await abrirHistorial();
  return (await db.getFirstAsync("SELECT clave FROM configuracion WHERE clave = 'moki-vinculado'")) !== null;
}

export async function guardarVinculacion() {
  const db = await abrirHistorial();
  await db.runAsync("INSERT OR IGNORE INTO configuracion (clave) VALUES ('moki-vinculado')");
}

export async function sincronizarHistorial(dispositivo: string) {
  const db = await abrirHistorial();
  const row = await db.getFirstAsync<{ ultimo: number }>(
    'SELECT COALESCE(MAX(secuencia), 0) AS ultimo FROM lecturas WHERE dispositivo = ?',
    dispositivo,
  );

  let cursor = row?.ultimo ?? 0;
  let objetivo: number | undefined;
  let recibidas = 0;
  do {
    const pagina = await MokiLocal.readHistory(
      dispositivo, cursor, objetivo === undefined ? Math.floor(Date.now() / 1000) : 0,
    );
    const limite = objetivo ?? pagina.latest;
    objetivo = limite;
    // El historial puede incorporar nuevas lecturas mientras se descarga.
    const lote = pagina.readings.filter((lectura) => lectura.sequence <= limite);
    if (pagina.latest < limite || (cursor < limite && lote.length === 0)) {
      throw new Error('El historial de Moki cambió durante la sincronización. Vuelve a intentarlo.');
    }
    if (!lote.length) break;

    await db.withExclusiveTransactionAsync(async (txn) => {
      for (const lectura of lote) {
        await txn.runAsync(
          'INSERT OR IGNORE INTO lecturas (dispositivo, secuencia, fecha, color) VALUES (?, ?, ?, ?)',
          dispositivo, lectura.sequence, lectura.timestamp, lectura.color,
        );
      }
    });
    cursor = lote[lote.length - 1].sequence;
    // Conserva el cursor de las placas con registros antiguos sin código reconocido.
    recibidas += lote.filter(({ color }) => idsTarjetas.includes(color)).length;
  } while (cursor < objetivo);

  return recibidas;
}
