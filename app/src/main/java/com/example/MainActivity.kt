package com.example

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import android.os.Bundle
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Code
import androidx.compose.material.icons.rounded.ContentCopy
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.Layers
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.SdStorage
import androidx.compose.material.icons.rounded.Tune
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.example.ui.theme.AmberTertiary
import com.example.ui.theme.CyanSecondary
import com.example.ui.theme.EmeraldPrimary
import com.example.ui.theme.MyApplicationTheme
import com.example.ui.theme.ObsidianBg
import com.example.ui.theme.SlateBorder
import com.example.ui.theme.SlateSurface
import com.example.ui.theme.SlateSurfaceHigh
import com.example.ui.theme.TextMuted
import com.example.ui.theme.TextPrimary
import com.example.ui.theme.TextSecondary
import com.vendor.myapp.EngineBridge
import com.vendor.myapp.GamePlayerActivity
import com.vendor.myapp.MyRomHeaderInfo
import com.vendor.myapp.MyRomInspector
import com.vendor.myapp.MyRomTocEntry
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            MyApplicationTheme {
                VendorHostScreen()
            }
        }
    }
}

private enum class HostTab(val label: String, val icon: ImageVector) {
    LAUNCHER("Runtime", Icons.Rounded.PlayArrow),
    PIPELINE("Pipeline", Icons.Rounded.Layers),
    INTEGRATE("Integrate", Icons.Rounded.Code),
}

@Composable
private fun VendorHostScreen() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var selectedTab by remember { mutableIntStateOf(0) }

    var sampleDevDir by remember { mutableStateOf<File?>(null) }
    var activeRomFile by remember { mutableStateOf<File?>(null) }
    var activeHeader by remember { mutableStateOf<MyRomHeaderInfo?>(null) }
    var statusMessage by remember { mutableStateOf("Ready · Package com.vendor.myapp") }

    // Unpack sample Dev Mode project and pack a genuine MYROM1 test archive on first launch
    LaunchedEffect(Unit) {
        withContext(Dispatchers.IO) {
            val devDir = MyRomInspector.ensureSampleDevProject(context)
            val packedFile = File(context.filesDir, "roms/grassfield_demo.myrom")
            val packed = MyRomInspector.packDirectoryToMyRom(devDir, packedFile, "grassfield_demo")
            withContext(Dispatchers.Main) {
                sampleDevDir = devDir
                activeRomFile = packedFile
                activeHeader = packed.getOrNull()
            }
        }
    }

    // Zero-permission SAF picker for external .myrom archives
    val pickRomLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            statusMessage = "Importing .myrom stream..."
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val dest = File(context.cacheDir, "imported_selected.myrom")
                    context.contentResolver.openInputStream(uri)?.use { input ->
                        dest.outputStream().use { output -> input.copyTo(output) }
                    } ?: error("Cannot open selected document")
                    dest to MyRomInspector.inspect(dest).getOrThrow()
                }
            }
            result.onSuccess { (file, header) ->
                activeRomFile = file
                activeHeader = header
                statusMessage = "Loaded MYROM1 (${header.entryCount} entries)"
            }.onFailure { err ->
                statusMessage = "Invalid archive: ${err.message}"
                Toast.makeText(context, err.message ?: "Invalid .myrom file", Toast.LENGTH_SHORT).show()
            }
        }
    }

    Scaffold(
        modifier = Modifier.fillMaxSize(),
        containerColor = ObsidianBg,
        contentWindowInsets = WindowInsets.safeDrawing,
        bottomBar = {
            NavigationBar(containerColor = SlateSurface, tonalElevation = 0.dp) {
                HostTab.entries.forEachIndexed { idx, tab ->
                    NavigationBarItem(
                        selected = selectedTab == idx,
                        onClick = { selectedTab = idx },
                        icon = { Icon(tab.icon, contentDescription = tab.label) },
                        label = { Text(tab.label, fontSize = 12.sp) },
                        modifier = Modifier.testTag("tab_${tab.name.lowercase()}"),
                    )
                }
            }
        },
    ) { innerPadding ->
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(
                    Brush.verticalGradient(
                        listOf(Color(0xFF0D1720), ObsidianBg, Color(0xFF070A0E))
                    )
                )
                .padding(innerPadding),
            contentAlignment = Alignment.TopCenter,
        ) {
            LazyColumn(
                modifier = Modifier
                    .fillMaxWidth()
                    .widthIn(max = 720.dp),
                contentPadding = PaddingValues(horizontal = 16.dp, vertical = 14.dp),
                verticalArrangement = Arrangement.spacedBy(14.dp),
            ) {
                item {
                    HeaderHero(
                        nativeLinked = EngineBridge.isNativeLoaded,
                        statusText = statusMessage,
                    )
                }

                when (HostTab.entries[selectedTab]) {
                    HostTab.LAUNCHER -> {
                        item {
                            QuickLaunchCard(
                                canLaunchRom = activeRomFile != null,
                                canLaunchDev = sampleDevDir != null,
                                onOpenMyRom = { pickRomLauncher.launch(arrayOf("*/*")) },
                                onLaunchRom = {
                                    activeRomFile?.let { f ->
                                        context.startActivity(
                                            GamePlayerActivity.createIntent(context, f.absolutePath, false)
                                        )
                                    }
                                },
                                onLaunchDev = {
                                    sampleDevDir?.let { d ->
                                        context.startActivity(
                                            GamePlayerActivity.createIntent(context, d.absolutePath, true)
                                        )
                                    }
                                },
                            )
                        }

                        activeHeader?.let { hdr ->
                            item { MyRomHeaderCard(hdr) }
                            items(hdr.entries, key = { it.path }) { entry ->
                                TocEntryRow(entry)
                            }
                        }
                    }

                    HostTab.PIPELINE -> {
                        item { PipelineOverviewCard() }
                        item { LuaApiSurfaceCard() }
                        item { NativeDepsCard() }
                    }

                    HostTab.INTEGRATE -> {
                        item { IntegrationContractCard(context) }
                        item { ProjectTreeCard() }
                    }
                }

                item { Spacer(Modifier.height(12.dp)) }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun HeaderHero(nativeLinked: Boolean, statusText: String) {
    Surface(
        shape = RoundedCornerShape(20.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(modifier = Modifier.padding(18.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(14.dp),
            ) {
                Image(
                    painter = painterResource(id = R.drawable.myrom_engine_icon_1798584915378),
                    contentDescription = stringResource(R.string.cd_engine_icon),
                    contentScale = ContentScale.Crop,
                    modifier = Modifier
                        .size(56.dp)
                        .clip(RoundedCornerShape(14.dp))
                        .border(1.dp, EmeraldPrimary.copy(alpha = 0.45f), RoundedCornerShape(14.dp)),
                )
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = stringResource(R.string.app_name),
                        color = TextPrimary,
                        fontSize = 21.sp,
                        fontWeight = FontWeight.Bold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = stringResource(R.string.vendor_host_subtitle),
                        color = TextSecondary,
                        fontSize = 12.sp,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                Surface(
                    shape = CircleShape,
                    color = if (nativeLinked) EmeraldPrimary.copy(alpha = 0.16f) else AmberTertiary.copy(alpha = 0.16f),
                ) {
                    Text(
                        text = if (nativeLinked) "SO OK" else "STUB",
                        color = if (nativeLinked) EmeraldPrimary else AmberTertiary,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.Bold,
                        fontFamily = FontFamily.Monospace,
                        maxLines = 1,
                        modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp),
                    )
                }
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                SpecChip("arm64-v8a", EmeraldPrimary)
                SpecChip("minSdk 26", CyanSecondary)
                SpecChip("GE8320 Opt", AmberTertiary)
            }

            Text(
                text = statusText,
                color = TextMuted,
                fontSize = 11.sp,
                fontFamily = FontFamily.Monospace,
            )
        }
    }
}

@Composable
private fun SpecChip(text: String, accent: Color) {
    Surface(
        shape = RoundedCornerShape(8.dp),
        color = accent.copy(alpha = 0.12f),
        modifier = Modifier.border(1.dp, accent.copy(alpha = 0.35f), RoundedCornerShape(8.dp)),
    ) {
        Text(
            text = text,
            color = accent,
            fontSize = 11.sp,
            fontWeight = FontWeight.Medium,
            fontFamily = FontFamily.Monospace,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
        )
    }
}

@Composable
private fun QuickLaunchCard(
    canLaunchRom: Boolean,
    canLaunchDev: Boolean,
    onOpenMyRom: () -> Unit,
    onLaunchRom: () -> Unit,
    onLaunchDev: () -> Unit,
) {
    Card(
        shape = RoundedCornerShape(18.dp),
        colors = CardDefaults.cardColors(containerColor = SlateSurface),
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(
                text = "Isolated Player Launchers",
                color = TextPrimary,
                fontSize = 15.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Text(
                text = "Launches com.vendor.myapp.GamePlayerActivity passing only EXTRA_ROM_PATH and EXTRA_IS_DEV_MODE.",
                color = TextSecondary,
                fontSize = 12.sp,
            )
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Button(
                    onClick = onLaunchRom,
                    enabled = canLaunchRom,
                    colors = ButtonDefaults.buttonColors(containerColor = EmeraldPrimary),
                    modifier = Modifier
                        .weight(1f)
                        .testTag("launch_myrom_button"),
                ) {
                    Icon(Icons.Rounded.PlayArrow, contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(6.dp))
                    Text("Run .myrom", fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                OutlinedButton(
                    onClick = onLaunchDev,
                    enabled = canLaunchDev,
                    modifier = Modifier
                        .weight(1f)
                        .testTag("launch_dev_button"),
                ) {
                    Icon(Icons.Rounded.FolderOpen, contentDescription = null, modifier = Modifier.size(18.dp), tint = AmberTertiary)
                    Spacer(Modifier.width(6.dp))
                    Text("Dev Mode", color = TextPrimary, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
            OutlinedButton(
                onClick = onOpenMyRom,
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("pick_external_myrom_button"),
            ) {
                Icon(Icons.Rounded.SdStorage, contentDescription = null, modifier = Modifier.size(18.dp), tint = CyanSecondary)
                Spacer(Modifier.width(8.dp))
                Text("Import External .myrom (Zero-Permission SAF)", color = CyanSecondary, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun MyRomHeaderCard(hdr: MyRomHeaderInfo) {
    Surface(
        shape = RoundedCornerShape(16.dp),
        color = SlateSurfaceHigh,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(16.dp)),
    ) {
        Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = "MYROM1 Header (64 bytes)",
                    color = EmeraldPrimary,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Bold,
                    fontFamily = FontFamily.Monospace,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                Spacer(Modifier.width(8.dp))
                Text(
                    text = "v${hdr.version} · ${hdr.entryCount} assets",
                    color = TextSecondary,
                    fontSize = 11.sp,
                    fontFamily = FontFamily.Monospace,
                    maxLines = 1,
                )
            }
            FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(16.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                MetricCol("TOC Offset", "${hdr.tocOffset} B")
                MetricCol("TOC Size", "${hdr.tocSize} B")
                MetricCol("Data Start", "${hdr.dataOffset} B")
                MetricCol("Total", "${hdr.romSize} B")
            }
        }
    }
}

@Composable
private fun MetricCol(label: String, value: String) {
    Column {
        Text(label, color = TextMuted, fontSize = 10.sp)
        Text(value, color = TextPrimary, fontSize = 12.sp, fontFamily = FontFamily.Monospace, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
private fun TocEntryRow(entry: MyRomTocEntry) {
    Surface(
        shape = RoundedCornerShape(12.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder.copy(alpha = 0.7f), RoundedCornerShape(12.dp)),
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Surface(
                shape = RoundedCornerShape(6.dp),
                color = CyanSecondary.copy(alpha = 0.14f),
            ) {
                Text(
                    text = entry.typeLabel,
                    color = CyanSecondary,
                    fontSize = 10.sp,
                    fontWeight = FontWeight.Bold,
                    fontFamily = FontFamily.Monospace,
                    modifier = Modifier.padding(horizontal = 6.dp, vertical = 3.dp),
                )
            }
            Column(modifier = Modifier.weight(1f)) {
                Text(entry.path, color = TextPrimary, fontSize = 12.sp, fontFamily = FontFamily.Monospace)
                Text(
                    text = "offset=${entry.offset} · ${entry.compressedSize}B · ${entry.compressionLabel}",
                    color = TextMuted,
                    fontSize = 10.sp,
                    fontFamily = FontFamily.Monospace,
                )
            }
        }
    }
}

@Composable
private fun PipelineOverviewCard() {
    Surface(
        shape = RoundedCornerShape(18.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Icon(Icons.Rounded.Tune, contentDescription = null, tint = EmeraldPrimary, modifier = Modifier.size(18.dp))
                Text("3-Pass GLES 3.0 Pipeline (PowerVR GE8320)", color = TextPrimary, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
            }
            PipelineStep("PASS 1", "Main FBO (960×540 dynamic)", "Sprite Batcher + glDrawElementsInstanced + glInvalidateFramebuffer(depth/stencil)", EmeraldPrimary)
            PipelineStep("PASS 2", "Light FBO (1/4 res · 240×135)", "Additive 2D/3D glow pass minimizing tile fillrate pressure", AmberTertiary)
            PipelineStep("PASS 3", "Screen Pass (Surface Res)", "Fullscreen triangle + lightweight CAS sharpening + 2D strip Color LUT", CyanSecondary)
        }
    }
}

@Composable
private fun PipelineStep(tag: String, title: String, detail: String, color: Color) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(SlateSurfaceHigh)
            .padding(12.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp),
        verticalAlignment = Alignment.Top,
    ) {
        Text(tag, color = color, fontSize = 10.sp, fontWeight = FontWeight.Bold, fontFamily = FontFamily.Monospace)
        Column {
            Text(title, color = TextPrimary, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
            Text(detail, color = TextSecondary, fontSize = 11.sp, lineHeight = 16.sp)
        }
    }
}

@Composable
private fun LuaApiSurfaceCard() {
    val modules = listOf(
        "gfx" to "load_texture, create_instanced_mesh, update_instance_buffer (FFI), draw_instanced, create_shader, set_uniform_*, create_fbo, set_lut",
        "input" to "is_button_down, get_left_stick, get_touch + rom.json virtual pad & KeyEvent gamepad",
        "audio" to "play_bgm (miniaudio offset stream), stop_bgm, load_sfx, play_sfx",
        "sys" to "save_json / load_json per rom_id, vibrate, get_fps, get_memory_kb",
        "net" to "http_get / http_post async callback routed via JNI to Kotlin OkHttp",
    )
    Surface(
        shape = RoundedCornerShape(18.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Icon(Icons.Rounded.Memory, contentDescription = null, tint = CyanSecondary, modifier = Modifier.size(18.dp))
                Text("LuaJIT 2.1 + FFI API Modules", color = TextPrimary, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
            }
            modules.forEach { (name, desc) ->
                Column(modifier = Modifier.padding(vertical = 2.dp)) {
                    Text("$name.*", color = EmeraldPrimary, fontSize = 12.sp, fontWeight = FontWeight.Bold, fontFamily = FontFamily.Monospace)
                    Text(desc, color = TextSecondary, fontSize = 11.sp, lineHeight = 16.sp)
                }
            }
        }
    }
}

@Composable
private fun NativeDepsCard() {
    Surface(
        shape = RoundedCornerShape(18.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text("CI/CD Third-Party Drop-ins", color = TextPrimary, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
            val lines = listOf(
                "third_party/luajit/arm64-v8a/libluajit.a (GC64)",
                "third_party/cgltf/cgltf.h (.glb/.gltf)",
                "third_party/miniaudio/miniaudio.h (offset stream)",
                "third_party/stb/stb_image.h (PNG/JPG)",
                "third_party/lz4/{lz4.h, lz4.c} (per-asset decode)",
                "gfx/ktx_loader.cpp (built-in ETC2 & ASTC LDR)",
            )
            lines.forEach {
                Text("• $it", color = TextSecondary, fontSize = 11.sp, fontFamily = FontFamily.Monospace)
            }
        }
    }
}

@Composable
private fun IntegrationContractCard(context: Context) {
    val snippet = """
        // Launch from any Vendor Launcher / File Picker / Store UI
        val intent = GamePlayerActivity.createIntent(
            context = this,
            romPath = "/path/to/game.myrom", // or raw folder
            isDevMode = false
        )
        startActivity(intent)
    """.trimIndent()

    Surface(
        shape = RoundedCornerShape(18.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("Vendor Integration Contract", color = TextPrimary, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                IconButton(
                    onClick = {
                        val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                        cm.setPrimaryClip(ClipData.newPlainText("Engine Snippet", snippet))
                        Toast.makeText(context, "Snippet copied", Toast.LENGTH_SHORT).show()
                    },
                    modifier = Modifier.testTag("copy_snippet_button"),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.ContentCopy,
                        contentDescription = stringResource(R.string.cd_copy_snippet),
                        tint = EmeraldPrimary,
                        modifier = Modifier.size(18.dp),
                    )
                }
            }
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(12.dp))
                    .background(Color(0xFF060A0E))
                    .border(1.dp, SlateBorder, RoundedCornerShape(12.dp))
                    .padding(12.dp),
            ) {
                Text(
                    text = snippet,
                    color = EmeraldPrimary,
                    fontSize = 11.sp,
                    fontFamily = FontFamily.Monospace,
                    lineHeight = 16.sp,
                )
            }
            Text(
                text = "All native compilation flags live in app/src/main/cpp/CMakeLists.txt. Pass -PenableNativeBuild=true in CI/CD when NDK, CMake 3.22.1, and libluajit.a are present.",
                color = TextSecondary,
                fontSize = 11.sp,
                lineHeight = 16.sp,
            )
        }
    }
}

@Composable
private fun ProjectTreeCard() {
    val tree = """
        app/src/main/
        ├── java/com/vendor/myapp/
        │   ├── EngineBridge.kt           (Single JNI bridge)
        │   ├── GamePlayerActivity.kt     (Isolated player)
        │   ├── VirtualGamepadOverlay.kt  (rom.json controls)
        │   ├── MyRomInspector.kt         (64B header + TOC)
        │   ├── NetBridge.kt              (OkHttp async)
        │   └── RomModels.kt
        └── cpp/
            ├── CMakeLists.txt            (C++20 arm64-v8a)
            ├── THIRD_PARTY_SETUP.md
            ├── core/{myrom_vfs, engine_core, rom_manifest}
            ├── gfx/{gl_renderer, shaders, ktx_loader, gltf_loader}
            ├── audio/audio_engine.{h,cpp}
            ├── script/luajit_bridge.{h,cpp}
            └── jni/jni_bridge.cpp
    """.trimIndent()

    Surface(
        shape = RoundedCornerShape(18.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Project Architecture Tree", color = TextPrimary, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
            Text(
                text = tree,
                color = TextSecondary,
                fontSize = 11.sp,
                fontFamily = FontFamily.Monospace,
                lineHeight = 16.sp,
            )
        }
    }
}
