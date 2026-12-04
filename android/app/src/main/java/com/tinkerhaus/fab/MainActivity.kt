package com.tinkerhaus.fab

import android.Manifest
import android.content.pm.PackageManager
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import kotlinx.coroutines.delay
import org.json.JSONObject
import java.io.File

class MainActivity : ComponentActivity() {
    private var permsOk by mutableStateOf(false)

    private val permLauncher = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { res ->
        permsOk = res.values.all { it } || hasBlePerms()
    }

    private fun hasBlePerms() =
        checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED &&
            checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root = getExternalFilesDir(null) ?: filesDir
        FabNative.appContext = applicationContext
        if (!bleReady) { FabNative.links = LinkManager(applicationContext); bleReady = true }
        installDatabases(root)
        FabNative.nativeInit(root.absolutePath)
        permsOk = hasBlePerms()
        if (!permsOk) permLauncher.launch(arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT))

        setContent {
            FabTheme {
                val ver = FabNative.version.intValue
                val busy = remember(ver) { JSONObject(FabNative.nativeState()).optBoolean("busy") }
                // Keep the screen on while a job runs (writes, scans, reports).
                LaunchedEffect(busy) {
                    if (busy) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                    else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                }
                // Quiet auto-connect to the dongle while the app is open (Settings > Auto-connect).
                LaunchedEffect(permsOk) {
                    delay(1500)
                    while (permsOk) {
                        val st = JSONObject(FabNative.nativeState())
                        val link = st.optJSONObject("link")
                        if (st.optJSONObject("set")?.optBoolean("autoLink") == true &&
                            link?.optString("status") != "connected" && !st.optBoolean("busy") && link?.optBoolean("auto") != true)
                            FabNative.action("autoConnect")
                        delay(15000)
                    }
                }
                FabApp(permsOk = permsOk, askPerms = {
                    permLauncher.launch(arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT))
                })
            }
        }
    }

    /** Copy the bundled feature databases (assets/db) into the app folder once per build. */
    private fun installDatabases(root: File) {
        val db = File(root, "db")
        val stamp = File(db, ".build")
        val build = BuildConfig.VERSION_CODE.toString()
        if (stamp.exists() && stamp.readText() == build) return
        db.mkdirs()
        val names = assets.list("db") ?: return
        for (n in names) {
            assets.open("db/$n").use { inp -> File(db, n).outputStream().use { inp.copyTo(it) } }
        }
        stamp.writeText(build)
        for (d in listOf("asbuilt", "reports", "logs", "factory", "dtc", "config")) File(root, d).mkdirs()
    }

    companion object { private var bleReady = false }
}
