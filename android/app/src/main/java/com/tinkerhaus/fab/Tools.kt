package com.tinkerhaus.fab

import android.content.Intent
import android.net.Uri
import android.provider.Settings as AndroidSettings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CheckboxDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.FileProvider
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.File
import java.net.HttpURLConnection
import java.net.URL

private fun act(cmd: String, arg: String = "") { FabNative.action(cmd, arg) }

private val toolList = listOf(
    "privacy" to "Privacy / Ford tracking", "controls" to "Car controls", "autofix" to "Auto-Fix", "tpms" to "TPMS on / off", "tires" to "Tire pressures (BCM)",
    "factory" to "Factory restore", "compare" to "Factory comparison", "health" to "Health report",
    "odo" to "Odometer", "live" to "Live gauges", "perf" to "Performance timer", "batt" to "Battery tests",
    "swap" to "Module swap assistant", "pats" to "Keys / PATS info", "files" to "Reports & files",
    "dongle" to "Dongle", "log" to "Diagnostics log",
)
fun toolTitle(id: String) = toolList.firstOrNull { it.first == id }?.second ?: id

private val toolSubs = mapOf(
    "privacy" to "Turn Ford telematics data upload and tracking off (or on) - 911 kept separate",
    "controls" to "Steering-wheel, volume and climate buttons, learned from your car",
    "autofix" to "One-button fixes (parking sensors, ...)", "tpms" to "Turn tire monitoring off for wheels without sensors",
    "tires" to "Read the 4 pressures the car last received", "factory" to "Put every module back to factory (VIN-checked)",
    "compare" to "Every setting that differs from factory, explained", "health" to "Modules, codes, backups, odometer in one report",
    "odo" to "Read mileage, or program a replacement cluster", "live" to "Boost, RPM, temps, voltage",
    "perf" to "0-60 mph, 0-100 km/h, quarter mile", "batt" to "Crank and charging tests via the dongle",
    "swap" to "Move the configuration onto a replacement module", "pats" to "Immobilizer configuration (read only)",
    "files" to "Backups, reports and logs on this phone - share them", "dongle" to "Power, mode, firmware update",
    "log" to "What the app did - for troubleshooting",
)

@Composable
fun ToolsMenu(st: JSONObject, nav: Nav) {
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Section {
                toolList.forEach { (id, t) -> MenuRow(t, toolSubs[id] ?: "") { nav.go("tool:$id") } }
            }
        }
    }
}

@Composable
fun ToolScreen(id: String, st: JSONObject, nav: Nav) {
    val connected = st.o("link").s("status") == "connected"
    val idle = !st.b("busy")
    when (id) {
        "privacy" -> PrivacyTool(st, connected, idle)
        "controls" -> ControlsTool(st, connected, idle)
        "autofix" -> AutoFixTool(st, connected && idle)
        "tpms" -> TpmsTool(st, connected && idle)
        "tires" -> TiresTool(st, connected && idle)
        "factory" -> FactoryTool(st, connected && idle)
        "compare" -> CompareTool(st, connected && idle, nav)
        "health" -> HealthTool(st, connected && idle, nav)
        "odo" -> OdoTool(st, connected && idle)
        "live" -> LiveTool(st, connected)
        "perf" -> PerfTool(st, connected)
        "batt" -> BattTool(st, connected && idle)
        "swap" -> SwapTool(st, connected && idle)
        "pats" -> PatsTool(st, connected && idle)
        "files" -> FilesTool(st, nav)
        "dongle" -> DongleTool(st, connected, idle)
        "log" -> LogTool(st, nav)
        else -> Section { Note("Unknown tool") }
    }
}

@Composable
private fun Scroll(content: @Composable () -> Unit) = LazyColumn(Modifier.fillMaxSize()) { item { content() } }

@Composable
private fun NeedLink(ok: Boolean) { if (!ok) Section { Note("Connect to the dongle first (Car tab), and wait for any running job to finish.", Gold) } }

// ---------------------------------------------------------------- Auto-Fix
@Composable
private fun AutoFixTool(st: JSONObject, ok: Boolean) {
    val fix = st.o("fix")
    val confirm = rememberConfirm()
    Scroll {
        NeedLink(ok)
        fix.a("recipes").objs().filter { !it.b("hidden") }.forEach { r ->
            Section(r.s("title")) {
                Note(r.s("desc"))
                Buttons {
                    GhostButton("Check only", enabled = ok) { act("autofix", "${r.i("i")}|0") }
                    GoldButton("Fix it", enabled = ok) {
                        confirm.ask("Run \"${r.s("title")}\"?\n\nEach module is backed up first, then the corrected settings are written, verified, the modules reset and their codes cleared.") {
                            act("autofix", "${r.i("i")}|1")
                        }
                    }
                }
                if (fix.i("sel", -1) == r.i("i") && fix.s("summary").isNotEmpty()) {
                    Text(fix.s("summary"), color = if (fix.i("pending") > 0 && !fix.b("lastApply")) Gold else Green, fontWeight = FontWeight.SemiBold)
                }
            }
        }
        if (fix.s("report").isNotEmpty()) Section("Last report") { Mono(fix.s("report"), 11) }
    }
    ConfirmDialog(confirm)
}

// ---------------------------------------------------------------- TPMS on/off
@Composable
private fun TpmsTool(st: JSONObject, ok: Boolean) {
    val fix = st.o("fix")
    val off = fix.i("tpmsOff", -1)
    val on = fix.i("tpmsOn", -1)
    val confirm = rememberConfirm()
    Scroll {
        NeedLink(ok)
        Section("Tire pressure monitoring") {
            Note("For a set of wheels without sensors: turns TPMS off in the body module, cluster and SYNC so nothing complains. TPMS ON puts back exactly what was there before.")
            Buttons {
                DangerButton("TPMS OFF", enabled = ok && off >= 0) {
                    confirm.ask("Turn tire pressure monitoring OFF?\nUse it only for wheels without sensors.") { act("autofix", "$off|1") }
                }
                GoldButton("TPMS ON", enabled = ok && on >= 0) { act("autofix", "$on|1") }
                GhostButton("Which is it now?", enabled = ok && off >= 0) { act("autofix", "$off|0") }
            }
            val sel = fix.i("sel", -1)
            if ((sel == off || sel == on) && fix.s("summary").isNotEmpty()) {
                val text = if (!fix.b("lastApply") && sel == off) (if (fix.i("pending") > 0) "TPMS is currently ON" else "TPMS is currently OFF") else fix.s("summary")
                Text(text, color = Gold, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
            }
        }
        if (fix.s("report").isNotEmpty() && (fix.i("sel", -1) == off || fix.i("sel", -1) == on)) Section("Report") { Mono(fix.s("report"), 11) }
    }
    ConfirmDialog(confirm)
}

// ---------------------------------------------------------------- Tire pressures (BCM)
@Composable
private fun TiresTool(st: JSONObject, ok: Boolean) = Scroll {
    NeedLink(ok)
    Section("Tire pressures (body module)") {
        Note("Reads the last pressure the car received from each wheel sensor (BCM 726). Around 150 psi on every wheel means the car isn't getting any sensor data (no sensors, or TPMS off).")
        GoldButton("Read tire pressures", enabled = ok) { act("tpmsProbe") }
        if (st.b("tpmsRead")) st.a("tpms").let { a -> (0 until a.length()).forEach { Text(a.optString(it), color = Text1, fontSize = 15.sp) } }
    }
}

// ---------------------------------------------------------------- Factory restore
@Composable
private fun FactoryTool(st: JSONObject, ok: Boolean) {
    val fr = st.o("fr")
    val confirm = rememberConfirm()
    val plan = fr.a("plan").objs()
    Scroll {
        NeedLink(ok)
        Section("Factory as-built restore") {
            Note("Needs the factory .ab file for this VIN in the app's /factory folder (Reports & files > Import factory file). The car's VIN, the file's VIN and the app's VIN must all match before anything is written.")
            Buttons {
                GoldButton("1. Check / plan", enabled = ok) { act("factoryPlan") }
                DangerButton("2. Restore selected", enabled = ok && fr.b("vinOk") && plan.any { it.b("include") }) {
                    confirm.ask("Write the factory configuration to the ${plan.count { it.b("include") }} selected module(s)?\n\nEach is backed up first and verified after.") { act("factoryRestore") }
                }
            }
            if (fr.s("msg").isNotEmpty()) Note(fr.s("msg"), if (fr.b("vinOk")) Green else Gold)
        }
        if (plan.isNotEmpty()) Section("Modules") {
            plan.forEach { p ->
                Row(Modifier.fillMaxWidth().clickable { act("frToggle", p.i("i").toString()) }, verticalAlignment = Alignment.CenterVertically) {
                    Checkbox(checked = p.b("include"), onCheckedChange = { act("frToggle", p.i("i").toString()) },
                        enabled = p.b("include") || p.b("forceable") || p.b("layoutOk"), colors = CheckboxDefaults.colors(checkedColor = Gold))
                    Column(Modifier.weight(1f)) {
                        Text("${p.s("tag")} ${hex3(p.i("addr"))}  -  ${p.i("diff")} of ${p.i("lines")} lines differ", color = Text1, fontSize = 14.sp)
                        Note(p.s("reason"))
                    }
                }
            }
        }
    }
    ConfirmDialog(confirm)
}

// ---------------------------------------------------------------- Factory comparison
@Composable
private fun CompareTool(st: JSONObject, ok: Boolean, nav: Nav) {
    val d = st.o("diff")
    val confirm = rememberConfirm()
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            NeedLink(ok)
            Section("Compare with factory") {
                Note("Reads every module and lists each line that differs from the factory .ab for this VIN, decoded to plain English.")
                Buttons {
                    GoldButton("Run comparison", enabled = ok) { act("factoryDiff") }
                    if (d.s("report").isNotEmpty()) GhostButton("Open report") { nav.go("file:" + d.s("report")) }
                }
                if (d.b("have")) {
                    if (!d.b("ok")) Note(d.s("error"), Red)
                    else Note("${d.a("lines").length()} difference(s) vs ${d.s("file")}")
                }
            }
        }
        items(d.a("lines").objs(), key = { it.i("i") }) { l ->
            Section {
                Text(l.s("at"), color = Gold, fontSize = 14.sp)
                Mono("now     ${l.s("live")}\nfactory ${l.s("fact")}")
                if (l.s("meaning").isNotEmpty()) Note(l.s("meaning"))
                GhostButton("Put this line back to factory", enabled = ok) {
                    confirm.ask("Write the factory value of ${l.s("at")}?") { act("revertFactory", "${l.i("addr")}|${l.i("i")}") }
                }
            }
        }
    }
    ConfirmDialog(confirm)
}

// ---------------------------------------------------------------- Health report
@Composable
private fun HealthTool(st: JSONObject, ok: Boolean, nav: Nav) = Scroll {
    NeedLink(ok)
    Section("Vehicle health report") {
        Note("Reads every module's part numbers and fault codes, backs up every as-built, checks the odometer agrees across modules and notes the battery - all in one report saved on the phone.")
        Buttons {
            GoldButton("Run health report", enabled = ok) { act("health") }
            if (st.s("lastReport").isNotEmpty()) GhostButton("Open last report") { nav.go("file:" + st.s("lastReport")) }
        }
        if (st.s("healthSummary").isNotEmpty()) Text(st.s("healthSummary"), color = Gold)
    }
}

// ---------------------------------------------------------------- Privacy / Ford tracking
private fun privIs911(raw: String) = raw.contains("ECALL", true) || raw.contains("eCall", true) || raw.contains("Emergency", true)
private fun privIsTracking(raw: String): Boolean {
    val k = listOf("Telematics", "Connectivity", "Data Usage", "Health Monitor", "Data Monitoring", "Tracking and Blocking", "Fleet Telematics")
    return k.any { raw.contains(it, true) }
}
@Composable
private fun PrivacyTool(st: JSONObject, connected: Boolean, idle: Boolean) {
    val ab = remember(FabNative.version.intValue) { JSONObject(FabNative.nativeAbJson()) }
    val sum = st.o("ab")
    val mods = st.a("modules").objs()
    val tcuIdx = mods.indexOfFirst { it.i("addr") == 0x754 }
    var editFeature by remember { mutableStateOf<JSONObject?>(null) }
    var digitEdit by remember { mutableStateOf<Triple<Int, Int, Int>?>(null) }
    val ready = ab.b("loaded") && ab.i("addr") == 0x754
    LaunchedEffect(tcuIdx, ready) { if (tcuIdx >= 0 && st.i("selModule", -1) != tcuIdx && !ready) act("selectModule", tcuIdx.toString()) }
    Scroll {
        if (tcuIdx < 0) {
            Section("Privacy / Ford tracking") {
                Note("No telematics module (TCU, 754) found. Scan the vehicle's modules first - if your car has no TCU, nothing is uploading data to Ford.")
                GoldButton("Scan modules", enabled = connected && idle) { act("scan") }
            }
            return@Scroll
        }
        if (!ready) {
            Section("Privacy / Ford tracking") {
                Note("Read the telematics module (TCU) to see what's on. Nothing changes until you pick a value and write it back - a backup is saved first.")
                GoldButton("Read the TCU", enabled = connected && idle) { act("readAb") }
            }
            return@Scroll
        }
        val feats = ab.a("features").objs()
        val tracking = feats.filter { !privIs911(it.s("raw")) && privIsTracking(it.s("raw")) }
        val emergency = feats.filter { privIs911(it.s("raw")) }
        Section {
            Note("These TCU settings control what your car reports to Ford. Tap one to see its options in plain words and pick a value. A backup is saved before any write; Read again undoes pending changes.")
        }
        Section("Data & tracking") {
            Note("Online telematics, data-usage uploads, health monitoring and stolen-vehicle tracking.")
            if (tracking.isEmpty()) Note("None found in this TCU's database.")
            tracking.forEach { f -> PrivacyRow(f) { editFeature = f } }
        }
        Section("911 Assist / Emergency (eCALL)") {
            Text("Automatic crash emergency calling - kept separate so you can leave it ON. On this module eCALL can share a field with tracking/blocking; the value list spells out each combination, so pick the one that keeps 911 on if you want it.", color = Red, fontSize = 13.sp)
            if (emergency.isEmpty()) Note("None found in this TCU's database.")
            emergency.forEach { f -> PrivacyRow(f) { editFeature = f } }
        }
        Section {
            val dirty = sum.i("dirty")
            Text(if (dirty > 0) "$dirty change(s) ready to write" else "No changes yet", color = if (dirty > 0) Gold else Text2)
            Buttons {
                if (dirty > 0) GoldButton("Back up & write to TCU", enabled = connected && idle) { act("writeAb") }
                GhostButton("Read again (undo)", enabled = connected && idle) { act("readAb") }
            }
        }
    }
    editFeature?.let { f -> FeatureDialog(f, onDigits = { digitEdit = Triple(f.i("b"), f.i("l"), f.i("sn")); editFeature = null }) { editFeature = null } }
    digitEdit?.let { (b, l, sn) -> DigitDialog(ab, b, l, sn) { digitEdit = null } }
}
@Composable
private fun PrivacyRow(f: JSONObject, onClick: () -> Unit) {
    Column(Modifier.fillMaxWidth().clickable { onClick() }.padding(vertical = 8.dp)) {
        Text(f.s("title"), color = Text1, fontSize = 15.sp)
        Text("Now: " + (f.s("curLabel").ifEmpty { "(custom value)" }), color = if (f.b("changed")) Gold else Text2, fontSize = 13.sp)
    }
}

// ---------------------------------------------------------------- Car controls
@Composable
private fun ControlsTool(st: JSONObject, connected: Boolean, idle: Boolean) {
    LaunchedEffect(Unit) { act("ctrlLoad") }
    val c = st.o("ctrl")
    val on = c.b("on")
    var learn by remember { mutableStateOf(false) }
    var pick by remember { mutableStateOf(-1) }
    val slots = c.optJSONArray("slots")
    val list = (0 until (slots?.length() ?: 0)).map { slots!!.getJSONObject(it) }
    Scroll {
        NeedLink(connected)
        Section("Car controls") {
            Note(if (learn) "LEARN MODE: tap a button, keep hands off everything for 2 seconds, then press that button on the car 3 times when asked. Needs the FAB dongle, ignition ON."
                 else "${list.count { it.b("learned") }} of ${list.size} learned. Turn emulation on, then tap a gold button to press it. Comfort controls only - nothing here steers, brakes or drives.")
            if (c.s("msg").isNotEmpty()) Text(c.s("msg"), color = Gold)
            Buttons {
                if (on) GoldButton("Emulation ON", enabled = connected) { act("ctrlEnable", "0") }
                else GhostButton("Turn emulation on", enabled = connected && idle) { act("ctrlEnable", "1") }
                if (learn) GoldButton("Done learning") { learn = false } else GhostButton("Learn buttons") { learn = true }
                if (c.b("capturing")) GoldButton("Stop & save capture") { act("ctrlCapture", "") } else GhostButton("Capture (fob/button)", enabled = connected && idle) { act("ctrlCapture", "") }
            }
        }
        list.groupBy { it.s("group") }.forEach { (g, items) ->
            Section(g) {
                Buttons {
                    items.forEach { b ->
                        val i = b.i("i")
                        val l = b.b("learned")
                        if (learn) GhostButton(b.s("label") + if (l) "  ✓" else "", enabled = connected && idle) { pick = i }
                        else if (l) GoldButton(b.s("label"), enabled = connected && on) { act("ctrlPress", i.toString()) }
                        else GhostButton(b.s("label"), enabled = false) {}
                    }
                }
            }
        }
    }
    if (pick >= 0) {
        val b = list.getOrNull(pick)
        androidx.compose.material3.AlertDialog(
            onDismissRequest = { pick = -1 },
            title = { Text(b?.s("label") ?: "") },
            text = { Text(if (b?.b("learned") == true) "Learned: message ${b.s("id")}, ${b.i("bits")} bit(s)." else "Not learned yet.") },
            confirmButton = { androidx.compose.material3.TextButton(onClick = { act("ctrlLearn", pick.toString()); pick = -1 }) { Text(if (b?.b("learned") == true) "Learn again" else "Learn now") } },
            dismissButton = {
                androidx.compose.material3.TextButton(onClick = { if (b?.b("learned") == true) act("ctrlForget", pick.toString()); pick = -1 }) {
                    Text(if (b?.b("learned") == true) "Forget" else "Cancel")
                }
            },
        )
    }
}

// ---------------------------------------------------------------- Odometer
@Composable
private fun OdoTool(st: JSONObject, ok: Boolean) {
    val odo = st.o("odo")
    var entry by remember { mutableStateOf(false) }
    val confirm = rememberConfirm()
    Scroll {
        NeedLink(ok)
        Section("Odometer") {
            if (odo.i("km", -1) >= 0) {
                Text("${odo.i("km")} km   (${(odo.i("km") * 0.621371 + 0.5).toInt()} mi)", color = Gold, fontSize = 24.sp)
                if (odo.b("pcm")) Note("Read from the PCM/BCM total distance - the cluster isn't on this bus. Programming needs the cluster itself.")
            } else Note("Read the cluster's stored mileage, or program it for a cluster swap.")
            Buttons {
                GoldButton("Read mileage", enabled = ok) { act("readOdo") }
                GhostButton("Program (cluster swap)...", enabled = ok && !odo.b("pcm")) { entry = true }
            }
            Note("The cluster accepts increases only. Enter the vehicle's TRUE mileage - for matching a replacement cluster you own.")
        }
    }
    if (entry) InputDialog("Program odometer (km)", if (odo.i("km", -1) > 0) odo.i("km").toString() else "", "Ignition ON, engine OFF.", number = true,
        onDone = { v ->
            entry = false
            val km = v.toLongOrNull() ?: 0
            if (km in 1..2_000_000) confirm.ask("Program the cluster to $km km (${(km * 0.621371 + 0.5).toLong()} mi)?\nIncreases only - it can't be lowered.") { act("writeOdo", km.toString()) }
        }, onCancel = { entry = false })
    ConfirmDialog(confirm)
}

// ---------------------------------------------------------------- Live gauges
@Composable
private fun LiveTool(st: JSONObject, connected: Boolean) {
    DisposableEffect(connected) {
        if (connected) act("liveStart")
        onDispose { act("liveStop") }
    }
    val lv = FabNative.liveVersion.intValue
    val live = remember(lv, FabNative.version.intValue) { JSONObject(FabNative.nativeState()).o("live") }
    fun n(k: String, sentinel: Int) = live.i(k, sentinel).let { if (it == sentinel) null else it }
    val boost = n("map", -1)?.let { m -> (m - (n("baro", -1) ?: 101)) * 0.145 }
    val tiles = listOf(
        "RPM" to (n("rpm", -1)?.toString() ?: "--"),
        "Speed km/h" to (n("kph", -1)?.toString() ?: "--"),
        "Boost psi" to (boost?.let { "%.1f".format(it) } ?: "--"),
        "Coolant °C" to (n("coolant", -1000)?.toString() ?: "--"),
        "Intake °C" to (n("intake", -1000)?.toString() ?: "--"),
        "Throttle %" to (n("throttle", -1)?.toString() ?: "--"),
        "Timing °" to (live.d("timing").let { if (it < -900) "--" else "%.1f".format(it) }),
        "ECU volts" to (live.d("volts").let { if (it < 0) "--" else "%.2f".format(it) }),
    )
    Column(Modifier.fillMaxSize()) {
        if (!connected) NeedLink(false)
        LazyVerticalGrid(columns = GridCells.Fixed(2), modifier = Modifier.weight(1f).padding(8.dp)) {
            items(tiles) { (k, v) ->
                Card(Modifier.padding(6.dp), colors = CardDefaults.cardColors(containerColor = Surf)) {
                    Column(Modifier.fillMaxWidth().padding(14.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                        Text(v, color = Gold, fontSize = 30.sp, fontWeight = FontWeight.Bold)
                        Text(k, color = Text2, fontSize = 12.sp)
                    }
                }
            }
        }
        Row(Modifier.padding(12.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            if (live.b("rec")) DangerButton("Stop recording") { act("liveRecord", "0") }
            else GhostButton("Record to CSV", enabled = connected) { act("liveRecord", "1") }
            if (live.s("recPath").isNotEmpty()) Note(live.s("recPath"))
        }
    }
}

// ---------------------------------------------------------------- Performance timer
@Composable
private fun PerfTool(st: JSONObject, connected: Boolean) {
    val lv = FabNative.liveVersion.intValue
    val p = remember(lv, FabNative.version.intValue) { JSONObject(FabNative.nativeState()).o("perf") }
    DisposableEffect(Unit) { onDispose { act("perfStop") } }
    Scroll {
        NeedLink(connected)
        Section("Performance timer") {
            Text(when (p.i("state")) { 1 -> "Come to a full stop..."; 2 -> "Armed - launch when ready"; 3 -> "Running..."; 4 -> "Done"; else -> "Off" },
                color = Gold, fontSize = 20.sp)
            Kv("Speed", "${p.i("kph")} km/h")
            Kv("0-60 mph", if (p.d("t60") > 0) "%.2f s".format(p.d("t60")) else "-")
            Kv("0-100 km/h", if (p.d("t100") > 0) "%.2f s".format(p.d("t100")) else "-")
            Kv("1/4 mile", if (p.d("qtr") > 0) "%.2f s @ %.0f km/h".format(p.d("qtr"), p.d("trap")) else "-")
            Buttons {
                GoldButton("Start", enabled = connected) { act("perfStart") }
                GhostButton("Stop") { act("perfStop") }
            }
            Note("Uses the PCM's speed about 10 times a second. Only on a closed course.")
        }
    }
}

// ---------------------------------------------------------------- Battery tests
@Composable
private fun BattTool(st: JSONObject, ok: Boolean) {
    val b = st.o("batt")
    Scroll {
        NeedLink(ok)
        Section("Battery tests (via the dongle)") {
            Buttons {
                GoldButton("Crank test", enabled = ok) { act("batt", "1") }
                GoldButton("Charging test", enabled = ok) { act("batt", "2") }
                GhostButton("Refresh", enabled = ok) { act("batt", "3") }
            }
            Note("Crank test: start it, then start the engine when asked. Charging test: engine running.")
            if (b.b("known")) {
                Kv("Resting", "%.2f V".format(b.d("rest")))
                Kv("Minimum", "%.2f V".format(b.d("min")))
                Kv("Average", "%.2f V".format(b.d("avg")))
                if (b.i("drainN") > 0) Kv("Overnight drain", "%.3f V/h (%d samples)".format(b.d("drainVph"), b.i("drainN")))
                if (b.s("verdict").isNotEmpty()) Text(b.s("verdict"), color = Gold, fontSize = 16.sp)
            }
        }
    }
}

// ---------------------------------------------------------------- Module swap
@Composable
private fun SwapTool(st: JSONObject, ok: Boolean) {
    val sw = st.o("swap")
    val confirm = rememberConfirm()
    val present = st.a("modules").objs().filter { it.b("present") }
    Scroll {
        NeedLink(ok)
        if (sw.i("step") == 0) Section("Which module are you replacing?") {
            if (present.isEmpty()) Note("Scan modules first (Car tab).")
            present.forEach { m -> MenuRow("${m.s("tag")}  ${hex3(m.i("addr"))}", m.s("name")) { act("swapStart", m.i("addr").toString()) } }
        } else Section("Swapping ${hex3(sw.i("addr"))}") {
            Note("1. With the OLD module fitted, read it (its configuration is saved to the phone).")
            GoldButton("1. Read old module", enabled = ok) { act("swapRead", "1") }
            if (sw.b("haveOld")) Note("Old: SW ${sw.s("oldSw")}  HW ${sw.s("oldHw")}  -  saved ${sw.s("backup")}", Green)
            Note("2. Fit the NEW module, then read it.")
            GoldButton("2. Read new module", enabled = ok && sw.b("haveOld")) { act("swapRead", "0") }
            if (sw.b("haveNew")) Note("New: SW ${sw.s("newSw")}  HW ${sw.s("newHw")}", Green)
            Note("3. Write the old configuration onto the new module.")
            DangerButton("3. Restore configuration", enabled = ok && sw.b("haveOld") && sw.b("haveNew")) {
                confirm.ask("Write the old module's configuration onto the new one?") { act("swapRestore") }
            }
            GhostButton("Start over") { act("swapReset") }
        }
    }
    ConfirmDialog(confirm)
}

// ---------------------------------------------------------------- PATS (read only)
@Composable
private fun PatsTool(st: JSONObject, ok: Boolean) {
    val p = st.o("pats")
    Scroll {
        NeedLink(ok)
        Section("Keys / PATS (read only)") {
            Note("Reads the immobilizer configuration bits from the body module. Key programming isn't done by this app.")
            GoldButton("Read", enabled = ok) { act("pats") }
            if (p.b("read")) {
                Kv("Timed security access", if (p.b("secAccess")) "allowed" else "no")
                Kv("Key read feature", if (p.b("keyRead")) "yes" else "no")
                Kv("Transceiver type", if (p.i("type", -1) >= 0) p.i("type").toString() else "-")
                if (p.s("note").isNotEmpty()) Note(p.s("note"))
            }
        }
    }
}

// ---------------------------------------------------------------- Reports & files
@Composable
private fun FilesTool(st: JSONObject, nav: Nav) {
    val ctx = LocalContext.current
    var ver by remember { mutableStateOf(0) }
    val vin = st.s("vin")
    val importer = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            val bytes = ctx.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            if (bytes != null) {
                val text = String(bytes)
                val fileVin = Regex("<VIN>([A-HJ-NPR-Z0-9]{17})</VIN>").find(text)?.groupValues?.get(1)
                val name = (fileVin ?: vin.ifEmpty { "factory" }) + ".ab"
                val dir = File(st.s("root"), "factory").apply { mkdirs() }
                File(dir, name).writeBytes(bytes)
                FabNative.onToast("Saved factory file /factory/$name" + (if (fileVin == null) " (no VIN inside the file!)" else ""), fileVin == null)
                ver++
            }
        }
    }
    val lists = remember(ver, FabNative.version.intValue) {
        listOf("/reports" to ".txt", "/asbuilt" to ".abt", "/factory" to ".ab", "/logs" to ".txt,.csv", "/dtc" to ".csv")
            .map { (d, e) -> d to FabNative.action("listFiles", "$d|$e").lines().filter { it.isNotBlank() }.sortedDescending() }
    }
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Section("Files on this phone") {
                Note("Folder: ${st.s("root")} (also visible from a PC over USB under Android/data/com.tinkerhaus.fab/files).")
                Buttons { GoldButton("Import factory .ab file") { importer.launch(arrayOf("*/*")) } }
            }
        }
        lists.forEach { (dir, files) ->
            if (files.isNotEmpty()) item {
                Section(dir.trim('/') + " (${files.size})") {
                    files.take(60).forEach { f ->
                        Row(Modifier.fillMaxWidth().clickable { nav.go("file:$f") }.padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                            Text(f.substringAfterLast('/'), color = Text1, fontSize = 14.sp, modifier = Modifier.weight(1f))
                            TextButton(onClick = { shareFile(ctx, st.s("root"), f) }) { Text("Share", color = Gold) }
                        }
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------- Dongle
@Composable
private fun DongleTool(st: JSONObject, connected: Boolean, idle: Boolean) {
    val d = st.o("dongle")
    val fw = st.o("fw")
    val link = st.o("link")
    val confirm = rememberConfirm()
    val ble = connected && link.i("kind") == 3
    LaunchedEffect(ble) { if (ble) act("dongleStatus") }
    Scroll {
        if (!ble) Section { Note("Connect to the dongle over Bluetooth first (Car tab).", Gold) }
        Section("Dongle") {
            Kv("Firmware", link.s("dongleFw").ifEmpty { "-" })
            Kv("OBD supply", if (d.b("supplyValid")) "%.2f V".format(d.d("supplyV")) else "-")
            Kv("Battery (PCM)", if (d.b("battValid")) "%.2f V".format(d.d("battV")) else "-")
            Kv("Second CAN bus", if (d.b("bus2")) "${d.i("bus2Kbps")} kbit/s" else "no")
            Kv("Mode", if (!d.b("benchKnown")) "-" else if (d.b("bench")) "BENCH simulation" else "Vehicle-safe (passive)", if (d.b("bench")) Gold else Green)
            if (d.b("bench")) Text("⚠ SIM MODE ACTIVE - do NOT connect to a vehicle", color = Red, fontSize = 13.sp)
            Buttons {
                GhostButton("Refresh", enabled = ble) { act("dongleStatus") }
                if (d.b("bench")) GoldButton("Vehicle-safe mode", enabled = ble && idle) { act("dongleMode", "0") }
                else GhostButton("Bench simulation...", enabled = ble && idle) {
                    confirm.ask("Enable bench simulation?\n\nThe dongle will broadcast fake cluster, powertrain and body frames so bench modules think they are in a car. NEVER run it plugged into a real vehicle - the fake frames fight the car\u2019s real modules. Unplug from the OBD port and power it externally first.\n\nThe dongle also refuses on its own if it still sees live vehicle traffic.") { act("dongleMode", "1") }
                }
            }
        }
        Section("Dongle firmware") {
            Buttons {
                GhostButton("Check GitHub", enabled = idle) { act("fwCheck") }
                GoldButton("Update dongle", enabled = ble && idle) {
                    confirm.ask("Update the dongle's firmware from GitHub? It downloads, verifies and reboots by itself (keep it powered).", danger = false) { act("dongleUpdate") }
                }
            }
            if (fw.s("msg").isNotEmpty()) Note(fw.s("msg"))
        }
    }
    ConfirmDialog(confirm)
}

// ---------------------------------------------------------------- Diagnostics log
@Composable
private fun LogTool(st: JSONObject, nav: Nav) {
    var ver by remember { mutableStateOf(0) }
    val text = remember(ver, FabNative.version.intValue) { FabNative.action("log") }
    LazyColumn(Modifier.fillMaxSize().padding(horizontal = 12.dp)) {
        item {
            Buttons {
                GhostButton("Refresh") { ver++ }
                GoldButton("Save to file") {
                    val p = FabNative.action("saveLog")
                    if (p.isNotEmpty()) nav.go("file:$p")
                }
                GhostButton("Network probe", enabled = st.o("link").s("status") == "connected" && !st.b("busy")) { act("networkProbe") }
            }
        }
        items(text.lines().takeLast(800)) { Mono(it, 11) }
    }
}

// ---------------------------------------------------------------- App self-update
@Composable
fun AppUpdateDialog(st: JSONObject, onClose: () -> Unit) {
    val ctx = LocalContext.current
    var msg by remember { mutableStateOf("Checking GitHub...") }
    var apkUrl by remember { mutableStateOf("") }
    var downloading by remember { mutableStateOf(false) }
    val running = st.i("build")
    LaunchedEffect(Unit) {
        val m = withContext(Dispatchers.IO) {
            FabNative.httpGet("https://raw.githubusercontent.com/tnap1979/ford-asbuilt-esp32-tablet/fw-latest/manifest.txt", 15000)
        }
        if (m == null) { msg = "Could not reach GitHub."; return@LaunchedEffect }
        val kv = m.lines().mapNotNull { l -> l.split('=', limit = 2).takeIf { it.size == 2 }?.let { it[0] to it[1] } }.toMap()
        val latest = kv["android_build"]?.toIntOrNull() ?: 0
        apkUrl = kv["android_url"] ?: ""
        msg = when {
            latest == 0 || apkUrl.isEmpty() -> "No app build published yet."
            latest > running -> "Version 1.0.$latest is available (you have 1.0.$running)."
            else -> "You're up to date (1.0.$running)."
        }
        if (latest <= running) apkUrl = ""
    }
    LaunchedEffect(downloading) {
        if (!downloading) return@LaunchedEffect
        val f = File(ctx.cacheDir, "fab_update.apk")
        val ok = withContext(Dispatchers.IO) {
            try {
                val c = URL(apkUrl).openConnection() as HttpURLConnection
                c.connectTimeout = 20000; c.readTimeout = 30000
                c.inputStream.use { inp -> f.outputStream().use { inp.copyTo(it) } }
                c.disconnect(); true
            } catch (e: Exception) { false }
        }
        downloading = false
        if (!ok) { msg = "Download failed - try again."; return@LaunchedEffect }
        if (!ctx.packageManager.canRequestPackageInstalls()) {
            msg = "Allow \"Install unknown apps\" for Ford As-Built, then tap Install again."
            ctx.startActivity(Intent(AndroidSettings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + ctx.packageName)))
            return@LaunchedEffect
        }
        val uri = FileProvider.getUriForFile(ctx, ctx.packageName + ".files", f)
        ctx.startActivity(Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/vnd.android.package-archive")
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK))
        onClose()
    }
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text("App update") },
        text = { Text(if (downloading) "Downloading..." else msg) },
        confirmButton = {
            if (apkUrl.isNotEmpty() && !downloading) TextButton(onClick = { downloading = true }) { Text("Install", color = Gold) }
        },
        dismissButton = { TextButton(onClick = onClose) { Text("Close") } },
    )
}
