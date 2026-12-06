const { withAndroidManifest } = require('expo/config-plugins');

const permissions = [
  ['ACCESS_NETWORK_STATE', {}],
  ['ACCESS_WIFI_STATE', {}],
  ['CHANGE_WIFI_MULTICAST_STATE', {}],
  ['BLUETOOTH', { 'android:maxSdkVersion': '30' }],
  ['BLUETOOTH_ADMIN', { 'android:maxSdkVersion': '30' }],
  ['ACCESS_FINE_LOCATION', { 'android:maxSdkVersion': '30' }],
  ['BLUETOOTH_SCAN', { 'android:usesPermissionFlags': 'neverForLocation' }],
  ['BLUETOOTH_CONNECT', {}],
];

module.exports = function withMokiBluetooth(config) {
  return withAndroidManifest(config, (result) => {
    const { manifest } = result.modResults;
    const managed = new Set(permissions.map(([name]) => `android.permission.${name}`));
    manifest['uses-permission'] = [
      ...(manifest['uses-permission'] || []).filter((item) => !managed.has(item.$['android:name'])),
      ...permissions.map(([name, attributes]) => ({ $: { 'android:name': `android.permission.${name}`, ...attributes } })),
    ];
    return result;
  });
};
