package com.tinkerhaus.fab

import android.content.Intent
import android.net.Uri
import android.provider.Settings as AndroidSettings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.ui.graphics.Color
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.RadioButtonDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Tab
import androidx.compose.material3.TabRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.json.JSONObject

private fun act(cmd: String, arg: String = "") { FabNative.action(cmd, arg) }

// =====================================================================  Car
@Composable
fun CarScreen(st: JSONObject, nav: Nav, permsOk: Boolean, askPerms: () -> Unit, onAsBuilt: () -> Unit = {}) {
    var typeVin by remember { mutableStateOf(false) }
    var editElm by remember { mutableStateOf(false) }
    val link = st.o("link")
    val connected = link.s("status") == "connected"
    LazyColumn(Modifier.fillMaxSize()) {
        if (!permsOk) item {
            Section("Bluetooth permission") {
                Note("The app needs the Nearby devices permission to talk to the dongle over Bluetooth. It never uses your location.")
                GoldButton("Allow Bluetooth", onClick = askPerms)
            }
        }
        item {
            Section("Dongle link") {
                Kv("Status", when (link.s("status")) {
                    "connected" -> when (link.i("kind")) { 4 -> "Demo car (simulated)"; 5, 6, 7 -> "Connected - generic adapter"; else -> "Connected" }
                    "connecting" -> "Connecting..."
                    "error" -> "Failed"
                    else -> if (link.b("auto")) "Searching for the dongle..." else "Not connected"
                }, if (connected) Green else Text1)
                if (link.s("detail").isNotEmpty()) Note(link.s("detail"))
                Buttons {
                    if (connected) GhostButton("Disconnect") { act("disconnect") }
                    else GoldButton("Connect to dongle", enabled = permsOk && !st.b("busy")) { act("connect") }
                    if (!connected) GhostButton("Try the demo car", enabled = !st.b("busy")) { act("demo") }
                }
                if (!connected) Note("The dongle shows FAB PHONE on its screen when this app is connected.")
            }
        }
        if (!connected) item {
            Section("Other OBD adapters") {
                Note("No FAB dongle with you? Most ELM327-type adapters work too (OBDLink, Vgate, Veepeak, the cheap blue ones): reading, scanning, codes, as-built, Auto-Fix and reports on the main CAN bus. Battery tests and button learning need the FAB dongle.")
                Buttons {
                    GhostButton("Bluetooth LE adapter", enabled = permsOk && !st.b("busy")) { act("connectGeneric", "ble") }
                    GhostButton("Classic Bluetooth (paired)", enabled = permsOk && !st.b("busy")) { act("connectGeneric", "bt") }
                    GhostButton("WiFi adapter", enabled = !st.b("busy")) { act("connectGeneric", "wifi") }
                }
                Note("WiFi adapters: join the adapter's network in Android Settings first (often \"WiFi_OBDII\" or \"V-LINK\"), keep it when Android says there's no internet. Address ${FabNative.elmHost()}:${FabNative.elmPort()}.")
                TextButton(onClick = { editElm = true }) { Text("Change WiFi adapter address", color = Gold) }
            }
        }
        item {
            val v = st.o("veh")
            Section("Vehicle") {
                Kv("VIN", st.s("vin"))
                Kv("Vehicle", listOf(v.i("year").takeIf { it > 0 }?.toString() ?: "", v.s("make"), v.s("model"), v.s("trim")).filter { it.isNotEmpty() }.joinToString(" "))
                val present = st.a("modules").objs().count { it.b("present") }
                Kv("Modules", if (st.b("scanned")) "$present found" else "not scanned")
                val dtc = st.o("dtc")
                Kv("Fault codes", if (dtc.b("scanned")) dtc.i("total").toString() else "not scanned", if (dtc.i("total") > 0) Red else Text1)
                Buttons {
                    GhostButton("Read VIN", enabled = connected) { act("readVin") }
                    GhostButton("Scan modules", enabled = connected) { act("scan") }
                    GhostButton("Type VIN") { typeVin = true }
                    GhostButton("Look up online", enabled = st.s("vin").length == 17) { act("vinOnline") }
                }
            }
        }
        if (connected && link.i("kind") == 3) item {
            val d = st.o("dongle")
            Section("Power") {
                Kv("OBD supply", if (d.b("supplyValid")) "%.2f V".format(d.d("supplyV")) else "-")
                Kv("Battery (PCM)", if (d.b("battValid")) "%.2f V".format(d.d("battV")) else "-")
                if (d.b("usbOnly")) Note("Dongle is on USB power only - plug it into the OBD port.", Gold)
                Buttons { GhostButton("Refresh") { act("dongleStatus") }; GhostButton("Battery tests") { nav.go("tool:batt") } }
            }
        }
        item {
            Section("Quick actions") {
                MenuRow("As-Built editor", "Read, edit, back up and write any module") { onAsBuilt() }
                MenuRow("Auto-Fix", "One-button fixes, like the parking sensors") { nav.go("tool:autofix") }
                MenuRow("TPMS on / off", "For wheels without sensors") { nav.go("tool:tpms") }
                MenuRow("Health report", "Every module, codes, backups, odometer") { nav.go("tool:health") }
                MenuRow("Live gauges", "Boost, RPM, temps, voltage") { nav.go("tool:live") }
            }
        }
    }
    if (editElm) InputDialog("WiFi adapter address", "${FabNative.elmHost()}:${FabNative.elmPort()}", "IP:port, usually 192.168.0.10:35000",
        onDone = { v ->
            val h = v.substringBefore(':').trim()
            val pt = v.substringAfter(':', "35000").trim().toIntOrNull() ?: 35000
            if (h.isNotEmpty()) FabNative.elmSetAddress(h, pt)
            editElm = false
        }, onCancel = { editElm = false })
    if (typeVin) InputDialog("Type the VIN", st.s("vin"), "17 characters, on the dash or door sticker",
        onDone = { act("vinTyped", it.uppercase()); typeVin = false }, onCancel = { typeVin = false })
}

// =====================================================================  Modules
@Composable
fun ModulesScreen(st: JSONObject, nav: Nav) {
    var all by rememberSaveable { mutableStateOf(false) }
    val mods = st.a("modules").objs()
    val shown = if (st.b("scanned") && !all) mods.filter { it.b("present") } else mods
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Section {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text("As-Built editor", color = Gold, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
                        Text(if (st.b("scanned")) "${mods.count { it.b("present") }} modules answered" else "Not scanned yet - showing every module", color = Text1)
                        Note("Pick a module: read it, change settings by name or edit raw lines, back up, write.")
                    }
                    GhostButton("Scan", enabled = st.o("link").s("status") == "connected") { act("scan") }
                }
                if (st.b("scanned")) Row(verticalAlignment = Alignment.CenterVertically) {
                    Switch(checked = all, onCheckedChange = { all = it }, colors = SwitchDefaults.colors(checkedTrackColor = Gold))
                    Text("  Show modules that didn't answer", color = Text2, fontSize = 13.sp)
                }
            }
        }
        items(shown, key = { it.i("i") }) { m ->
            Section {
                Row(Modifier.fillMaxWidth().clickable { act("selectModule", m.i("i").toString()); nav.go("module") },
                    verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                            Text(m.s("tag"), color = Gold, fontWeight = FontWeight.Bold, fontSize = 16.sp)
                            Text(hex3(m.i("addr")), color = Text2, fontSize = 13.sp)
                            if (m.b("critical")) Pill("safety", Red)
                        }
                        Text(m.s("name"), color = Text1, fontSize = 14.sp)
                        if (m.s("part").isNotEmpty()) Note("SW ${m.s("part")}   HW ${m.s("hw")}")
                    }
                    Text("Edit ›", color = Gold, fontSize = 15.sp)
                }
            }
        }
    }
}

// =====================================================================  One module: as-built editor
@Composable
fun ModuleScreen(st: JSONObject, nav: Nav) {
    val ctx = LocalContext.current
    val ver = FabNative.version.intValue
    val ab = remember(ver) { JSONObject(FabNative.nativeAbJson()) }
    val sum = st.o("ab")
    val m = st.a("modules").objs().getOrNull(st.i("selModule", -1)) ?: JSONObject()
    val confirm = rememberConfirm()
    var view by rememberSaveable { mutableStateOf(0) }
    var editFeature by remember { mutableStateOf<JSONObject?>(null) }
    var editLine by remember { mutableStateOf<String?>(null) }
    var digitEdit by remember { mutableStateOf<Triple<Int, Int, Int>?>(null) }   // block, line, digit
    var filter by rememberSaveable { mutableStateOf("") }
    val importer = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            val text = ctx.contentResolver.openInputStream(uri)?.bufferedReader()?.use { it.readText() } ?: ""
            act("importBackup", text)
        }
    }
    val connected = st.o("link").s("status") == "connected"
    val feats = ab.a("features").objs().filter {
        filter.isBlank() || it.s("title").contains(filter, true) || it.s("raw").contains(filter, true) ||
            it.s("cat").contains(filter, true) || it.s("curLabel").contains(filter, true)
    }

    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Section(m.s("tag") + "  " + hex3(m.i("addr"))) {
                Text(m.s("name"), color = Text1)
                if (m.s("part").isNotEmpty()) Note("Software ${m.s("part")}   Hardware ${m.s("hw")}")
                if (m.b("critical")) Note("Safety / powertrain module: writing needs Expert mode (Settings).", Gold)
                Buttons {
                    GoldButton(if (sum.b("loaded")) "Read again" else "Read as-built", enabled = connected && !st.b("busy")) { act("readAb") }
                    GhostButton("Save backup", enabled = sum.b("loaded")) { act("saveBackup") }
                    GhostButton("Load backup file", enabled = sum.b("loaded")) { importer.launch(arrayOf("*/*")) }
                }
                if (sum.b("loaded")) {
                    val dirty = sum.i("dirty")
                    Kv("Blocks", sum.i("blocks").toString())
                    Kv("Pending changes", if (dirty > 0) "$dirty block(s)" else "none", if (dirty > 0) Gold else Text1)
                    Buttons {
                        DangerButton("Write $dirty change(s)", enabled = sum.s("writeBlocker").isEmpty()) {
                            confirm.ask("Write the changed blocks to ${m.s("tag")} (${hex3(m.i("addr"))})?\n\nThe original is backed up first and every block is read back to verify.") { act("writeAb") }
                        }
                        if (dirty > 0) GhostButton("Undo edits") { act("revertEdits") }
                    }
                    if (sum.s("writeBlocker").isNotEmpty() && dirty > 0) Note(sum.s("writeBlocker"), Gold)
                }
            }
        }
        if (!sum.b("loaded")) item {
            Section("How the editor works") {
                Note("1. Tap Read as-built - the module's whole configuration is loaded (needs the car, or the demo car from the Car tab).")
                Note("2. Settings tab: every known setting by name (from the CyanLabs databases) - tap one and pick a new value. Raw lines tab: edit any line in FORScan format.")
                Note("3. Changed lines turn gold. Write sends only the changed blocks - the original is backed up first and every block is read back to verify.")
                Note("You can also load a saved .abt backup or a Ford .ab file onto the module as pending changes.")
                if (!connected) Note("Not connected - connect to the dongle, or use Try the demo car on the Car tab.", Gold)
            }
        }
        if (sum.b("loaded")) {
            item {
                val dbs = ab.a("dbs").objs()
                if (dbs.size > 1) Section("Feature database") {
                    dbs.forEach { d ->
                        Row(Modifier.fillMaxWidth().clickable { act("selectDb", d.i("i").toString()) }, verticalAlignment = Alignment.CenterVertically) {
                            RadioButton(selected = ab.i("selDb", -1) == d.i("i"), onClick = { act("selectDb", d.i("i").toString()) },
                                colors = RadioButtonDefaults.colors(selectedColor = Gold))
                            Column {
                                Text(d.s("title"), color = Text1, fontSize = 14.sp)
                                Note((if (d.i("from") > 0) "${d.i("from")}-${d.i("to")}  " else "") + "${d.i("count")} settings")
                            }
                        }
                    }
                }
            }
            item {
                TabRow(selectedTabIndex = view, containerColor = Bg, contentColor = Gold, modifier = Modifier.padding(horizontal = 12.dp)) {
                    Tab(selected = view == 0, onClick = { view = 0 }, text = { Text("Settings (${ab.a("features").length()})") })
                    Tab(selected = view == 1, onClick = { view = 1 }, text = { Text("Raw lines") })
                }
            }
            if (view == 0) {
                item {
                    OutlinedTextField(value = filter, onValueChange = { filter = it }, singleLine = true, placeholder = { Text("Search settings") },
                        modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp))
                }
                if (ab.a("features").length() == 0) item { Section { Note("No feature database for this module - use Raw lines.") } }
                val changedCount = ab.a("features").objs().count { it.b("changed") }
                if (changedCount > 0 && filter.isBlank()) item {
                    Section { Text("$changedCount setting(s) changed and not written yet - they're marked in gold.", color = Gold, fontSize = 14.sp) }
                }
                feats.groupBy { it.s("cat") }.forEach { (cat, list) ->
                    item(key = "cat:$cat") {
                        Text(cat.uppercase(), color = Gold, fontSize = 12.sp, letterSpacing = 1.2.sp, fontWeight = FontWeight.SemiBold,
                            modifier = Modifier.padding(start = 16.dp, top = 14.dp, bottom = 4.dp))
                    }
                    items(list, key = { it.i("i") }) { f ->
                        Row(Modifier.fillMaxWidth().clickable { editFeature = f }.padding(horizontal = 16.dp, vertical = 8.dp),
                            verticalAlignment = Alignment.CenterVertically) {
                            Column(Modifier.weight(1f)) {
                                Text(f.s("title"), color = if (f.b("changed")) Gold else Text1, fontSize = 15.sp)
                                Note(f.s("where"))
                            }
                            Text(f.s("curLabel").ifEmpty { "value " + f.s("cur") }, color = if (f.b("changed")) Gold else Text2,
                                fontSize = 14.sp, modifier = Modifier.padding(start = 8.dp))
                        }
                        HorizontalDivider(color = Surf2, modifier = Modifier.padding(horizontal = 16.dp))
                    }
                }
            } else {
                ab.a("blocks").objs().forEach { b ->
                    items(b.a("lines").objs(), key = { "b${b.i("block")}l${it.i("n")}" }) { l ->
                        Row(Modifier.fillMaxWidth().clickable { digitEdit = Triple(l.i("block"), l.i("n"), 0) }.padding(horizontal = 16.dp, vertical = 6.dp)) {
                            Text(l.s("text"), fontFamily = FontFamily.Monospace, fontSize = 14.sp, color = if (l.b("dirty")) Gold else Text1)
                        }
                    }
                }
                item {
                    Column(Modifier.padding(horizontal = 16.dp, vertical = 8.dp)) {
                        Note("Tap a line to change it digit by digit - each digit shows which setting it belongs to. Gold lines are changed and not yet written.")
                        TextButton(onClick = { editLine = "" }) { Text("Type a whole line (from a guide)", color = Gold) }
                    }
                }
            }
        }
    }
    ConfirmDialog(confirm)
    editFeature?.let { f -> FeatureDialog(f, onDigits = { digitEdit = Triple(f.i("b"), f.i("l"), f.i("sn")); editFeature = null }) { editFeature = null } }
    digitEdit?.let { (blk, ln, nib) -> DigitDialog(ab, blk, ln, nib) { digitEdit = null } }
    editLine?.let { t ->
        InputDialog("Type a whole line", t, "Exactly as the guide shows it, e.g. 726-08-01 0101 0000 38 (checksum optional)",
            onDone = { act("setLine", it); editLine = null }, onCancel = { editLine = null })
    }
}

@Composable
internal fun FeatureDialog(f: JSONObject, onDigits: () -> Unit, onClose: () -> Unit) {
    var hex by remember { mutableStateOf(f.s("cur")) }
    var showHex by remember { mutableStateOf(false) }
    val vals = f.a("vals").objs()
    val explain = remember(f.i("i"), FabNative.version.intValue) { FabNative.action("explain", f.i("i").toString()) }
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(f.s("title"), fontSize = 18.sp) },
        text = {
            Column(Modifier.heightIn(max = 520.dp).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(explain, color = Text1, fontSize = 14.sp)
                if (vals.isNotEmpty()) Text("Choose:", color = Gold, fontSize = 13.sp, modifier = Modifier.padding(top = 6.dp))
                vals.forEachIndexed { idx, v ->
                    Row(Modifier.fillMaxWidth().clickable { act("setFieldVal", "${f.i("i")}|$idx"); onClose() }, verticalAlignment = Alignment.CenterVertically) {
                        RadioButton(selected = v.s("k").equals(f.s("cur"), true), onClick = { act("setFieldVal", "${f.i("i")}|$idx"); onClose() },
                            colors = RadioButtonDefaults.colors(selectedColor = Gold))
                        Text(v.s("l"), color = Text1, fontSize = 15.sp, modifier = Modifier.weight(1f))
                    }
                }
                if (f.b("changed")) TextButton(onClick = { act("featRevert", f.i("i").toString()); onClose() }) { Text("Put back as it was", color = Gold) }
                TextButton(onClick = onDigits) { Text("Set the digits by hand", color = Gold) }
                if (showHex) OutlinedTextField(value = hex, onValueChange = { hex = it.uppercase().filter { c -> c.isLetterOrDigit() }.take(f.i("nn")) },
                    singleLine = true, label = { Text("${f.i("nn")} hex digit(s)") })
                else TextButton(onClick = { showHex = true }) { Text("Type the value (hex)", color = Text2) }
            }
        },
        confirmButton = { if (showHex) TextButton(onClick = { act("setField", "${f.i("i")}|$hex"); onClose() }) { Text("Set") } },
        dismissButton = { TextButton(onClick = onClose) { Text("Close") } },
    )
}

/** One line, digit by digit: tap a digit to see what it means, then tap 0-F to change it. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun DigitDialog(ab: JSONObject, block: Int, line: Int, startNib: Int, onClose: () -> Unit) {
    var nib by remember { mutableStateOf(startNib) }
    val ver = FabNative.version.intValue
    val ln = remember(ver, block, line) {
        JSONObject(FabNative.nativeAbJson()).a("blocks").objs().firstOrNull { it.i("block") == block }
            ?.a("lines")?.objs()?.firstOrNull { it.i("n") == line } ?: JSONObject()
    }
    val digits = ln.s("digits")
    val orig = ln.s("orig")
    val explain = remember(ver, nib, block, line) { FabNative.action("digitExplain", "$block|$line|$nib") }
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text("%s-%02d-%02d".format(hex3(ab.i("addr")), block, line), fontFamily = FontFamily.Monospace) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    digits.forEachIndexed { k, c ->
                        val changed = orig.getOrNull(k) != c
                        Column(horizontalAlignment = Alignment.CenterHorizontally,
                            modifier = Modifier.clickable { nib = k }
                                .background(if (k == nib) GoldSoft else Surf2, androidx.compose.foundation.shape.RoundedCornerShape(6.dp))
                                .padding(horizontal = 7.dp, vertical = 4.dp)) {
                            Text(c.toString(), fontFamily = FontFamily.Monospace, fontSize = 20.sp,
                                color = if (k == nib) Gold else if (changed) Red else Text1, fontWeight = FontWeight.Bold)
                            Text("${k + 1}", fontSize = 10.sp, color = Text2)
                        }
                    }
                }
                Text(explain, color = Text1, fontSize = 14.sp)
                Text("Set digit ${nib + 1} to:", color = Gold, fontSize = 13.sp)
                FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    "0123456789ABCDEF".forEach { h ->
                        val cur = digits.getOrNull(nib) == h
                        Text(h.toString(), fontFamily = FontFamily.Monospace, fontSize = 18.sp, color = if (cur) Color.Black else Text1,
                            modifier = Modifier.clickable { act("digitSet", "$block|$line|$nib|$h") }
                                .background(if (cur) Gold else Surf2, androidx.compose.foundation.shape.RoundedCornerShape(6.dp))
                                .padding(horizontal = 12.dp, vertical = 6.dp))
                    }
                }
                Note("Changes stay on the phone until you press Write. Red digits differ from what the car had.")
            }
        },
        confirmButton = { TextButton(onClick = onClose) { Text("Done") } },
        dismissButton = {
            if (digits != orig) TextButton(onClick = {
                orig.forEachIndexed { k, c -> if (digits.getOrNull(k) != c) act("digitSet", "$block|$line|$k|$c") }
            }) { Text("Undo this line", color = Text2) }
        },
    )
}

// =====================================================================  Codes
@Composable
fun CodesScreen(st: JSONObject) {
    val dtc = st.o("dtc")
    val confirm = rememberConfirm()
    val connected = st.o("link").s("status") == "connected"
    val mods = dtc.a("mods").objs()
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Section("Fault codes") {
                Kv("Total", if (dtc.b("scanned")) dtc.i("total").toString() else "not scanned", if (dtc.i("total") > 0) Red else Green)
                Buttons {
                    GoldButton("Scan all modules", enabled = connected && !st.b("busy")) { act("scanDtcs") }
                    DangerButton("Clear all", enabled = connected && dtc.b("scanned") && dtc.i("total") > 0) {
                        confirm.ask("Clear the fault codes in every module?") { act("clearDtcs", "-1") }
                    }
                }
                Note("Every scan is also added to /dtc/history.csv in the app folder.")
            }
        }
        items(mods.filter { it.a("codes").length() > 0 }, key = { it.i("i") }) { m ->
            Section("${m.s("tag")}  ${hex3(m.i("addr"))}") {
                Note(m.s("name"))
                m.a("codes").objs().forEach { c ->
                    Column(Modifier.padding(vertical = 4.dp)) {
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                            Text(c.s("code"), color = Gold, fontFamily = FontFamily.Monospace, fontSize = 15.sp)
                            if (c.b("active")) Pill("active", Red)
                            if (c.b("confirmed")) Pill("stored", Gold)
                            if (c.b("pending")) Pill("pending", Text2)
                            if (c.b("mil")) Pill("light on", Red)
                        }
                        Text(c.s("desc"), color = Text1, fontSize = 14.sp)
                    }
                }
                GhostButton("Clear ${m.s("tag")} codes", enabled = connected) {
                    confirm.ask("Clear the fault codes in ${m.s("tag")}?") { act("clearDtcs", m.i("i").toString()) }
                }
            }
        }
        if (dtc.b("scanned") && dtc.i("total") == 0) item { Section { Text("No fault codes stored.", color = Green) } }
    }
    ConfirmDialog(confirm)
}

// =====================================================================  Settings
@Composable
fun SettingsScreen(st: JSONObject, nav: Nav) {
    val ctx = LocalContext.current
    val s = st.o("set")
    var upd by remember { mutableStateOf<String?>(null) }
    @Composable fun Toggle(title: String, sub: String, key: String, on: Boolean) {
        Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) { Text(title, color = Text1); Note(sub) }
            Switch(checked = on, onCheckedChange = { act("setting", "$key|${if (it) 1 else 0}") }, colors = SwitchDefaults.colors(checkedTrackColor = Gold))
        }
    }
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Section("Connection") {
                Toggle("Auto-connect", "Find and connect to the dongle whenever the app is open", "autoLink", s.b("autoLink"))
                Toggle("Auto-scan on connect", "Read the VIN and scan modules right after connecting", "autoScan", s.b("autoScan"))
            }
        }
        item {
            Section("Programming") {
                Toggle("Expert mode", "Allow writes to safety and powertrain modules (airbags, ABS, PCM)", "expert", s.b("expert"))
                Toggle("Reset module after write", "Reboot the module so it picks up the new configuration", "resetAfterWrite", s.b("resetAfterWrite"))
                Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) { Text("Shop mode", color = Text1); Note("Lock out writes, clearing codes and odometer programming") }
                    Switch(checked = s.b("shop"), onCheckedChange = { act("shop", if (it) "1" else "0") }, colors = SwitchDefaults.colors(checkedTrackColor = Gold))
                }
            }
        }
        item {
            Section("App") {
                Kv("Version", "1.0.${st.i("build")}  (engine build ${st.i("build")})")
                Toggle("Check for updates", "Look for a newer app on GitHub when it opens", "autoUpdate", s.b("autoUpdate"))
                Buttons {
                    GoldButton("Check for app update") { upd = "check" }
                    GhostButton("Dongle firmware") { nav.go("tool:dongle") }
                }
                Note("Files (backups, reports, logs, factory .ab): ${st.s("root")}")
                Buttons {
                    GhostButton("Diagnostics log") { nav.go("tool:log") }
                    GhostButton("App permissions") {
                        ctx.startActivity(Intent(AndroidSettings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + ctx.packageName)))
                    }
                }
            }
        }
        item {
            Section("About") {
                Note("Ford As-Built by The TinkerHaus. Same engine as the tablet and the portable: as-built read/write with backups and verify, fault codes, Auto-Fix, factory restore, reports.")
                Note("Use only on vehicles you own or are authorized to service. Wrong as-built values can disable real safety systems.")
            }
        }
    }
    if (upd != null) AppUpdateDialog(st) { upd = null }
}

// =====================================================================  File viewer
@Composable
fun FileScreen(path: String, st: JSONObject) {
    val ctx = LocalContext.current
    val text = remember(path) { FabNative.action("readFile", path) }
    LazyColumn(Modifier.fillMaxSize().padding(horizontal = 12.dp)) {
        item { Buttons { GoldButton("Share") { shareFile(ctx, st.s("root"), path) } } }
        items(text.lines()) { Mono(it) }
    }
}
