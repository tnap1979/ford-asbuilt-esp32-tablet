package com.tinkerhaus.fab

import android.annotation.SuppressLint
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.widget.Toast
import androidx.compose.runtime.mutableIntStateOf
import java.net.HttpURLConnection
import java.net.URL

/**
 * The shared FAB engine (the same C++ the tablet and the portable run), plus the callbacks it
 * makes into the app. Every engine call that touches state happens on the main thread; jobs
 * run on the engine's own worker thread and come back through [onUiPost].
 */
@SuppressLint("StaticFieldLeak")
object FabNative {
    init { System.loadLibrary("fab") }

    @JvmStatic external fun nativeInit(root: String)
    @JvmStatic external fun nativeState(): String
    @JvmStatic external fun nativeAbJson(): String
    @JvmStatic external fun nativeAction(cmd: String, arg: String): String
    @JvmStatic external fun nativeDrainUi()
    @JvmStatic external fun nativeBleRx(data: ByteArray)
    @JvmStatic external fun nativeBleLost()

    lateinit var appContext: Context
    lateinit var links: LinkManager
    private val main = Handler(Looper.getMainLooper())

    /** Bumped whenever engine state changes; screens re-read [nativeState] when it moves. */
    val version = mutableIntStateOf(0)
    /** Bumped on live gauge updates only (cheap refresh of the gauge tiles). */
    val liveVersion = mutableIntStateOf(0)

    fun action(cmd: String, arg: String = ""): String = nativeAction(cmd, arg)

    // ---- callbacks from the engine (any thread) ----
    @JvmStatic fun onUiPost() { main.post { nativeDrainUi() } }
    @JvmStatic fun onRefresh() { main.post { version.intValue++ } }
    @JvmStatic fun onBusy() { main.post { version.intValue++ } }
    @JvmStatic fun onLive() { main.post { liveVersion.intValue++ } }
    @JvmStatic fun onToast(text: String, error: Boolean) {
        main.post { Toast.makeText(appContext, text, if (error) Toast.LENGTH_LONG else Toast.LENGTH_SHORT).show() }
    }

    // The link to the car (called on the engine's worker thread; these block). `kind` is the
    // engine's LinkKind: 3 = our dongle, 5/6/7 = generic adapter over BLE / WiFi / classic BT.
    @JvmStatic fun bleConnect(kind: Int, timeoutMs: Int): String = links.connect(kind, timeoutMs.toLong())
    @JvmStatic fun bleWrite(data: ByteArray): Boolean = links.write(data)
    @JvmStatic fun bleDisconnect() = links.disconnect()
    @JvmStatic fun bleInfo(): String = links.info()

    // Generic adapter settings (app preferences; also used from the link threads).
    private fun prefs() = appContext.getSharedPreferences("elm", Context.MODE_PRIVATE)
    fun elmHost(): String = prefs().getString("host", "192.168.0.10") ?: "192.168.0.10"
    fun elmPort(): Int = prefs().getInt("port", 35000)
    fun elmSetAddress(host: String, port: Int) { prefs().edit().putString("host", host).putInt("port", port).apply(); action("elmSet", "$host|$port") }
    fun elmBleAddr(): String = prefs().getString("ble", "") ?: ""
    fun elmBtAddr(): String = prefs().getString("bt", "") ?: ""
    fun elmRememberBle(a: String) { prefs().edit().putString("ble", a).apply() }
    fun elmRememberBt(a: String) { prefs().edit().putString("bt", a).apply() }

    // Plain HTTPS GET for the VIN lookup and the dongle firmware manifest (worker thread).
    @JvmStatic fun httpGet(url: String, timeoutMs: Int): String? = try {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = timeoutMs
        c.readTimeout = timeoutMs
        c.setRequestProperty("User-Agent", "FordAsBuilt-Android")
        try {
            if (c.responseCode == 200) c.inputStream.bufferedReader().use { it.readText() } else null
        } finally { c.disconnect() }
    } catch (e: Exception) { null }
}
