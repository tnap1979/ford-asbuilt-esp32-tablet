package com.tinkerhaus.fab

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.ParcelUuid
import java.util.UUID
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Semaphore
import java.util.concurrent.TimeUnit

/**
 * Bluetooth LE link to the FAB dongle: the same GATT service the tablet and portable use
 * (Nordic-UART style). Bytes the dongle notifies go straight into the engine's bridge
 * parser; writes are chunked to the negotiated MTU.
 */
@SuppressLint("MissingPermission")
class BleLink(private val ctx: Context) {
    companion object {
        val SERVICE: UUID = UUID.fromString("fab10001-5a3e-4c1b-9f0d-6f0a7c2e1b01")
        val RX_CHAR: UUID = UUID.fromString("fab10002-5a3e-4c1b-9f0d-6f0a7c2e1b01")   // phone -> dongle
        val TX_CHAR: UUID = UUID.fromString("fab10003-5a3e-4c1b-9f0d-6f0a7c2e1b01")   // dongle -> phone
        val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    }

    @Volatile private var gatt: BluetoothGatt? = null
    @Volatile private var rx: BluetoothGattCharacteristic? = null
    @Volatile private var mtu = 23
    @Volatile private var rssi = 0
    @Volatile private var ready: CountDownLatch? = null
    @Volatile private var failText = ""
    @Volatile private var connected = false
    private val writeDone = Semaphore(0)

    fun hasPermission(): Boolean =
        ctx.checkSelfPermission(android.Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED &&
            ctx.checkSelfPermission(android.Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED

    /** Scan, connect, set up notifications. Returns "" on success, else a human error. Blocks. */
    fun connectBlocking(timeoutMs: Long): String {
        if (!hasPermission()) return "Allow Bluetooth for this app (Nearby devices permission)"
        val mgr = ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
        val adapter = mgr.adapter ?: return "This phone has no Bluetooth"
        if (!adapter.isEnabled) return "Bluetooth is off - turn it on"
        disconnect()

        // 1) find the dongle by its service UUID
        val found = CountDownLatch(1)
        var device: BluetoothDevice? = null
        val scanner = adapter.bluetoothLeScanner ?: return "Bluetooth scanner unavailable"
        val cb = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, result: ScanResult) {
                if (device == null) { device = result.device; rssi = result.rssi; found.countDown() }
            }
            override fun onScanFailed(errorCode: Int) { failText = "Bluetooth scan failed ($errorCode)"; found.countDown() }
        }
        failText = ""
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        scanner.startScan(listOf(filter), settings, cb)
        found.await(minOf(timeoutMs, 7000L), TimeUnit.MILLISECONDS)
        try { scanner.stopScan(cb) } catch (_: Exception) {}
        val dev = device ?: return failText.ifEmpty { "No dongle found over Bluetooth. Is it powered and nearby?" }

        // 2) connect + MTU + services + notifications
        val latch = CountDownLatch(1)
        ready = latch
        failText = ""
        gatt = dev.connectGatt(ctx, false, callback, BluetoothDevice.TRANSPORT_LE)
        if (!latch.await(timeoutMs, TimeUnit.MILLISECONDS)) {
            disconnect()
            return "Bluetooth connection to the dongle timed out"
        }
        if (failText.isNotEmpty()) { val f = failText; disconnect(); return f }
        connected = true
        return ""
    }

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                g.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
                if (!g.requestMtu(247)) g.discoverServices()
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                val wasUp = connected
                connected = false
                rx = null
                if ((ready?.count ?: 0L) > 0L) { failText = "Bluetooth connection to the dongle failed ($status)"; ready?.countDown() }
                writeDone.release()
                try { g.close() } catch (_: Exception) {}
                if (gatt === g) gatt = null
                if (wasUp) FabNative.nativeBleLost()
            }
        }
        override fun onMtuChanged(g: BluetoothGatt, m: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) mtu = m
            g.discoverServices()
        }
        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            val svc = g.getService(SERVICE)
            val tx = svc?.getCharacteristic(TX_CHAR)
            val r = svc?.getCharacteristic(RX_CHAR)
            if (tx == null || r == null) { failText = "Device is not running the dongle firmware"; ready?.countDown(); return }
            rx = r
            g.setCharacteristicNotification(tx, true)
            val d = tx.getDescriptor(CCCD)
            if (d == null) { ready?.countDown(); return }
            if (Build.VERSION.SDK_INT >= 33) {
                g.writeDescriptor(d, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
            } else {
                @Suppress("DEPRECATION")
                d.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                @Suppress("DEPRECATION")
                g.writeDescriptor(d)
            }
        }
        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) failText = "Could not subscribe to the dongle ($status)"
            ready?.countDown()
        }
        // API 33+
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) {
            if (c.uuid == TX_CHAR) FabNative.nativeBleRx(value)
        }
        // API 31-32
        @Deprecated("Deprecated in Java")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            if (Build.VERSION.SDK_INT < 33 && c.uuid == TX_CHAR) {
                @Suppress("DEPRECATION")
                c.value?.let { FabNative.nativeBleRx(it) }
            }
        }
        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            writeDone.release()
        }
        override fun onReadRemoteRssi(g: BluetoothGatt, r: Int, status: Int) { if (status == BluetoothGatt.GATT_SUCCESS) rssi = r }
    }

    /** Write a bridge frame (worker thread). Waits for each chunk's write callback. */
    fun write(data: ByteArray): Boolean {
        val g = gatt ?: return false
        val c = rx ?: return false
        val chunk = maxOf(20, mtu - 3)
        var off = 0
        while (off < data.size) {
            val part = data.copyOfRange(off, minOf(data.size, off + chunk))
            writeDone.drainPermits()
            val ok = if (Build.VERSION.SDK_INT >= 33) {
                g.writeCharacteristic(c, part, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE) == BluetoothGatt.GATT_SUCCESS
            } else {
                @Suppress("DEPRECATION")
                c.writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
                @Suppress("DEPRECATION")
                c.value = part
                @Suppress("DEPRECATION")
                g.writeCharacteristic(c)
            }
            if (!ok) return false
            if (!writeDone.tryAcquire(2, TimeUnit.SECONDS)) return false
            if (!connected) return false
            off += part.size
        }
        return true
    }

    fun disconnect() {
        connected = false
        val g = gatt
        gatt = null
        rx = null
        try { g?.disconnect() } catch (_: Exception) {}
        try { g?.close() } catch (_: Exception) {}
    }

    fun info(): String {
        val g = gatt ?: return ""
        try { g.readRemoteRssi() } catch (_: Exception) {}
        return "${g.device.address}|$rssi|$mtu"
    }
}
