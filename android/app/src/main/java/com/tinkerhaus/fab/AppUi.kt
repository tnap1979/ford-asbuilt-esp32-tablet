package com.tinkerhaus.fab

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Build
import androidx.compose.material.icons.filled.DirectionsCar
import androidx.compose.material.icons.filled.Memory
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/** A tiny back stack of route strings for the current tab ("module", "tool:autofix", "file:/reports/x.txt"). */
class Nav {
    val stack = mutableStateListOf<String>()
    fun go(r: String) { stack.add(r) }
    fun back(): Boolean = if (stack.isEmpty()) false else { stack.removeAt(stack.lastIndex); true }
    val top: String? get() = stack.lastOrNull()
}

private data class Tab(val title: String, val icon: ImageVector)
private val tabs = listOf(
    Tab("Car", Icons.Filled.DirectionsCar), Tab("As-Built", Icons.Filled.Memory), Tab("Codes", Icons.Filled.Warning),
    Tab("Tools", Icons.Filled.Build), Tab("Settings", Icons.Filled.Settings),
)

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun FabApp(permsOk: Boolean, askPerms: () -> Unit) {
    var tab by rememberSaveable { mutableStateOf(0) }
    val nav = remember { Nav() }
    val st = engineState()
    BackHandler(enabled = nav.top != null) { nav.back() }

    val title = when (val r = nav.top) {
        null -> if (tab == 0) "Ford As-Built" else tabs[tab].title
        "module" -> st.o("ab").let { a -> "As-Built  " + hex3(a.i("addr")) }
        else -> if (r.startsWith("file:")) r.substringAfterLast('/') else toolTitle(r.removePrefix("tool:"))
    }

    Scaffold(
        topBar = {
            Column {
                TopAppBar(
                    title = { Text(title, color = Gold, fontSize = 20.sp) },
                    navigationIcon = {
                        if (nav.top != null) IconButton(onClick = { nav.back() }) { Icon(Icons.AutoMirrored.Filled.ArrowBack, "Back", tint = Text1) }
                    },
                    actions = { LinkBadge(st) },
                    colors = TopAppBarDefaults.topAppBarColors(containerColor = Bg),
                )
                BusyBar(st)
            }
        },
        bottomBar = {
            NavigationBar(containerColor = Surf) {
                tabs.forEachIndexed { i, t ->
                    NavigationBarItem(
                        selected = tab == i,
                        onClick = { if (tab == i) nav.stack.clear() else { tab = i; nav.stack.clear() } },
                        icon = { Icon(t.icon, t.title) },
                        label = { Text(t.title, fontSize = 11.sp) },
                        colors = NavigationBarItemDefaults.colors(selectedIconColor = Gold, selectedTextColor = Gold, indicatorColor = GoldSoft,
                            unselectedIconColor = Text2, unselectedTextColor = Text2),
                    )
                }
            }
        },
        containerColor = Bg,
    ) { pad ->
        Box(Modifier.padding(pad).fillMaxSize()) {
            val r = nav.top
            when {
                r == "module" -> ModuleScreen(st, nav)
                r != null && r.startsWith("tool:") -> ToolScreen(r.removePrefix("tool:"), st, nav)
                r != null && r.startsWith("file:") -> FileScreen(r.removePrefix("file:"), st)
                tab == 0 -> CarScreen(st, nav, permsOk, askPerms) { tab = 1; nav.stack.clear() }
                tab == 1 -> ModulesScreen(st, nav)
                tab == 2 -> CodesScreen(st)
                tab == 3 -> ToolsMenu(st, nav)
                else -> SettingsScreen(st, nav)
            }
        }
    }
}

@Composable
private fun LinkBadge(st: org.json.JSONObject) {
    val l = st.o("link")
    val (t, c) = when (l.s("status")) {
        "connected" -> (when (l.i("kind")) { 4 -> "DEMO"; 5, 6, 7 -> "ADAPTER"; else -> "LINKED" }) to Green
        "connecting" -> "…" to Gold
        else -> (if (l.b("auto")) "SEARCHING" else "OFFLINE") to Text2
    }
    Row(Modifier.padding(end = 12.dp), verticalAlignment = Alignment.CenterVertically) { Pill(t, c) }
}

@Composable
private fun BusyBar(st: org.json.JSONObject) {
    if (!st.b("busy")) return
    Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 4.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            CircularProgressIndicator(Modifier.size(14.dp), color = Gold, strokeWidth = 2.dp)
            Text(st.s("busyText"), color = Text1, fontSize = 13.sp)
        }
        Spacer(Modifier.height(4.dp))
        val p = st.i("busyPct")
        if (p in 1..100) LinearProgressIndicator(progress = { p / 100f }, modifier = Modifier.fillMaxWidth(), color = Gold, trackColor = Surf2)
        else LinearProgressIndicator(modifier = Modifier.fillMaxWidth(), color = Gold, trackColor = Surf2)
    }
}
