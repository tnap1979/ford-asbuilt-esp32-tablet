package com.tinkerhaus.fab

import android.content.Context
import android.content.Intent
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.FileProvider
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

val Gold = Color(0xFFD4AF37)
val GoldSoft = Color(0xFF3A3220)
val Bg = Color(0xFF121212)
val Surf = Color(0xFF1C1C1E)
val Surf2 = Color(0xFF2A2A2E)
val Text1 = Color(0xFFECECEC)
val Text2 = Color(0xFF9E9EA6)
val Red = Color(0xFFE5484D)
val Green = Color(0xFF4ADE80)

@Composable
fun FabTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = Gold, onPrimary = Color(0xFF141414), secondary = Gold,
            background = Bg, surface = Surf, surfaceVariant = Surf2, onBackground = Text1, onSurface = Text1,
            onSurfaceVariant = Text2, error = Red, outline = Color(0xFF3A3A40),
        ),
        content = content,
    )
}

// ---- JSON helpers ----
fun JSONObject.o(k: String): JSONObject = optJSONObject(k) ?: JSONObject()
fun JSONObject.a(k: String): JSONArray = optJSONArray(k) ?: JSONArray()
fun JSONObject.s(k: String): String = optString(k, "")
fun JSONObject.i(k: String, def: Int = 0): Int = optInt(k, def)
fun JSONObject.b(k: String): Boolean = optBoolean(k, false)
fun JSONObject.d(k: String): Double = optDouble(k, 0.0)
fun JSONArray.objs(): List<JSONObject> = (0 until length()).mapNotNull { optJSONObject(it) }
fun hex3(v: Int) = "%03X".format(v)

/** The engine state, re-read whenever the engine says something changed. */
@Composable
fun engineState(): JSONObject {
    val ver = FabNative.version.intValue
    return remember(ver) { JSONObject(FabNative.nativeState()) }
}

// ---- building blocks ----
@Composable
fun Section(title: String? = null, modifier: Modifier = Modifier, content: @Composable ColumnScope.() -> Unit) {
    Card(
        modifier = modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 6.dp),
        colors = CardDefaults.cardColors(containerColor = Surf),
        shape = RoundedCornerShape(14.dp),
    ) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (title != null) Text(title.uppercase(), color = Gold, fontSize = 12.sp, letterSpacing = 1.5.sp, fontWeight = FontWeight.SemiBold)
            content()
        }
    }
}

@Composable
fun Kv(k: String, v: String, vColor: Color = Text1) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text(k, color = Text2, fontSize = 14.sp, modifier = Modifier.width(120.dp))
        Text(v.ifEmpty { "-" }, color = vColor, fontSize = 15.sp)
    }
}

@Composable
fun Note(t: String, color: Color = Text2) = Text(t, color = color, fontSize = 13.sp)

@Composable
fun Mono(t: String, size: Int = 12) = Text(t, fontFamily = FontFamily.Monospace, fontSize = size.sp, color = Text1)

@Composable
fun GoldButton(text: String, enabled: Boolean = true, onClick: () -> Unit) =
    Button(onClick = onClick, enabled = enabled, colors = ButtonDefaults.buttonColors(containerColor = Gold, contentColor = Color(0xFF141414))) {
        Text(text, fontWeight = FontWeight.SemiBold)
    }

@Composable
fun GhostButton(text: String, enabled: Boolean = true, color: Color = Text1, onClick: () -> Unit) =
    OutlinedButton(onClick = onClick, enabled = enabled) { Text(text, color = if (enabled) color else Text2) }

@Composable
fun DangerButton(text: String, enabled: Boolean = true, onClick: () -> Unit) =
    Button(onClick = onClick, enabled = enabled, colors = ButtonDefaults.buttonColors(containerColor = Red, contentColor = Color.White)) { Text(text) }

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun Buttons(content: @Composable () -> Unit) =
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) { content() }

@Composable
fun MenuRow(title: String, sub: String = "", badge: String = "", badgeColor: Color = Gold, onClick: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().clickable(onClick = onClick).padding(horizontal = 4.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(title, color = Text1, fontSize = 16.sp)
            if (sub.isNotEmpty()) Text(sub, color = Text2, fontSize = 13.sp)
        }
        if (badge.isNotEmpty()) Text(badge, color = badgeColor, fontSize = 14.sp, modifier = Modifier.padding(start = 8.dp))
        Spacer(Modifier.width(4.dp))
        Text("›", color = Text2, fontSize = 22.sp)
    }
}

@Composable
fun Pill(text: String, color: Color) =
    Text(text, color = color, fontSize = 12.sp, modifier = Modifier.background(color.copy(alpha = 0.15f), RoundedCornerShape(8.dp)).padding(horizontal = 8.dp, vertical = 2.dp))

/** A yes/no confirmation. `confirm` holds the pending action while shown. */
class ConfirmState { var text by mutableStateOf<String?>(null); var action: () -> Unit = {}; var danger = true
    fun ask(t: String, danger: Boolean = true, a: () -> Unit) { text = t; action = a; this.danger = danger } }

@Composable
fun rememberConfirm() = remember { ConfirmState() }

@Composable
fun ConfirmDialog(c: ConfirmState) {
    val t = c.text ?: return
    AlertDialog(
        onDismissRequest = { c.text = null },
        title = { Text("Are you sure?") },
        text = { Text(t) },
        confirmButton = { TextButton(onClick = { c.text = null; c.action() }) { Text(if (c.danger) "Yes, do it" else "OK", color = if (c.danger) Red else Gold) } },
        dismissButton = { TextButton(onClick = { c.text = null }) { Text("Cancel") } },
    )
}

/** Single-line text entry dialog. */
@Composable
fun InputDialog(title: String, initial: String, hint: String = "", number: Boolean = false, onDone: (String) -> Unit, onCancel: () -> Unit) {
    var v by remember { mutableStateOf(initial) }
    AlertDialog(
        onDismissRequest = onCancel,
        title = { Text(title) },
        text = {
            Column {
                if (hint.isNotEmpty()) Note(hint)
                OutlinedTextField(value = v, onValueChange = { v = it }, singleLine = true,
                    keyboardOptions = KeyboardOptions(keyboardType = if (number) KeyboardType.Number else KeyboardType.Text))
            }
        },
        confirmButton = { TextButton(onClick = { onDone(v.trim()) }) { Text("OK") } },
        dismissButton = { TextButton(onClick = onCancel) { Text("Cancel") } },
    )
}

/** Share a file from the app folder (reports, backups, logs) to email / Drive / etc. */
fun shareFile(ctx: Context, root: String, path: String) {
    val f = File(root, path.trimStart('/'))
    if (!f.exists()) return
    val uri = FileProvider.getUriForFile(ctx, ctx.packageName + ".files", f)
    val i = Intent(Intent.ACTION_SEND).apply {
        type = "text/plain"
        putExtra(Intent.EXTRA_STREAM, uri)
        putExtra(Intent.EXTRA_SUBJECT, f.name)
        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
    }
    ctx.startActivity(Intent.createChooser(i, "Share ${f.name}").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
}
