import { useEffect, useMemo, useState } from 'react';
import { ActivityIndicator, Pressable, ScrollView, StyleSheet, Text, View } from 'react-native';

import { abrirHistorial, idsTarjetas, tarjetas } from './historial';

const crema = '#FFFBEE';
const morado = '#433671';
const lavanda = '#EFEBF8';
const borde = '#DCD3EB';
const etiquetas = ['Lun', 'Mar', 'Mié', 'Jue', 'Vie', 'Sáb', 'Dom'];
const formatoMes = new Intl.DateTimeFormat('es-PE', { month: 'long', year: 'numeric' });
const formatoDia = new Intl.DateTimeFormat('es-PE', { weekday: 'long', day: 'numeric', month: 'long' });
const formatoHora = new Intl.DateTimeFormat('es-PE', { hour: 'numeric', minute: '2-digit' });
const soloTarjetasReconocidas = `color IN (${idsTarjetas.join(', ')})`;

type Marca = { dia: string; color: number; cantidad: number };
type Lectura = { dispositivo: string; secuencia: number; fecha: number; color: number };

const segundos = (fecha: Date) => Math.floor(fecha.getTime() / 1000);
const claveDia = (fecha: Date) =>
  `${fecha.getFullYear()}-${String(fecha.getMonth() + 1).padStart(2, '0')}-${String(fecha.getDate()).padStart(2, '0')}`;

export default function Calendario({ onConfigurarWifi, onSincronizar, aviso, sincronizando, revision }: {
  onConfigurarWifi: () => void; onSincronizar: () => void; aviso: string; sincronizando: boolean; revision: number;
}) {
  const [dia, setDia] = useState(() => new Date());
  const [filtro, setFiltro] = useState<number | null>(null);
  const [marcas, setMarcas] = useState<Marca[]>([]);
  const [lecturas, setLecturas] = useState<Lectura[]>([]);
  const [sinFecha, setSinFecha] = useState(0);
  const [cargando, setCargando] = useState(true);
  const [error, setError] = useState(false);

  const anio = dia.getFullYear();
  const mes = dia.getMonth();
  const numero = dia.getDate();
  const inicio = useMemo(() => new Date(anio, mes, 1), [anio, mes]);
  const celdas = useMemo(() => {
    const margen = (inicio.getDay() + 6) % 7;
    const dias = new Date(anio, mes + 1, 0).getDate();
    return Array.from({ length: Math.ceil((margen + dias) / 7) * 7 }, (_, i) =>
      i >= margen && i < margen + dias ? i - margen + 1 : 0);
  }, [anio, inicio, mes]);

  useEffect(() => {
    let vigente = true;
    void (async () => {
      try {
        setCargando(true);
        setError(false);
        const db = await abrirHistorial();
        const desde = segundos(new Date(anio, mes, numero));
        const hasta = segundos(new Date(anio, mes, numero + 1));
        const [resumen, eventos, antiguos] = await Promise.all([
          db.getAllAsync<Marca>(
            `SELECT strftime('%Y-%m-%d', fecha, 'unixepoch', 'localtime') AS dia,
              color, COUNT(*) AS cantidad FROM lecturas
              WHERE fecha >= ? AND fecha < ? AND ${soloTarjetasReconocidas} GROUP BY dia, color`,
            segundos(inicio), segundos(new Date(anio, mes + 1, 1)),
          ),
          db.getAllAsync<Lectura>(
            `SELECT dispositivo, secuencia, fecha, color FROM lecturas
              WHERE fecha >= ? AND fecha < ? AND ${soloTarjetasReconocidas} ORDER BY fecha DESC, secuencia DESC`,
            desde, hasta,
          ),
          db.getFirstAsync<{ cantidad: number }>(
            `SELECT COUNT(*) AS cantidad FROM lecturas WHERE fecha = 0 AND ${soloTarjetasReconocidas}`,
          ),
        ]);
        if (vigente) {
          setMarcas(resumen);
          setLecturas(eventos);
          setSinFecha(antiguos?.cantidad ?? 0);
        }
      } catch {
        if (vigente) setError(true);
      } finally {
        if (vigente) setCargando(false);
      }
    })();
    return () => { vigente = false; };
  }, [anio, inicio, mes, numero, revision]);

  const marcasPorDia = new Map<string, Marca[]>();
  for (const marca of marcas) {
    if (filtro !== null && marca.color !== filtro) continue;
    const lista = marcasPorDia.get(marca.dia) ?? [];
    lista.push(marca);
    marcasPorDia.set(marca.dia, lista);
  }
  const visibles = filtro === null ? lecturas : lecturas.filter((lectura) => lectura.color === filtro);

  return (
    <ScrollView contentContainerStyle={estilos.contenido}>
      <View style={estilos.layout}>
        <View style={estilos.cabecera}>
          <Text accessibilityRole="header" style={estilos.titulo}>Calendario de Moki</Text>
          <Pressable accessibilityRole="button" onPress={() => setDia(new Date())} style={estilos.pildora}>
            <Text style={estilos.botonTexto}>Hoy</Text>
          </Pressable>
        </View>
        <Pressable accessibilityRole="button" onPress={onSincronizar}
          accessibilityState={{ disabled: sincronizando }} disabled={sincronizando} style={estilos.sincronizar}>
          <Text style={estilos.sincronizarTexto}>{sincronizando ? 'Descargando lecturas…' : 'Descargar lecturas'}</Text>
        </Pressable>
        {!!aviso && <Text accessibilityLiveRegion="polite" style={estilos.texto}>{aviso}</Text>}

        <View style={estilos.panel}>
          <View style={estilos.cabecera}>
            <Pressable accessibilityRole="button" accessibilityLabel="Mes anterior"
              onPress={() => setDia(new Date(anio, mes - 1, 1))} style={estilos.flecha}>
              <Text style={estilos.flechaTexto}>‹</Text>
            </Pressable>
            <Text style={estilos.mes}>{formatoMes.format(inicio)}</Text>
            <Pressable accessibilityRole="button" accessibilityLabel="Mes siguiente"
              onPress={() => setDia(new Date(anio, mes + 1, 1))} style={estilos.flecha}>
              <Text style={estilos.flechaTexto}>›</Text>
            </Pressable>
          </View>
          <View style={estilos.grilla}>
            {etiquetas.map((etiqueta) => (
              <View key={etiqueta} style={estilos.diaSemana}><Text style={estilos.etiqueta}>{etiqueta}</Text></View>
            ))}
            {celdas.map((valor, i) => {
              if (!valor) return <View key={`vacio-${i}`} style={estilos.celda} />;
              const fecha = new Date(anio, mes, valor);
              const eventos = marcasPorDia.get(claveDia(fecha)) ?? [];
              const seleccionada = numero === valor;
              const cantidad = eventos.reduce((total, marca) => total + marca.cantidad, 0);
              return (
                <Pressable key={valor} accessibilityRole="button" accessibilityState={{ selected: seleccionada }}
                  accessibilityLabel={`${formatoDia.format(fecha)}, ${cantidad} lecturas`}
                  onPress={() => setDia(fecha)} style={[estilos.celda, seleccionada && estilos.seleccion]}>
                  <Text style={[estilos.numero, seleccionada && estilos.numeroSeleccionado]}>{valor}</Text>
                  <View style={estilos.puntos}>
                    {eventos.slice(0, 5).map(({ color }) => <View key={color} style={[estilos.punto,
                      { backgroundColor: tarjetas.find((tarjeta) => tarjeta.id === color)?.punto ?? '#9C909D' }]} />)}
                  </View>
                </Pressable>
              );
            })}
          </View>
          <View style={estilos.filtros}>
            {tarjetas.map((tarjeta) => (
              <Pressable key={tarjeta.id} accessibilityRole="button"
                accessibilityState={{ selected: filtro === tarjeta.id }}
                accessibilityLabel={`Filtrar tarjeta ${tarjeta.color.toLowerCase()}`}
                onPress={() => setFiltro(filtro === tarjeta.id ? null : tarjeta.id)}
                style={[estilos.filtro, filtro === tarjeta.id && estilos.filtroActivo]}>
                <View style={[estilos.punto, { backgroundColor: tarjeta.punto }]} />
                <Text style={estilos.etiqueta}>{tarjeta.color}</Text>
              </Pressable>
            ))}
          </View>
        </View>

        <View style={estilos.panel}>
          <Text accessibilityRole="header" style={estilos.subtitulo}>{formatoDia.format(dia)}</Text>
          {cargando ? <ActivityIndicator color={morado} /> : error
            ? <Text style={estilos.texto}>No se pudo abrir el historial de este día.</Text>
            : visibles.length === 0
              ? <Text style={estilos.texto}>No hay lecturas para este día.</Text>
              : visibles.map((lectura) => {
                const tarjeta = tarjetas.find((item) => item.id === lectura.color);
                if (!tarjeta) return null;
                return (
                  <View key={`${lectura.dispositivo}-${lectura.secuencia}`} style={estilos.lectura}>
                    <View style={[estilos.punto, { backgroundColor: tarjeta.punto }]} />
                    <Text style={estilos.tarjeta}>{`${tarjeta.color} · ${tarjeta.nombre}`}</Text>
                    <Text style={estilos.texto}>{formatoHora.format(new Date(lectura.fecha * 1000))}</Text>
                  </View>
                );
              })}
        </View>
        {sinFecha > 0 && <Text style={estilos.texto}>
          {sinFecha === 1 ? '1 lectura sin fecha' : `${sinFecha} lecturas sin fecha`}
        </Text>}
        <Pressable accessibilityRole="button" onPress={onConfigurarWifi} disabled={sincronizando} style={estilos.ajustes}>
          <Text style={estilos.botonTexto}>Cambiar Wi‑Fi de Moki</Text>
        </Pressable>
      </View>
    </ScrollView>
  );
}

const estilos = StyleSheet.create({
  contenido: { padding: 20, alignItems: 'center' },
  layout: { width: '100%', maxWidth: 460, gap: 14 },
  cabecera: { flexDirection: 'row', justifyContent: 'space-between', alignItems: 'center' },
  pildora: { backgroundColor: lavanda, borderRadius: 16, minHeight: 44, justifyContent: 'center', paddingHorizontal: 15 },
  botonTexto: { color: morado, fontFamily: 'Nunito_800ExtraBold', fontSize: 15 },
  titulo: { color: morado, fontFamily: 'Nunito_800ExtraBold', fontSize: 30, flex: 1, marginRight: 10 },
  sincronizar: { backgroundColor: morado, padding: 14, borderRadius: 16, alignItems: 'center' },
  sincronizarTexto: { color: '#FFFFFF', fontFamily: 'Nunito_800ExtraBold', fontSize: 16 },
  ajustes: { minHeight: 48, justifyContent: 'center', alignItems: 'center' },
  panel: { backgroundColor: '#FFFFFF', borderColor: borde, borderWidth: 1, borderRadius: 24, padding: 15, gap: 12 },
  flecha: { width: 44, height: 44, borderRadius: 22, alignItems: 'center', justifyContent: 'center', backgroundColor: lavanda },
  flechaTexto: { color: morado, fontSize: 23, lineHeight: 26 },
  mes: { color: morado, fontSize: 16, fontFamily: 'Nunito_800ExtraBold', textTransform: 'capitalize' },
  grilla: { flexDirection: 'row', flexWrap: 'wrap' },
  diaSemana: { width: '14.2857%', alignItems: 'center', paddingBottom: 6 },
  etiqueta: { color: morado, fontFamily: 'Nunito_800ExtraBold', fontSize: 12 },
  celda: { width: '14.2857%', minHeight: 42, borderRadius: 10, alignItems: 'center', justifyContent: 'center', gap: 3 },
  seleccion: { backgroundColor: morado },
  numero: { color: morado, fontFamily: 'Nunito_800ExtraBold', fontSize: 15 },
  numeroSeleccionado: { color: '#FFFFFF' },
  puntos: { minHeight: 5, flexDirection: 'row', gap: 2 },
  punto: { width: 5, height: 5, borderRadius: 3 },
  filtros: { flexDirection: 'row', flexWrap: 'wrap', gap: 6 },
  filtro: { backgroundColor: crema, borderRadius: 12, borderWidth: 1, borderColor: borde, flexDirection: 'row',
    alignItems: 'center', minHeight: 35, paddingHorizontal: 8, gap: 5 },
  filtroActivo: { backgroundColor: lavanda, borderColor: morado },
  subtitulo: { color: morado, fontSize: 18, fontFamily: 'Nunito_800ExtraBold', textTransform: 'capitalize' },
  lectura: { flexDirection: 'row', gap: 8, alignItems: 'center' },
  tarjeta: { color: morado, flex: 1, fontFamily: 'Nunito_800ExtraBold', fontSize: 15 },
  texto: { color: '#63547A', fontFamily: 'PlusJakartaSans_500Medium', fontSize: 13 },
});
