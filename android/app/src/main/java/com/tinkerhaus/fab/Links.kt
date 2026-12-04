package com.tinkerhaus.fab

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothSocket
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.os.Build
import java.io.InputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.util.UUID
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Semaphore
import java.util.concurrent.TimeUnit

/** One byte link to the car: our dongle, or a generic ELM327-type adapter. */
interface ByteLink {
    fun write(data: ByteArray): Boolean
    fun disconnect()
    fun info(): String = ""
}

/**
 * Picks the link by the engine's LinkKind number (app.h): 3 = our dongle (Bluetooth LE),
 * 5 = generic adapter over Bluetooth LE, 6 = generic over WiFi, 7 = generic over classic Bluetooth.
 */
class LinkManager(private val ctx: Context) {
    val dongle = BleLink(ctx)
    @Volatile private var active: ByteLink? = null

    fun connect(kind: Int, timeoutMs: Long): String {
        disconnect()
        return when (kind) {
            3 -> dongle.connectBlocking(timeoutMs).also { if (it.isEmpty()) active = DongleLink(dongle) }
            5 -> GenericBle(ctx).let { l -> l.connect(timeoutMs).also { if (it.isEmpty()) active = l } }
            6 -> TcpLink(ctx).let { l -> l.connect().also { if (it.isEmpty()) active = l } }
            7 -> SppLink(ctx).let { l -> l.connect().also { if (it.isEmpty()) active = l } }
            else -> "Unknown link"
        }
    }
    fun write(data: ByteArray): Boolean = active?.write(data) ?: false
    fun disconnect() { active?.disconnect(); active = null }
    fun info(): String = active?.info() ?: ""
}

private class DongleLink(val b: BleLink) : ByteLink {
    override fun write(data: ByteArray) = b.write(data)
    override fun disconnect() = b.disconnect()
    override fun info() = b.info()
}

private val OBD_NAMES = listOf("OBD", "ELM", "VGATE", "VLINK", "V-LINK", "ICAR", "VEEPEAK", "KONNWEI", "VIECAR",
    "LELINK", "CARISTA", "THINKCAR", "BAFX", "SCAN", "OBDLINK")
fun looksLikeObd(name: String?): Boolean = name != null && OBD_NAMES.any { name.uppercase().contains(it) }

/** Generic adapter over Bluetooth LE: finds a notify + write characteristic pair itself. */
@SuppressLint("MissingPermission")
private class GenericBle(private val ctx: Context) : ByteLink {
    private var gatt: BluetoothGatt? = null
    private var wr: BluetoothGattCharacteristic? = null
    private var mtu = 23
    @Volatile private var up = false
    @Volatile private var fail = ""
    private val ready = CountDownLatch(1)
    private val writeDone = Semaphore(0)
    private val known = listOf("0000fff0", "0000ffe0", "000018f0", "6e400001", "e7810a71")
    private val ours = BleLink.SERVICE

    fun connect(timeoutMs: Long): String {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter ?: return "This phone has no Bluetooth"
        if (!adapter.isEnabled) return "Bluetooth is off - turn it on"
        val scanner = adapter.bluetoothLeScanner ?: return "Bluetooth scanner unavailable"
        val remembered = FabNative.elmBleAddr()
        val seen = HashMap<String, Pair<ScanResult, Int>>()
        val cb = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, r: ScanResult) {
                val uuids = r.scanRecord?.serviceUuids?.map { it.uuid.toString().lowercase() } ?: emptyList()
                if (uuids.contains(ours.toString())) return   // our own dongle
                var score = 0
                if (r.device.address == remembered) score += 100
                if (looksLikeObd(r.scanRecord?.deviceName ?: r.device.name)) score += 50
                if (uuids.any { u -> known.any { u.startsWith(it) } }) score += 40
                if (score > 0) seen[r.device.address] = r to score + 100 + r.rssi
            }
        }
        scanner.startScan(null, ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), cb)
        Thread.sleep(minOf(timeoutMs, 6000L))
        try { scanner.stopScan(cb) } catch (_: Exception) {}
        val best = seen.values.maxByOrNull { it.second }?.first
            ?: return "No Bluetooth LE OBD adapter found. Is it plugged in? (Classic Bluetooth adapters: use \"Classic Bluetooth\".)"
        val name = best.scanRecord?.deviceName ?: best.device.name ?: best.device.address
        gatt = best.device.connectGatt(ctx, false, cb2, BluetoothDevice.TRANSPORT_LE)
        if (!ready.await(timeoutMs, TimeUnit.MILLISECONDS)) { disconnect(); return "Bluetooth connection to $name timed out" }
        if (fail.isNotEmpty()) { val f = fail; disconnect(); return "$name: $f" }
        FabNative.elmRememberBle(best.device.address)
        up = true
        return ""
    }

    private val cb2 = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED) { if (!g.requestMtu(247)) g.discoverServices() }
            else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                val was = up
                up = false
                if (ready.count > 0) { fail = "connection failed ($status)"; ready.countDown() }
                writeDone.release()
                try { g.close() } catch (_: Exception) {}
                if (was) FabNative.nativeBleLost()
            }
        }
        override fun onMtuChanged(g: BluetoothGatt, m: Int, status: Int) { if (status == BluetoothGatt.GATT_SUCCESS) mtu = m; g.discoverServices() }
        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            var ntf: BluetoothGattCharacteristic? = null
            for (svc in g.services) {
                var n: BluetoothGattCharacteristic? = null
                var w: BluetoothGattCharacteristic? = null
                for (c in svc.characteristics) {
                    val p = c.properties
                    if (n == null && (p and (BluetoothGattCharacteristic.PROPERTY_NOTIFY or BluetoothGattCharacteristic.PROPERTY_INDICATE)) != 0) n = c
                    if (w == null && (p and (BluetoothGattCharacteristic.PROPERTY_WRITE or BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE)) != 0) w = c
                }
                if (n != null && w != null) { ntf = n; wr = w; break }
            }
            val n = ntf
            if (n == null || wr == null) { fail = "doesn't look like an OBD adapter (no serial channel)"; ready.countDown(); return }
            g.setCharacteristicNotification(n, true)
            val d = n.getDescriptor(UUID.fromString("00002902-0000-1000-8000-00805f9b34fb"))
            if (d == null) { ready.countDown(); return }
            val v = if ((n.properties and BluetoothGattCharacteristic.PROPERTY_NOTIFY) != 0) BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                    else BluetoothGattDescriptor.ENABLE_INDICATION_VALUE
            if (Build.VERSION.SDK_INT >= 33) g.writeDescriptor(d, v)
            else { @Suppress("DEPRECATION") run { d.value = v; g.writeDescriptor(d) } }
        }
        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) { ready.countDown() }
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) { FabNative.nativeBleRx(value) }
        @Deprecated("Deprecated in Java")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            if (Build.VERSION.SDK_INT < 33) { @Suppress("DEPRECATION") c.value?.let { FabNative.nativeBleRx(it) } }
        }
        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) { writeDone.release() }
    }

    override fun write(data: ByteArray): Boolean {
        val g = gatt ?: return false
        val c = wr ?: return false
        val type = if ((c.properties and BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0)
            BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE else BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        var off = 0
        val chunk = maxOf(20, mtu - 3)
        while (off < data.size) {
            val part = data.copyOfRange(off, minOf(data.size, off + chunk))
            writeDone.drainPermits()
            val ok = if (Build.VERSION.SDK_INT >= 33) g.writeCharacteristic(c, part, type) == BluetoothGatt.GATT_SUCCESS
                     else { @Suppress("DEPRECATION") run { c.writeType = type; c.value = part; g.writeCharacteristic(c) } }
            if (!ok || !writeDone.tryAcquire(2, TimeUnit.SECONDS) || !up) return false
            off += part.size
        }
        return true
    }
    override fun disconnect() {
        up = false
        val g = gatt
        gatt = null
        try { g?.disconnect() } catch (_: Exception) {}
        try { g?.close() } catch (_: Exception) {}
    }
    override fun info(): String = gatt?.device?.address?.let { "$it|0|$mtu" } ?: ""
}

/** Reads a stream on its own thread and hands the bytes to the engine. */
private fun startReader(input: InputStream, alive: () -> Boolean) {
    Thread {
        val buf = ByteArray(1024)
        try {
            while (alive()) {
                val n = input.read(buf)
                if (n < 0) break
                if (n > 0) FabNative.nativeBleRx(buf.copyOf(n))
            }
        } catch (_: Exception) {}
        if (alive()) FabNative.nativeBleLost()
    }.apply { isDaemon = true; name = "fab-link-rx" }.start()
}

/** Generic adapter over WiFi (TCP). The phone must be joined to the adapter's network. */
private class TcpLink(private val ctx: Context) : ByteLink {
    private var sock: Socket? = null
    private var out: OutputStream? = null
    @Volatile private var up = false
    fun connect(): String {
        val host = FabNative.elmHost()
        val port = FabNative.elmPort()
        val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        // The adapter's network has no internet, so Android may route traffic over mobile data:
        // open the socket on the WiFi network explicitly.
        @Suppress("DEPRECATION")
        val wifi = cm.allNetworks.firstOrNull { cm.getNetworkCapabilities(it)?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true }
            ?: return "Join the adapter's WiFi first (Android Settings > WiFi, e.g. \"WiFi_OBDII\" or \"V-LINK\"; keep it when it says no internet)"
        return try {
            val s = wifi.socketFactory.createSocket()
            s.tcpNoDelay = true
            s.connect(InetSocketAddress(host, port), 4000)
            sock = s
            out = s.getOutputStream()
            up = true
            startReader(s.getInputStream()) { up }
            ""
        } catch (e: Exception) { "Nothing answered at $host:$port - is the phone on the adapter's WiFi?" }
    }
    override fun write(data: ByteArray): Boolean = try { out?.write(data); out?.flush(); out != null } catch (e: Exception) { false }
    override fun disconnect() { up = false; try { sock?.close() } catch (_: Exception) {}; sock = null; out = null }
    override fun info(): String = "${FabNative.elmHost()}:${FabNative.elmPort()}|0|0"
}

/** Generic adapter over classic Bluetooth (serial port profile) - must be paired in Android first. */
@SuppressLint("MissingPermission")
private class SppLink(private val ctx: Context) : ByteLink {
    private var sock: BluetoothSocket? = null
    private var out: OutputStream? = null
    @Volatile private var up = false
    fun connect(): String {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter ?: return "This phone has no Bluetooth"
        if (!adapter.isEnabled) return "Bluetooth is off - turn it on"
        val paired = adapter.bondedDevices?.toList() ?: emptyList()
        val remembered = FabNative.elmBtAddr()
        val dev = paired.firstOrNull { it.address == remembered } ?: paired.firstOrNull { looksLikeObd(it.name) }
            ?: return "Pair the adapter in Android Settings > Bluetooth first (PIN is usually 1234 or 0000)"
        adapter.cancelDiscovery()
        val spp = UUID.fromString("00001101-0000-1000-8000-00805F9B34FB")
        return try {
            val s = try { dev.createRfcommSocketToServiceRecord(spp).also { it.connect() } }
                    catch (e: Exception) { dev.createInsecureRfcommSocketToServiceRecord(spp).also { it.connect() } }
            sock = s
            out = s.outputStream
            up = true
            FabNative.elmRememberBt(dev.address)
            startReader(s.inputStream) { up }
            ""
        } catch (e: Exception) { "Couldn't connect to ${dev.name ?: dev.address} - is it plugged in and not in use by another app?" }
    }
    override fun write(data: ByteArray): Boolean = try { out?.write(data); out?.flush(); out != null } catch (e: Exception) { false }
    override fun disconnect() { up = false; try { sock?.close() } catch (_: Exception) {}; sock = null; out = null }
    override fun info(): String = sock?.remoteDevice?.address?.let { "$it|0|0" } ?: ""
}
