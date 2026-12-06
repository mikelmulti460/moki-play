package expo.modules.mokibluetooth

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import com.espressif.provisioning.DeviceConnectionEvent
import com.espressif.provisioning.ESPConstants
import com.espressif.provisioning.ESPDevice
import com.espressif.provisioning.ESPProvisionManager
import com.espressif.provisioning.WiFiAccessPoint
import com.espressif.provisioning.listeners.ProvisionListener
import com.espressif.provisioning.listeners.ResponseListener
import com.espressif.provisioning.listeners.WiFiScanListener
import expo.modules.kotlin.Promise
import expo.modules.kotlin.functions.Queues
import expo.modules.kotlin.modules.Module
import expo.modules.kotlin.modules.ModuleDefinition
import org.greenrobot.eventbus.EventBus
import org.greenrobot.eventbus.Subscribe
import org.greenrobot.eventbus.ThreadMode
import org.json.JSONObject

@SuppressLint("MissingPermission") // La pantalla solicita los permisos antes de llamar al módulo.
class MokiBluetoothModule : Module() {
  private val main = Handler(Looper.getMainLooper())
  private val mokis = linkedMapOf<String, Pair<BluetoothDevice, String>>()
  private var stopScan: ((Boolean) -> Unit)? = null
  private var device: ESPDevice? = null
  private var connecting = false
  private var operation: Promise? = null
  private var timeout: Runnable? = null
  private val service = ParcelUuid.fromString("9f7e2ad1-8d92-4cec-9b28-ce64228085c6")

  override fun definition() = ModuleDefinition {
    Name("MokiBluetooth")
    OnCreate { EventBus.getDefault().register(this@MokiBluetoothModule) }
    OnDestroy {
      EventBus.getDefault().unregister(this@MokiBluetoothModule)
      main.post { closeConnection() }
    }
    AsyncFunction("scan") { promise: Promise -> scan(promise) }.runOnQueue(Queues.MAIN)
    AsyncFunction("connectAndScan") { id: String, code: String, promise: Promise ->
      connect(id, code, promise)
    }.runOnQueue(Queues.MAIN)
    AsyncFunction("provision") { ssid: String, password: String, promise: Promise ->
      provision(ssid, password, promise)
    }.runOnQueue(Queues.MAIN)
    AsyncFunction("disconnect") { closeConnection() }.runOnQueue(Queues.MAIN)
  }

  private fun closeConnection() {
    stopScan?.invoke(true)
    clearOperation()?.reject("CANCELLED", "Se cerró la conexión por Bluetooth.", null)
    val current = device
    device = null
    connecting = false
    runCatching { current?.disconnectDevice() }
  }

  private fun scan(promise: Promise) {
    val bluetooth = appContext.reactContext?.getSystemService(BluetoothManager::class.java)?.adapter
    val scanner = try {
      bluetooth?.bluetoothLeScanner
    } catch (_: SecurityException) {
      promise.reject("PERMISSION", "Concede el permiso de dispositivos cercanos.", null)
      return
    }
    if (scanner == null) {
      promise.reject("BLUETOOTH_OFF", "Activa Bluetooth para buscar tu Moki.", null)
      return
    }

    closeConnection()
    mokis.clear()
    val callback = object : ScanCallback() {
      override fun onScanResult(callbackType: Int, result: ScanResult) {
        val name = result.scanRecord?.deviceName ?: return
        if (name.startsWith("Moki-")) mokis[result.device.address] = result.device to name
      }

      override fun onScanFailed(errorCode: Int) {
        promise.reject("SCAN_FAILED", "No se pudo buscar por Bluetooth. Vuelve a intentarlo.", null)
        stopScan?.invoke(false)
      }
    }
    val finish = Runnable {
      stopScan?.invoke(false)
      promise.resolve(mokis.map { (id, entry) -> mapOf("id" to id, "name" to entry.second) })
    }
    stopScan = { cancelled ->
      stopScan = null
      main.removeCallbacks(finish)
      runCatching { scanner.stopScan(callback) }
      if (cancelled) promise.reject("CANCELLED", "Se cerró la búsqueda por Bluetooth.", null)
    }
    try {
      scanner.startScan(
        listOf(ScanFilter.Builder().setServiceUuid(service).build()),
        ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(),
        callback
      )
      main.postDelayed(finish, 6500)
    } catch (_: SecurityException) {
      promise.reject("PERMISSION", "Concede el permiso de dispositivos cercanos.", null)
      stopScan?.invoke(false)
    } catch (_: IllegalStateException) {
      promise.reject("BLUETOOTH_OFF", "Activa Bluetooth para buscar tu Moki.", null)
      stopScan?.invoke(false)
    }
  }

  private fun connect(id: String, code: String, promise: Promise) {
    val entry = mokis[id]
    val context = appContext.reactContext
    if (entry == null || context == null) {
      promise.reject("MOKI_REQUIRED", "Vuelve a buscar y selecciona tu Moki.", null)
      return
    }
    closeConnection()
    startOperation(promise, 45000, "Moki dejó de responder por Bluetooth.")
    val candidate = ESPProvisionManager.getInstance(context).createESPDevice(
      ESPConstants.TransportType.TRANSPORT_BLE, ESPConstants.SecurityType.SECURITY_2
    )
    device = candidate
    connecting = true
    candidate.userName = "moki"
    candidate.proofOfPossession = code
    try {
      candidate.connectBLEDevice(entry.first, service.uuid.toString())
    } catch (_: SecurityException) {
      fail("PERMISSION", "Concede el permiso de dispositivos cercanos.", true)
    }
  }

  @Subscribe(threadMode = ThreadMode.MAIN)
  fun onDeviceConnection(event: DeviceConnectionEvent) {
    val current = device ?: return
    android.util.Log.println(android.util.Log.INFO, "MokiProvision", "Evento GATT de aprovisionamiento: " + event.eventType)
    if (event.eventType == ESPConstants.EVENT_DEVICE_CONNECTED && connecting) {
      connecting = false
      val protocol = runCatching { JSONObject(current.versionInfo).getJSONObject("prov") }.getOrNull()
      if (protocol?.optInt("sec_ver") != 2) {
        fail("SECURITY_VERSION", "El Moki necesita un firmware compatible con esta app.", true)
        return
      }
      // netprov-v1.2 de Arduino-ESP32 3.3.7 usa el contador de IV de ESP-IDF 5.5
      // aunque el anuncio de protocolo no incluya sec_patch_ver.
      if (!protocol.has("sec_patch_ver") && protocol.optString("ver") == "netprov-v1.2") {
        current.setSecPatchVersion(1)
      }
      current.scanNetworks(object : WiFiScanListener {
        override fun onWifiListReceived(wifiList: ArrayList<WiFiAccessPoint>) {
          android.util.Log.println(android.util.Log.INFO, "MokiProvision", "Respuesta de búsqueda Wi-Fi del ESP32")
          main.post {
            if (device !== current) return@post
            val networks = wifiList.sortedByDescending { it.rssi }
              .filter { it.wifiName.isNotBlank() }
              .distinctBy { it.wifiName }
              .map { mapOf("ssid" to it.wifiName, "signal" to it.rssi, "secured" to (it.security != 0)) }
            clearOperation()?.resolve(networks)
          }
        }

        override fun onWiFiScanFailed(e: Exception?) {
          android.util.Log.println(android.util.Log.INFO, "MokiProvision", "Falló la búsqueda Wi-Fi del ESP32")
          main.post {
            if (device === current) fail(
              "WIFI_SCAN", "Revisa el código de vinculación y vuelve a intentarlo.", true
            )
          }
        }
      })
    } else if (event.eventType == ESPConstants.EVENT_DEVICE_CONNECTION_FAILED ||
      event.eventType == ESPConstants.EVENT_DEVICE_DISCONNECTED
    ) {
      fail("DISCONNECTED", "Se perdió la conexión con Moki. Vuelve a buscarlo.", true)
    }
  }

  private fun provision(ssid: String, password: String, promise: Promise) {
    val current = device
    if (current == null || operation != null) {
      promise.reject("DISCONNECTED", "Vuelve a buscar tu Moki para configurar la red.", null)
      return
    }
    startOperation(promise, 65000, "Moki tardó demasiado en conectarse a la red.")
    current.provision(ssid, password, object : ProvisionListener {
      override fun wifiConfigSent() = Unit
      override fun wifiConfigApplied() = Unit
      override fun createSessionFailed(e: Exception?) = disconnected()
      override fun wifiConfigFailed(e: Exception?) = disconnected()
      override fun wifiConfigApplyFailed(e: Exception?) = disconnected()
      override fun onProvisioningFailed(e: Exception?) = disconnected()

      override fun deviceProvisioningSuccess() {
        main.post {
          if (device === current) {
            clearOperation()?.resolve(null)
            closeConnection()
          }
        }
      }

      override fun provisioningFailedFromDevice(reason: ESPConstants.ProvisionFailureReason?) {
        main.post {
          if (device !== current || operation == null) return@post
          val message = when (reason) {
            ESPConstants.ProvisionFailureReason.AUTH_FAILED -> "La red rechazó la contraseña. Revísala y vuelve a intentar."
            ESPConstants.ProvisionFailureReason.NETWORK_NOT_FOUND -> "Moki no encontró esa red. Comprueba que esté al alcance y use 2.4 GHz."
            else -> "Moki no pudo conectarse a la red. Revisa los datos y vuelve a intentar."
          }
          current.resetWifiStatus(object : ResponseListener {
            override fun onSuccess(returnData: ByteArray?) {
              main.post { if (device === current) fail("WIFI_FAILED", message, false) }
            }

            override fun onFailure(e: Exception?) {
              main.post {
                if (device === current) fail(
                  "DISCONNECTED", "Mantén presionado el botón 3 para volver a vincular Moki.", true
                )
              }
            }
          })
        }
      }

      private fun disconnected() {
        main.post {
          if (device === current) fail("DISCONNECTED", "Vuelve a buscar tu Moki para reintentar.", true)
        }
      }
    })
  }

  private fun startOperation(promise: Promise, duration: Long, message: String) {
    operation = promise
    val timer = Runnable { fail("TIMEOUT", message, true) }
    timeout = timer
    main.postDelayed(timer, duration)
  }

  private fun clearOperation(): Promise? {
    timeout?.let(main::removeCallbacks)
    timeout = null
    return operation.also { operation = null }
  }

  private fun fail(code: String, message: String, disconnect: Boolean) {
    clearOperation()?.reject(code, message, null)
    if (disconnect) closeConnection()
  }
}
