package expo.modules.mokibluetooth

import android.content.Context
import android.net.ConnectivityManager
import android.net.LinkAddress
import android.net.Network
import android.net.NetworkCapabilities
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import expo.modules.kotlin.exception.CodedException
import expo.modules.kotlin.modules.Module
import expo.modules.kotlin.modules.ModuleDefinition
import java.io.DataInputStream
import java.io.IOException
import java.net.Inet4Address
import java.net.InetSocketAddress
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicReference

@Suppress("DEPRECATION")
class MokiLocalModule : Module() {
  private data class LocalWifi(val network: Network, val links: List<LinkAddress>) {
    fun contains(address: Inet4Address): Boolean {
      val destination = ByteBuffer.wrap(address.address).int
      return links.any { link ->
        val local = ByteBuffer.wrap(link.address.address).int
        val mask = -1 shl (32 - link.prefixLength)
        ((destination xor local) and mask) == 0
      }
    }
  }

  private data class Moki(val name: String, val address: Inet4Address, val port: Int)
  private val devices = ConcurrentHashMap<String, Moki>()
  private val callbackExecutor = Executor { it.run() }

  override fun definition() = ModuleDefinition {
    Name("MokiLocal")
    AsyncFunction("discover") { discover() }
    AsyncFunction("readHistory") { id: String, after: Long, timestamp: Long -> readHistory(id, after, timestamp) }
  }

  private fun context(): Context =
    appContext.reactContext ?: throw CodedException("El contexto de Android no está disponible.", null)

  private fun wifi(): LocalWifi {
    val connectivity = context().getSystemService(ConnectivityManager::class.java)
    for (network in connectivity.allNetworks) {
      if (connectivity.getNetworkCapabilities(network)?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) != true) continue
      val links = connectivity.getLinkProperties(network)?.linkAddresses.orEmpty()
        .filter { it.address is Inet4Address && it.prefixLength in 1..32 }
      if (links.isNotEmpty()) return LocalWifi(network, links)
    }
    throw CodedException("Conecta el teléfono a la misma red Wi‑Fi que Moki.", null)
  }

  private fun discover(): List<Map<String, String>> {
    val wifi = wifi()
    val context = context()
    val nsd = context.getSystemService(NsdManager::class.java)
    val lock = context.applicationContext.getSystemService(WifiManager::class.java)
      .createMulticastLock("moki-discovery")
    val candidates = ConcurrentHashMap<String, NsdServiceInfo>()
    val done = CountDownLatch(1)
    val stopped = CountDownLatch(1)
    val error = AtomicReference<Int>()
    val listener = object : NsdManager.DiscoveryListener {
      override fun onDiscoveryStarted(serviceType: String) = Unit
      override fun onDiscoveryStopped(serviceType: String) = stopped.countDown()

      override fun onServiceFound(info: NsdServiceInfo) {
        if (info.serviceName.startsWith("Moki-")) candidates[info.serviceName] = info
      }

      override fun onServiceLost(info: NsdServiceInfo) {
        candidates.remove(info.serviceName)
      }

      override fun onStartDiscoveryFailed(serviceType: String, errorCode: Int) {
        error.set(errorCode)
        done.countDown()
      }

      override fun onStopDiscoveryFailed(serviceType: String, errorCode: Int) = stopped.countDown()
    }

    lock.acquire()
    try {
      if (Build.VERSION.SDK_INT >= 33) {
        nsd.discoverServices("_moki._tcp.", NsdManager.PROTOCOL_DNS_SD, wifi.network, callbackExecutor, listener)
      } else {
        nsd.discoverServices("_moki._tcp.", NsdManager.PROTOCOL_DNS_SD, listener)
      }
      done.await(4300, TimeUnit.MILLISECONDS)
      if (error.get() != null) throw CodedException("No se pudo buscar a Moki en esta red.", null)
      runCatching { nsd.stopServiceDiscovery(listener) }
      stopped.await(800, TimeUnit.MILLISECONDS)

      devices.clear()
      for (candidate in candidates.values.sortedBy { it.serviceName }.take(12)) {
        val resolved = resolve(nsd, candidate) ?: continue
        val id = resolved.attributes["id"]?.toString(Charsets.UTF_8) ?: continue
        if (!id.matches(Regex("[0-9a-f]{12}")) || resolved.port != 8765) continue
        val addresses = if (Build.VERSION.SDK_INT >= 34) resolved.hostAddresses else listOfNotNull(resolved.host)
        val address = addresses.filterIsInstance<Inet4Address>().firstOrNull(wifi::contains) ?: continue
        devices[id] = Moki(resolved.serviceName, address, resolved.port)
      }
      return devices.map { (id, moki) -> mapOf("id" to id, "name" to moki.name) }.sortedBy { it["name"] }
    } finally {
      runCatching { nsd.stopServiceDiscovery(listener) }
      lock.release()
    }
  }

  private fun resolve(nsd: NsdManager, service: NsdServiceInfo): NsdServiceInfo? {
    val ready = CountDownLatch(1)
    val result = AtomicReference<NsdServiceInfo>()
    val listener = object : NsdManager.ResolveListener {
      override fun onResolveFailed(serviceInfo: NsdServiceInfo, errorCode: Int) = ready.countDown()
      override fun onServiceResolved(serviceInfo: NsdServiceInfo) {
        result.set(serviceInfo)
        ready.countDown()
      }
    }
    runCatching { nsd.resolveService(service, listener) }.getOrElse { return null }
    ready.await(1800, TimeUnit.MILLISECONDS)
    return result.get()
  }

  private fun readHistory(id: String, after: Long, timestamp: Long): Map<String, Any> {
    val moki = devices[id] ?: throw CodedException("Vuelve a buscar a Moki en tu red Wi‑Fi.", null)
    val wifi = wifi()
    if (!wifi.contains(moki.address)) throw CodedException("El teléfono cambió de red Wi‑Fi.", null)
    val request = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN)
      .put(byteArrayOf(77, 79, 75, 73)).putInt(after.toInt()).putInt(timestamp.toInt()).array()
    try {
      wifi.network.socketFactory.createSocket().use { socket ->
        socket.soTimeout = 3500
        socket.connect(InetSocketAddress(moki.address, moki.port), 2500)
        socket.getOutputStream().write(request)
        val input = DataInputStream(socket.getInputStream())
        val header = ByteBuffer.wrap(ByteArray(5).also(input::readFully)).order(ByteOrder.LITTLE_ENDIAN)
        val latest = header.int.toUInt().toLong()
        val count = header.get().toUByte().toInt()
        if (count > 24) throw IOException("Invalid Moki page size")
        val buffer = ByteBuffer.wrap(ByteArray(count * 9).also(input::readFully)).order(ByteOrder.LITTLE_ENDIAN)
        val readings = List(count) {
          mapOf(
            "sequence" to buffer.int.toUInt().toLong(),
            "timestamp" to buffer.int.toUInt().toLong(),
            "color" to buffer.get().toUByte().toInt()
          )
        }
        return mapOf("latest" to latest, "readings" to readings)
      }
    } catch (_: IOException) {
      throw CodedException("Moki no respondió en la red local. Vuelve a sincronizar.", null)
    }
  }
}
