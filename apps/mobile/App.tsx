import {
  Nunito_700Bold,
  Nunito_800ExtraBold,
} from '@expo-google-fonts/nunito';
import { PlusJakartaSans_500Medium, PlusJakartaSans_700Bold } from '@expo-google-fonts/plus-jakarta-sans';
import { CameraView, useCameraPermissions, type BarcodeScanningResult } from 'expo-camera';
import { useFonts } from 'expo-font';
import { getItemAsync, setItemAsync } from 'expo-secure-store';
import { StatusBar } from 'expo-status-bar';
import { useCallback, useEffect, useRef, useState, type ComponentRef, type ReactNode } from 'react';
import {
  ActivityIndicator, AppState, Image, Linking, PermissionsAndroid, Platform, Pressable,
  ScrollView, StyleSheet, Text, TextInput, View,
  type TextInputProps,
} from 'react-native';
import { SafeAreaProvider, SafeAreaView } from 'react-native-safe-area-context';

import Bluetooth, { MokiLocal, type MokiDevice, type WifiNetwork } from './modules/moki-bluetooth';
import Calendario from './Calendario';
import { CLAVE_ETIQUETA_MOKI, codificarEtiquetaMoki, leerEtiquetaMoki, type EtiquetaMoki } from './etiquetaMoki';
import { guardarVinculacion, mokiConfigurado, sincronizarHistorial } from './historial';

const colors = {
  cream: '#FFFBEE',
  plum: '#433671',
  muted: '#63547A',
  lavender: '#B0A5D7',
  soft: '#EFEBF8',
  line: '#DCD3EB',
  white: '#FFFFFF',
  green: '#326651',
  red: '#933943',
};

type Stage = 'find' | 'qr' | 'pair' | 'manual' | 'code' | 'wifi';

async function requestBluetooth() {
  const { PERMISSIONS, RESULTS } = PermissionsAndroid;
  const permissions = Number(Platform.Version) >= 31
    ? [PERMISSIONS.BLUETOOTH_SCAN, PERMISSIONS.BLUETOOTH_CONNECT]
    : [PERMISSIONS.ACCESS_FINE_LOCATION];
  const result = await PermissionsAndroid.requestMultiple(permissions);
  if (permissions.every((permission) => result[permission] === RESULTS.GRANTED)) return 'granted';
  return permissions.some((permission) => result[permission] === RESULTS.NEVER_ASK_AGAIN)
    ? 'settings'
    : 'denied';
}

function Button({ title, onPress, secondary = false, disabled = false }: {
  title: string; onPress: () => void; secondary?: boolean; disabled?: boolean;
}) {
  return (
    <Pressable accessibilityRole="button" disabled={disabled} onPress={onPress}
      style={({ pressed }) => [
        styles.button, secondary && styles.secondaryButton,
        disabled && styles.disabled, pressed && styles.pressed,
      ]}>
      <Text style={[styles.buttonText, secondary && styles.secondaryText]}>{title}</Text>
    </Pressable>
  );
}

function Field({ label, children }: { label: string; children: ReactNode }) {
  return <View style={styles.field}><Text style={styles.label}>{label}</Text>{children}</View>;
}

function SecretInput({ label, ...props }: Omit<TextInputProps, 'autoFocus' | 'secureTextEntry' | 'style'> & { label: string }) {
  const editor = useRef<ComponentRef<typeof TextInput>>(null);
  const [{ visible, focus }, setVisibility] = useState({ visible: false, focus: false });

  function toggleVisibility() {
    const nextFocus = editor.current?.isFocused() ?? false;
    setVisibility((previous) => ({ visible: !previous.visible, focus: nextFocus }));
  }

  return (
    <View style={[styles.inputFrame, styles.secretRow]}>
      {/* Un campo nativo nuevo vuelve a aplicar el enmascarado correctamente en Android. */}
      <TextInput key={visible ? 'visible' : 'hidden'} {...props} ref={editor}
        accessibilityLabel={label} secureTextEntry={!visible} autoFocus={focus}
        style={[styles.inputText, styles.secretText]} />
      <Pressable
        accessibilityRole="button"
        accessibilityLabel={`${visible ? 'Ocultar' : 'Mostrar'} ${label}`}
        onPress={toggleVisibility}
        style={({ pressed }) => [styles.secretToggle, pressed && styles.pressed]}
      >
        <Image
          accessible={false}
          source={visible ? require('./assets/eye-off.png') : require('./assets/eye.png')}
          style={styles.secretIcon}
        />
      </Pressable>
    </View>
  );
}

function Setup() {
  const [stage, setStage] = useState<Stage>('find');
  const [cameraPermission, requestCameraPermission] = useCameraPermissions();
  const [savedPairing, setSavedPairing] = useState<EtiquetaMoki | null>(null);
  const [pairing, setPairing] = useState<EtiquetaMoki | null>(null);
  const readingQr = useRef(false);
  const [devices, setDevices] = useState<MokiDevice[] | null>(null);
  const [device, setDevice] = useState<MokiDevice | null>(null);
  const [nets, setNets] = useState<WifiNetwork[]>([]);
  const [network, setNetwork] = useState<WifiNetwork | null>(null);
  const [manual, setManual] = useState(false);
  const [ssid, setSsid] = useState('');
  const [password, setPassword] = useState('');
  const [code, setCode] = useState('');
  const [busy, setBusy] = useState('');
  const [error, setError] = useState('');
  const [needsSettings, setNeedsSettings] = useState(false);
  const [calendarOpen, setCalendarOpen] = useState(false);
  const [starting, setStarting] = useState(true);
  const [linked, setLinked] = useState(false);
  const [historyRevision, setHistoryRevision] = useState(0);
  const [historyNotice, setHistoryNotice] = useState('');
  const running = useRef(false);

  useEffect(() => () => { void Bluetooth.disconnect().catch(() => undefined); }, []);

  const run = useCallback(async (label: string, action: () => Promise<void>) => {
    if (running.current) return;
    running.current = true;
    setBusy(label);
    setError('');
    setNeedsSettings(false);
    try {
      await action();
    } catch (failure) {
      setError(failure instanceof Error ? failure.message : 'Ocurrió un problema. Vuelve a intentarlo.');
    } finally {
      running.current = false;
      setBusy('');
    }
  }, []);

  useEffect(() => {
    let current = true;
    void (async () => {
      try {
        const [configured, stored] = await Promise.all([
          mokiConfigurado(), getItemAsync(CLAVE_ETIQUETA_MOKI).catch(() => null),
        ]);
        if (!current) return;
        if (stored) setSavedPairing(leerEtiquetaMoki(stored));
        setLinked(configured);
        setCalendarOpen(configured);
      } catch {
        if (current) setError('No se pudo leer la configuración guardada.');
      } finally {
        if (current) setStarting(false);
      }
    })();
    return () => { current = false; };
  }, []);

  function openQr() {
    void run('Abriendo la cámara…', async () => {
      const permission = cameraPermission?.granted ? cameraPermission : await requestCameraPermission();
      if (!permission.granted) {
        setNeedsSettings(!permission.canAskAgain);
        throw new Error('Concede el permiso de cámara para escanear la etiqueta de Moki.');
      }
      readingQr.current = true;
      setStage('qr');
    });
  }

  function selectPairing(label: EtiquetaMoki) {
    readingQr.current = false;
    setError('');
    setNeedsSettings(false);
    setPairing(label);
    setDevice(null);
    setStage('pair');
  }

  function readQr({ data }: BarcodeScanningResult) {
    if (!readingQr.current) return;
    const label = leerEtiquetaMoki(data);
    if (label) selectPairing(label);
    else setError('Ese QR no corresponde a una etiqueta de Moki. Escanea el que está en el equipo.');
  }

  async function scanForMokis() {
    const permission = await requestBluetooth();
    if (permission !== 'granted') {
      setNeedsSettings(permission === 'settings');
      throw new Error('Concede el permiso para buscar dispositivos cercanos.');
    }
    return Bluetooth.scan();
  }

  async function connectToMoki(item: MokiDevice, label: EtiquetaMoki) {
    const networks = await Bluetooth.connectAndScan(item.id, label.codigo);
    setPairing(label);
    setDevice(item);
    setCode('');
    setNets(networks);
    setNetwork(null);
    setManual(networks.length === 0);
    setSsid('');
    setPassword('');
    setStage('wifi');
  }

  function searchPairedMoki() {
    if (!pairing) return;
    void run('Buscando tu Moki…', async () => {
      const nearby = await scanForMokis();
      const item = nearby.find((entry) => entry.name === pairing.nombre);
      if (!item) throw new Error('No encontramos el Moki de esta etiqueta. Acércalo al celular y comprueba que el aro parpadee en morado.');
      await connectToMoki(item, pairing);
    });
  }

  function search() {
    void run('Buscando Mokis cercanos…', async () => {
      setDevices(null);
      setDevices(await scanForMokis());
    });
  }

  function connect() {
    if (!device) return;
    void run('Conectando con Moki…', () => connectToMoki(device, { nombre: device.name, codigo: code }));
  }

  function selectDevice(item: MokiDevice) {
    setDevice(item);
    setCode('');
    setError('');
    setStage('code');
  }

  const syncLocalHistory = useCallback(() => {
    void run('Descargando lecturas…', async () => {
      setHistoryNotice('');
      const mokis = await MokiLocal.discover();
      if (!mokis.length) throw new Error('No encontramos un Moki en esta red Wi‑Fi.');
      await guardarVinculacion();
      setLinked(true);
      let count = 0;
      let failed = 0;
      for (const moki of mokis) {
        try {
          count += await sincronizarHistorial(moki.id);
        } catch {
          failed += 1;
        }
      }
      setHistoryRevision((previous) => previous + 1);
      if (failed === mokis.length) throw new Error('Moki no respondió. Comprueba que sigue conectado a esta red.');
      const status = count === 0 ? 'El historial está al día.'
        : count === 1 ? 'Se descargó 1 lectura.' : `Se descargaron ${count} lecturas.`;
      setHistoryNotice(failed ? `${status} Algún Moki no respondió.` : status);
    });
  }, [run]);

  useEffect(() => {
    if (starting || !calendarOpen || !linked) return;
    const initialSync = setTimeout(syncLocalHistory, 0);
    const listener = AppState.addEventListener('change', (state) => {
      if (state === 'active') syncLocalHistory();
    });
    return () => {
      clearTimeout(initialSync);
      listener.remove();
    };
  }, [calendarOpen, linked, starting, syncLocalHistory]);

  function provision() {
    void run('Conectando Moki a la red…', async () => {
      try {
        await Bluetooth.provision(ssid, password);
        await guardarVinculacion();
        if (pairing) {
          const stored = await setItemAsync(CLAVE_ETIQUETA_MOKI, codificarEtiquetaMoki(pairing))
            .then(() => true, () => false);
          if (stored) setSavedPairing(pairing);
        }
        setPassword('');
        setPairing(null);
        setDevice(null);
        setLinked(true);
        setCalendarOpen(true);
      } catch (failure) {
        const code = (failure as { code?: string } | null)?.code;
        if (code === 'DISCONNECTED' || code === 'TIMEOUT') {
          setStage(pairing ? 'pair' : 'find');
          setDevice(null);
          setDevices(null);
          setPassword('');
        }
        throw failure;
      }
    });
  }

  function backToFind() {
    readingQr.current = false;
    setError('');
    setNeedsSettings(false);
    setPairing(null);
    setDevice(null);
    setStage('find');
  }

  function backToSearch() {
    void run('Cerrando conexión…', async () => {
      await Bluetooth.disconnect();
      setCode('');
      setPassword('');
      setDevice(null);
      if (stage === 'code') setStage('manual');
      else backToFind();
    });
  }

  const title = {
    find: linked ? 'Cambia el Wi‑Fi de Moki' : 'Sincroniza tu Moki',
    qr: 'Escanea el QR de Moki',
    pair: 'Activa Bluetooth en Moki',
    manual: 'Busca tu Moki',
    code: 'Vincula tu Moki',
    wifi: 'Conecta a Wi‑Fi',
  }[stage];
  const subtitle = device?.name ?? (stage === 'pair' ? pairing?.nombre : undefined);
  const needsPassword = manual || network?.secured;
  const passwordLengthOk = password.length === 0 ? manual && !network : password.length >= 8;

  if (starting) {
    return <SafeAreaView style={[styles.screen, styles.starting]}>
      <StatusBar style="dark" />
      <ActivityIndicator accessibilityLabel="Abriendo Moki" color={colors.plum} />
    </SafeAreaView>;
  }

  if (calendarOpen) {
    return (
      <SafeAreaView style={styles.screen}>
        <StatusBar style="dark" />
        <Calendario
          aviso={error || historyNotice}
          revision={historyRevision}
          sincronizando={!!busy}
          onConfigurarWifi={() => {
            setDevices(null);
            backToFind();
            setCalendarOpen(false);
          }}
          onSincronizar={syncLocalHistory}
        />
      </SafeAreaView>
    );
  }

  return (
    <SafeAreaView style={styles.screen}>
      <StatusBar style="dark" />
      <ScrollView keyboardShouldPersistTaps="handled" contentContainerStyle={styles.scroll}>
        <View style={styles.layout}>
          <View style={styles.header}>
            {stage !== 'qr' && <View style={styles.halo}>
              <Image source={require('./assets/moki-foreground.png')} style={styles.avatar} accessibilityIgnoresInvertColors />
            </View>}
            <Text accessibilityRole="header" style={styles.title}>{title}</Text>
            {subtitle && <Text style={styles.subtitle}>{subtitle}</Text>}
          </View>

          <View style={styles.panel}>
            {stage === 'find' && <>
              {savedPairing && <Button title="Buscar mi Moki" onPress={() => selectPairing(savedPairing)} disabled={!!busy} />}
              <Button title="Escanear QR de mi Moki" onPress={openQr} secondary={!!savedPairing} disabled={!!busy} />
              <Button title="Vincular con código" secondary onPress={() => {
                setDevices(null);
                setError('');
                setNeedsSettings(false);
                setStage('manual');
              }} disabled={!!busy} />
              <Button title={linked ? 'Volver al calendario' : 'Ver calendario'} secondary
                onPress={() => { setError(''); setCalendarOpen(true); }} disabled={!!busy} />
            </>}

            {stage === 'qr' && <>
              <Text style={styles.body}>Apunta la cámara al QR de la etiqueta de tu Moki.</Text>
              <CameraView facing="back" style={styles.camera}
                barcodeScannerSettings={{ barcodeTypes: ['qr'] }} onBarcodeScanned={readQr}
                onMountError={() => setError('No se pudo abrir la cámara. Vuelve a intentarlo.')} />
              <Button title="Volver" secondary onPress={backToFind} />
            </>}

            {stage === 'pair' && <>
              <Text style={styles.body}>Mantén presionado el botón 3 durante tres segundos, hasta que el aro parpadee en morado.</Text>
              <Button title="Buscar Moki" onPress={searchPairedMoki} disabled={!!busy} />
              <Button title="Volver" secondary onPress={backToFind} disabled={!!busy} />
            </>}

            {stage === 'manual' && <>
              <Text style={styles.body}>Mantén presionado el botón 3 de Moki durante tres segundos. Luego búscalo con Bluetooth.</Text>
              <Button title={devices ? 'Buscar de nuevo' : 'Buscar Moki'} onPress={search} disabled={!!busy} />
              {devices?.length === 0 && <Text style={styles.body}>No encontramos a Moki. Acércalo y activa el emparejamiento otra vez.</Text>}
              {devices?.map((item) => (
                <Button key={item.id} title={item.name} secondary disabled={!!busy}
                  onPress={() => selectDevice(item)} />
              ))}
              <Button title="Volver" secondary onPress={backToFind} disabled={!!busy} />
            </>}

            {stage === 'code' && <>
              <Text style={styles.body}>Ingresa el código de vinculación de tu Moki. Para el prototipo, puedes consultarlo por USB con «p».</Text>
              <Field label="Código de vinculación">
                <SecretInput label="código de vinculación" autoCapitalize="characters" autoCorrect={false}
                  value={code} onChangeText={(value) => setCode(value.replace(/[^0-9a-f]/gi, '').toUpperCase().slice(0, 16))}
                  editable={!busy} />
              </Field>
              <Button title="Ver redes Wi‑Fi"
                onPress={connect} disabled={!!busy || code.length !== 16} />
              <Button title="Volver" secondary onPress={backToSearch} disabled={!!busy} />
            </>}

            {stage === 'wifi' && <>
              <Text style={styles.body}>Elige una red de 2.4 GHz que Moki pueda alcanzar.</Text>
              {!manual && !network && nets.map((item) => (
                <Button key={item.ssid} title={item.ssid} secondary disabled={!!busy}
                  onPress={() => { setNetwork(item); setSsid(item.ssid); setPassword(''); setError(''); }} />
              ))}
              {!manual && !network &&
                <Button title="Ingresar otra red" secondary onPress={() => setManual(true)} disabled={!!busy} />}
              {manual && (
                <Field label="Nombre de la red">
                  <TextInput accessibilityLabel="Nombre de la red" style={[styles.inputFrame, styles.inputText]} editable={!busy}
                    autoCapitalize="none" autoCorrect={false} value={ssid} onChangeText={setSsid} maxLength={32} />
                </Field>
              )}
              {network && <Text style={styles.label}>{network.ssid}</Text>}
              {needsPassword && (
                <Field label={manual ? 'Contraseña (opcional si la red es abierta)' : 'Contraseña'}>
                  <SecretInput label="contraseña Wi-Fi" editable={!busy}
                    autoCapitalize="none" autoCorrect={false} value={password}
                    onChangeText={setPassword} maxLength={64} />
                </Field>
              )}
              {(manual || network) && <>
                <Button title="Conectar a Wi‑Fi" onPress={provision}
                  disabled={!!busy || !ssid || (!!needsPassword && !passwordLengthOk)} />
                {!!nets.length && <Button title="Cambiar red" secondary disabled={!!busy}
                  onPress={() => { setNetwork(null); setManual(false); setSsid(''); setPassword(''); setError(''); }} />}
              </>}
              <Button title="Volver a buscar Moki" secondary onPress={backToSearch} disabled={!!busy} />
            </>}


            {!!busy && <View style={styles.progress} accessibilityLiveRegion="polite">
              <ActivityIndicator color={colors.plum} />
              <Text style={styles.body}>{busy}</Text>
            </View>}
            {!!error && <Text accessibilityLiveRegion="polite" style={styles.error}>{error}</Text>}
            {needsSettings && <Button title="Abrir ajustes" onPress={() => void Linking.openSettings()} secondary />}
          </View>
        </View>
      </ScrollView>
    </SafeAreaView>
  );
}

export default function App() {
  const [ready, error] = useFonts({
    Nunito_700Bold, Nunito_800ExtraBold, PlusJakartaSans_500Medium, PlusJakartaSans_700Bold,
  });
  if (!ready && !error) return <View style={styles.screen} />;
  return <SafeAreaProvider><Setup /></SafeAreaProvider>;
}

const styles = StyleSheet.create({
  screen: { flex: 1, backgroundColor: colors.cream },
  starting: { justifyContent: 'center', alignItems: 'center' },
  scroll: { paddingHorizontal: 22, paddingVertical: 36, alignItems: 'center' },
  layout: { width: '100%', maxWidth: 460, gap: 27 },
  header: { alignItems: 'center', gap: 10 },
  halo: {
    width: 120, height: 120, borderRadius: 60, alignItems: 'center', justifyContent: 'center',
    backgroundColor: colors.soft, marginBottom: 4,
  },
  avatar: { width: 112, height: 112 },
  title: { color: colors.plum, fontFamily: 'Nunito_800ExtraBold', fontSize: 33, textAlign: 'center', lineHeight: 40 },
  subtitle: { color: colors.muted, fontFamily: 'PlusJakartaSans_700Bold', fontSize: 14 },
  panel: {
    padding: 20, borderRadius: 28, borderWidth: 1, borderColor: colors.line, backgroundColor: colors.white, gap: 13,
  },
  camera: { width: '100%', aspectRatio: 1, borderRadius: 18, overflow: 'hidden', backgroundColor: colors.soft },
  body: { color: colors.muted, fontFamily: 'PlusJakartaSans_500Medium', fontSize: 15, lineHeight: 23 },
  label: { color: colors.plum, fontFamily: 'Nunito_800ExtraBold', fontSize: 16 },
  field: { gap: 6 },
  inputFrame: { borderWidth: 1, borderColor: colors.line, borderRadius: 16, backgroundColor: colors.cream },
  inputText: {
    color: colors.plum, minHeight: 52, paddingHorizontal: 13,
    fontFamily: 'PlusJakartaSans_500Medium', fontSize: 16,
  },
  secretRow: { flexDirection: 'row', alignItems: 'center' },
  secretText: { flex: 1, minWidth: 0 },
  secretToggle: { width: 48, height: 48, alignItems: 'center', justifyContent: 'center' },
  secretIcon: { width: 22, height: 22, tintColor: colors.plum },
  button: { minHeight: 52, borderRadius: 19, backgroundColor: colors.plum, justifyContent: 'center', padding: 12 },
  buttonText: { color: colors.white, textAlign: 'center', fontFamily: 'Nunito_800ExtraBold', fontSize: 16 },
  secondaryButton: { backgroundColor: colors.soft },
  secondaryText: { color: colors.plum },
  disabled: { opacity: 0.48 },
  pressed: { opacity: 0.78 },
  progress: { flexDirection: 'row', alignItems: 'center', gap: 9 },
  error: { color: colors.red, fontFamily: 'PlusJakartaSans_700Bold', fontSize: 14, lineHeight: 21 },
});
