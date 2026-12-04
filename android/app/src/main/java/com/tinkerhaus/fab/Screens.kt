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
                    "connected" -> if (link.i("kind") == 4) "Demo car (simulated)" else "Connected"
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
    var filter by rememberSaveable { mutableStateOf("") }
    val importer = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            val text = ctx.contentResolver.openInputStream(uri)?.bufferedReader()?.use { it.readText() } ?: ""
            act("importBackup", text)
        }
    }
    val connected = st.o("link").s("status") == "connected"
    val feats = ab.a("features").objs().filter {
        filter.isBlank() || it.s("title").contains(filter, true) || it.s("cat").contains(filter, true) || it.s("curLabel").contains(filter, true)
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
                items(feats, key = { it.i("i") }) { f ->
                    Row(Modifier.fillMaxWidth().clickable { editFeature = f }.padding(horizontal = 16.dp, vertical = 8.dp)) {
                        Column(Modifier.weight(1f)) {
                            Text(f.s("title"), color = Text1, fontSize = 15.sp)
                            Note("${f.s("cat")}  ·  ${hex3(ab.i("addr"))}-%02d-%02d".format(f.i("b"), f.i("l")))
                        }
                        Column(horizontalAlignment = Alignment.End) {
                            Text(f.s("curLabel").ifEmpty { "(unlisted)" }, color = Gold, fontSize = 14.sp)
                            Text(f.s("cur"), color = Text2, fontFamily = FontFamily.Monospace, fontSize = 12.sp)
                        }
                    }
                    HorizontalDivider(color = Surf2, modifier = Modifier.padding(horizontal = 16.dp))
                }
            } else {
                ab.a("blocks").objs().forEach { b ->
                    items(b.a("lines").objs(), key = { "b${b.i("block")}l${it.i("n")}" }) { l ->
                        Row(Modifier.fillMaxWidth().clickable { editLine = l.s("text") }.padding(horizontal = 16.dp, vertical = 6.dp)) {
                            Text(l.s("text"), fontFamily = FontFamily.Monospace, fontSize = 14.sp, color = if (l.b("dirty")) Gold else Text1)
                        }
                    }
                }
                item { Note("   Tap a line to edit it. Gold lines are changed and not yet written.") }
            }
        }
    }
    ConfirmDialog(confirm)
    editFeature?.let { f -> FeatureDialog(f) { editFeature = null } }
    editLine?.let { t ->
        InputDialog("Edit line", t, "Whole line, e.g. 726-01-01 0101 0000 00 (checksum optional)",
            onDone = { act("setLine", it); editLine = null }, onCancel = { editLine = null })
    }
}

@Composable
private fun FeatureDialog(f: JSONObject, onClose: () -> Unit) {
    var hex by remember { mutableStateOf(f.s("cur")) }
    val vals = f.a("vals").objs()
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(f.s("title"), fontSize = 17.sp) },
        text = {
            Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState())) {
                Note("${f.s("cat")} - currently ${f.s("cur")} (${f.s("curLabel").ifEmpty { "unlisted" }})")
                if (f.s("notes").isNotEmpty()) Note(f.s("notes"), Gold)
                vals.forEachIndexed { idx, v ->
                    Row(Modifier.fillMaxWidth().clickable { act("setFieldVal", "${f.i("i")}|$idx"); onClose() }, verticalAlignment = Alignment.CenterVertically) {
                        RadioButton(selected = v.s("k").equals(f.s("cur"), true), onClick = { act("setFieldVal", "${f.i("i")}|$idx"); onClose() },
                            colors = RadioButtonDefaults.colors(selectedColor = Gold))
                        Text("${v.s("l")}  ", color = Text1, fontSize = 14.sp, modifier = Modifier.weight(1f))
                        Text(v.s("k"), color = Text2, fontFamily = FontFamily.Monospace, fontSize = 12.sp)
                    }
                }
                OutlinedTextField(value = hex, onValueChange = { hex = it.uppercase().filter { c -> c.isLetterOrDigit() }.take(f.i("nn")) },
                    singleLine = true, label = { Text("Or type ${f.i("nn")} hex digit(s)") })
            }
        },
        confirmButton = { TextButton(onClick = { act("setField", "${f.i("i")}|$hex"); onClose() }) { Text("Set") } },
        dismissButton = { TextButton(onClick = onClose) { Text("Cancel") } },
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
