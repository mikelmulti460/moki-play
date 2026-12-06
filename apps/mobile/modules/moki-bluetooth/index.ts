import { requireNativeModule } from 'expo-modules-core';

export type MokiDevice = { id: string; name: string };
export type WifiNetwork = { ssid: string; signal: number; secured: boolean };
export type CardReading = { sequence: number; timestamp: number; color: number };
export type HistoryPage = { latest: number; readings: CardReading[] };

type MokiBluetoothModule = {
  scan(): Promise<MokiDevice[]>;
  connectAndScan(deviceId: string, code: string): Promise<WifiNetwork[]>;
  provision(ssid: string, password: string): Promise<void>;
  disconnect(): Promise<void>;
};

type MokiLocalModule = {
  discover(): Promise<MokiDevice[]>;
  readHistory(deviceId: string, after: number, timestamp: number): Promise<HistoryPage>;
};

export const MokiLocal = requireNativeModule<MokiLocalModule>('MokiLocal');
export default requireNativeModule<MokiBluetoothModule>('MokiBluetooth');
