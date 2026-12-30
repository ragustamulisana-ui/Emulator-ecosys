package com.example

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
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
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Code
import androidx.compose.material.icons.rounded.ContentCopy
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material.icons.rounded.DeleteSweep
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.Speed
import androidx.compose.material.icons.rounded.SportsEsports
import androidx.compose.material.icons.rounded.Storage
import androidx.compose.material.icons.rounded.Vibration
import androidx.compose.material.icons.outlined.Code
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.SportsEsports
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.NavigationRail
import androidx.compose.material3.NavigationRailItem
import androidx.compose.material3.NavigationRailItemDefaults
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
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
import androidx.compose.ui.geometry.Offset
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
import com.example.ui.theme.EmeraldContainer
import com.example.ui.theme.EmeraldOnPrimary
import com.example.ui.theme.EmeraldPrimary
import com.example.ui.theme.MyApplicationTheme
import com.example.ui.theme.ObsidianBg
import com.example.ui.theme.RoseError
import com.example.ui.theme.SlateBorder
import com.example.ui.theme.SlateSurface
import com.example.ui.theme.SlateSurfaceHigh
import com.example.ui.theme.TextMuted
import com.example.ui.theme.TextPrimary
import com.example.ui.theme.TextSecondary
import com.vendor.myapp.EngineBridge
import com.vendor.myapp.EngineSettings
import com.vendor.myapp.GamePlayerActivity
import com.vendor.myapp.MyRomHeaderInfo
import com.vendor.myapp.MyRomInspector
import com.vendor.myapp.MyRomTocEntry
import com.vendor.myapp.RomLibraryStore
import com.vendor.myapp.SavedRomItem
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import kotlin.math.abs

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            MyApplicationTheme {
                ConsoleLauncherScreen()
            }
        }
    }
}

private enum class ConsoleTab(
    val labelRes: Int,
    val activeIcon: ImageVector,
    val inactiveIcon: ImageVector,
) {
    GAMES(R.string.tab_games, Icons.Rounded.SportsEsports, Icons.Outlined.SportsEsports),
    DEV(R.string.tab_dev, Icons.Rounded.Code, Icons.Outlined.Code),
    SETTINGS(R.string.tab_settings, Icons.Rounded.Settings, Icons.Outlined.Settings),
}

@Composable
private fun ConsoleLauncherScreen() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var selectedTab by remember { mutableIntStateOf(0) }

    var romList by remember { mutableStateOf<List<SavedRomItem>>(emptyList()) }
    var settings by remember { mutableStateOf(RomLibraryStore.loadSettings(context)) }
    var sampleDevDir by remember { mutableStateOf<File?>(null) }
    var inspectedRom by remember { mutableStateOf<Pair<SavedRomItem, MyRomHeaderInfo>?>(null) }
    var devHeader by remember { mutableStateOf<MyRomHeaderInfo?>(null) }
    var isImporting by remember { mutableStateOf(false) }

    fun seedDemoLibrary(forceRestore: Boolean = false) {
        scope.launch {
            val loaded = withContext(Dispatchers.IO) {
                val devDir = MyRomInspector.ensureSampleDevProject(context)
                val demoFile = File(context.filesDir, "roms/grassfield_demo.myrom")
                if (forceRestore || !demoFile.exists()) {
                    MyRomInspector.packDirectoryToMyRom(devDir, demoFile, "grassfield_demo")
                }
                val saved = RomLibraryStore.loadRoms(context).toMutableList()
                if (forceRestore || saved.isEmpty()) {
                    val hdr = MyRomInspector.inspect(demoFile).getOrNull()
                    if (hdr != null && saved.none { it.path == demoFile.absolutePath }) {
                        val meta = MyRomInspector.readManifestMeta(demoFile, hdr)
                        saved.add(
                            0,
                            SavedRomItem(
                                id = meta?.romId ?: "grassfield_demo",
                                title = meta?.title ?: "Instanced Grass Demo",
                                romId = meta?.romId ?: "grassfield_demo",
                                path = demoFile.absolutePath,
                                isDevMode = false,
                                sizeBytes = demoFile.length(),
                                entryCount = hdr.entryCount,
                                resolution = meta?.resolution ?: "960x540",
                            ),
                        )
                    }
                    if (saved.none { it.path == devDir.absolutePath }) {
                        val devMeta = MyRomInspector.readManifestMeta(devDir)
                        saved.add(
                            SavedRomItem(
                                id = "dev_grassfield_demo",
                                title = "${devMeta?.title ?: "Grass Demo"} (Dev)",
                                romId = devMeta?.romId ?: "grassfield_demo",
                                path = devDir.absolutePath,
                                isDevMode = true,
                                sizeBytes = devDir.walkTopDown().filter { it.isFile }.sumOf { it.length() },
                                entryCount = devDir.walkTopDown().count { it.isFile },
                                resolution = devMeta?.resolution ?: "960x540",
                            ),
                        )
                    }
                    RomLibraryStore.saveRoms(context, saved)
                }
                val firstPacked = saved.firstOrNull { !it.isDevMode }?.let { File(it.path) } ?: demoFile
                Triple(devDir, saved.sortedByDescending { maxOf(it.lastPlayedMs, it.addedAtMs) }, MyRomInspector.inspect(firstPacked).getOrNull())
            }
            sampleDevDir = loaded.first
            romList = loaded.second
            devHeader = loaded.third
            if (forceRestore) {
                Toast.makeText(context, "Demo ROM berhasil dipulihkan", Toast.LENGTH_SHORT).show()
            }
        }
    }

    LaunchedEffect(Unit) { seedDemoLibrary(false) }

    fun launchRom(item: SavedRomItem) {
        romList = RomLibraryStore.markPlayed(context, item.path)
        context.startActivity(GamePlayerActivity.createIntent(context, item.path, item.isDevMode))
    }

    // SAF zero-permission picker: copies .myrom into private filesDir/roms/ so it stays in the library
    val pickRomLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            isImporting = true
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val displayName = queryDisplayName(context, uri)
                        ?.replace(Regex("[^a-zA-Z0-9._-]"), "_")
                        ?.ifBlank { "game_${System.currentTimeMillis()}.myrom" }
                        ?: "game_${System.currentTimeMillis()}.myrom"
                    val targetName = if (displayName.endsWith(".myrom", ignoreCase = true)) displayName else "$displayName.myrom"
                    val romsDir = File(context.filesDir, "roms").apply { mkdirs() }
                    val tempFile = File(context.cacheDir, "verify_import.myrom")
                    context.contentResolver.openInputStream(uri)?.use { input ->
                        tempFile.outputStream().use { out -> input.copyTo(out) }
                    } ?: error("Tidak bisa membuka file terpilih")
                    val hdr = MyRomInspector.inspect(tempFile).getOrThrow()
                    val destFile = File(romsDir, targetName)
                    tempFile.copyTo(destFile, overwrite = true)
                    tempFile.delete()
                    val meta = MyRomInspector.readManifestMeta(destFile, hdr)
                    val item = SavedRomItem(
                        id = meta?.romId ?: destFile.nameWithoutExtension,
                        title = meta?.title ?: destFile.nameWithoutExtension,
                        romId = meta?.romId ?: destFile.nameWithoutExtension,
                        path = destFile.absolutePath,
                        isDevMode = false,
                        sizeBytes = destFile.length(),
                        entryCount = hdr.entryCount,
                        resolution = meta?.resolution ?: "960x540",
                    )
                    item to hdr
                }
            }
            isImporting = false
            result.onSuccess { (item, hdr) ->
                romList = RomLibraryStore.upsertRom(context, item)
                devHeader = hdr
                Toast.makeText(context, "Ditambahkan: ${item.title}", Toast.LENGTH_SHORT).show()
            }.onFailure { err ->
                Toast.makeText(context, "File tidak valid: ${err.message}", Toast.LENGTH_LONG).show()
            }
        }
    }

    BoxWithConstraints(
        modifier = Modifier
            .fillMaxSize()
            .background(
                Brush.radialGradient(
                    colors = listOf(Color(0xFF122C33), ObsidianBg, Color(0xFF060A0E)),
                    center = Offset(200f, 100f),
                    radius = 1200f,
                )
            )
    ) {
        val useRail = maxWidth >= 700.dp

        if (useRail) {
            Row(
                modifier = Modifier
                    .fillMaxSize()
                    .windowInsetsPadding(WindowInsets.safeDrawing)
            ) {
                NavigationRail(
                    containerColor = SlateSurface.copy(alpha = 0.92f),
                    header = {
                        Image(
                            painter = painterResource(R.drawable.myrom_engine_icon_1798584915378),
                            contentDescription = stringResource(R.string.cd_engine_icon),
                            contentScale = ContentScale.Crop,
                            modifier = Modifier
                                .padding(top = 8.dp, bottom = 12.dp)
                                .size(42.dp)
                                .clip(RoundedCornerShape(12.dp))
                                .border(1.dp, EmeraldPrimary.copy(alpha = 0.45f), RoundedCornerShape(12.dp)),
                        )
                    },
                ) {
                    ConsoleTab.entries.forEachIndexed { idx, tab ->
                        val selected = selectedTab == idx
                        NavigationRailItem(
                            selected = selected,
                            onClick = { selectedTab = idx },
                            icon = {
                                Icon(
                                    imageVector = if (selected) tab.activeIcon else tab.inactiveIcon,
                                    contentDescription = stringResource(tab.labelRes),
                                )
                            },
                            label = { Text(stringResource(tab.labelRes), fontSize = 11.sp, maxLines = 1) },
                            colors = NavigationRailItemDefaults.colors(
                                selectedIconColor = EmeraldPrimary,
                                selectedTextColor = EmeraldPrimary,
                                indicatorColor = EmeraldContainer,
                                unselectedIconColor = TextSecondary,
                                unselectedTextColor = TextSecondary,
                            ),
                            modifier = Modifier.testTag("tab_${tab.name.lowercase()}"),
                        )
                    }
                }

                Box(modifier = Modifier.weight(1f).fillMaxHeight()) {
                    ConsoleTabBody(
                        selectedTab = ConsoleTab.entries[selectedTab],
                        romList = romList,
                        settings = settings,
                        sampleDevDir = sampleDevDir,
                        devHeader = devHeader,
                        isImporting = isImporting,
                        onAddRom = { pickRomLauncher.launch(arrayOf("*/*")) },
                        onLaunchRom = ::launchRom,
                        onInspectRom = { item ->
                            if (!item.isDevMode) {
                                MyRomInspector.inspect(File(item.path)).onSuccess { hdr ->
                                    inspectedRom = item to hdr
                                    devHeader = hdr
                                }
                            } else {
                                Toast.makeText(context, "Folder Dev Mode: ${item.path}", Toast.LENGTH_SHORT).show()
                            }
                        },
                        onRemoveRom = { item ->
                            romList = RomLibraryStore.removeRom(context, item, deleteFile = !item.isDevMode)
                        },
                        onUpdateSettings = { updated ->
                            settings = updated
                            RomLibraryStore.saveSettings(context, updated)
                        },
                        onRestoreDemo = { seedDemoLibrary(true) },
                        onClearCache = {
                            context.cacheDir.deleteRecursively()
                            Toast.makeText(context, "Cache dibersihkan", Toast.LENGTH_SHORT).show()
                        },
                    )
                }
            }
        } else {
            Scaffold(
                modifier = Modifier.fillMaxSize(),
                containerColor = Color.Transparent,
                contentWindowInsets = WindowInsets.safeDrawing,
                floatingActionButton = {
                    if (ConsoleTab.entries[selectedTab] == ConsoleTab.GAMES) {
                        FloatingActionButton(
                            onClick = { pickRomLauncher.launch(arrayOf("*/*")) },
                            containerColor = EmeraldPrimary,
                            contentColor = EmeraldOnPrimary,
                            shape = RoundedCornerShape(16.dp),
                            modifier = Modifier.testTag("fab_add_rom"),
                        ) {
                            Icon(Icons.Rounded.Add, contentDescription = stringResource(R.string.cd_add_rom))
                        }
                    }
                },
                bottomBar = {
                    NavigationBar(
                        containerColor = SlateSurface.copy(alpha = 0.96f),
                        tonalElevation = 0.dp,
                    ) {
                        ConsoleTab.entries.forEachIndexed { idx, tab ->
                            val selected = selectedTab == idx
                            NavigationBarItem(
                                selected = selected,
                                onClick = { selectedTab = idx },
                                icon = {
                                    Icon(
                                        imageVector = if (selected) tab.activeIcon else tab.inactiveIcon,
                                        contentDescription = stringResource(tab.labelRes),
                                    )
                                },
                                label = { Text(stringResource(tab.labelRes), fontSize = 12.sp, maxLines = 1) },
                                colors = NavigationBarItemDefaults.colors(
                                    selectedIconColor = EmeraldPrimary,
                                    selectedTextColor = EmeraldPrimary,
                                    indicatorColor = EmeraldContainer,
                                    unselectedIconColor = TextSecondary,
                                    unselectedTextColor = TextSecondary,
                                ),
                                modifier = Modifier.testTag("tab_${tab.name.lowercase()}"),
                            )
                        }
                    }
                },
            ) { innerPadding ->
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(innerPadding)
                ) {
                    ConsoleTabBody(
                        selectedTab = ConsoleTab.entries[selectedTab],
                        romList = romList,
                        settings = settings,
                        sampleDevDir = sampleDevDir,
                        devHeader = devHeader,
                        isImporting = isImporting,
                        onAddRom = { pickRomLauncher.launch(arrayOf("*/*")) },
                        onLaunchRom = ::launchRom,
                        onInspectRom = { item ->
                            if (!item.isDevMode) {
                                MyRomInspector.inspect(File(item.path)).onSuccess { hdr ->
                                    inspectedRom = item to hdr
                                    devHeader = hdr
                                }
                            } else {
                                Toast.makeText(context, "Folder Dev Mode: ${item.path}", Toast.LENGTH_SHORT).show()
                            }
                        },
                        onRemoveRom = { item ->
                            romList = RomLibraryStore.removeRom(context, item, deleteFile = !item.isDevMode)
                        },
                        onUpdateSettings = { updated ->
                            settings = updated
                            RomLibraryStore.saveSettings(context, updated)
                        },
                        onRestoreDemo = { seedDemoLibrary(true) },
                        onClearCache = {
                            context.cacheDir.deleteRecursively()
                            Toast.makeText(context, "Cache dibersihkan", Toast.LENGTH_SHORT).show()
                        },
                    )
                }
            }
        }
    }

    inspectedRom?.let { (item, hdr) ->
        RomInspectDialog(
            item = item,
            header = hdr,
            onDismiss = { inspectedRom = null },
            onPlay = {
                inspectedRom = null
                launchRom(item)
            },
        )
    }
}

@Composable
private fun ConsoleTabBody(
    selectedTab: ConsoleTab,
    romList: List<SavedRomItem>,
    settings: EngineSettings,
    sampleDevDir: File?,
    devHeader: MyRomHeaderInfo?,
    isImporting: Boolean,
    onAddRom: () -> Unit,
    onLaunchRom: (SavedRomItem) -> Unit,
    onInspectRom: (SavedRomItem) -> Unit,
    onRemoveRom: (SavedRomItem) -> Unit,
    onUpdateSettings: (EngineSettings) -> Unit,
    onRestoreDemo: () -> Unit,
    onClearCache: () -> Unit,
) {
    when (selectedTab) {
        ConsoleTab.GAMES -> GamesLibraryTab(
            romList = romList,
            isImporting = isImporting,
            onAddRom = onAddRom,
            onLaunchRom = onLaunchRom,
            onInspectRom = onInspectRom,
            onRemoveRom = onRemoveRom,
            onRestoreDemo = onRestoreDemo,
        )

        ConsoleTab.DEV -> DevToolsTab(
            sampleDevDir = sampleDevDir,
            devHeader = devHeader,
            onAddRom = onAddRom,
            onLaunchDev = {
                sampleDevDir?.let { d ->
                    onLaunchRom(
                        SavedRomItem(
                            id = "dev_grassfield_demo",
                            title = "Instanced Grass Demo (Dev)",
                            romId = "grassfield_demo",
                            path = d.absolutePath,
                            isDevMode = true,
                            sizeBytes = 0L,
                            entryCount = 0,
                            resolution = "960x540",
                        )
                    )
                }
            },
        )

        ConsoleTab.SETTINGS -> SettingsTab(
            settings = settings,
            romList = romList,
            onUpdateSettings = onUpdateSettings,
            onRestoreDemo = onRestoreDemo,
            onClearCache = onClearCache,
        )
    }
}

@Composable
private fun GamesLibraryTab(
    romList: List<SavedRomItem>,
    isImporting: Boolean,
    onAddRom: () -> Unit,
    onLaunchRom: (SavedRomItem) -> Unit,
    onInspectRom: (SavedRomItem) -> Unit,
    onRemoveRom: (SavedRomItem) -> Unit,
    onRestoreDemo: () -> Unit,
) {
    val featured = romList.firstOrNull()

    LazyVerticalGrid(
        columns = GridCells.Adaptive(minSize = 156.dp),
        modifier = Modifier.fillMaxSize(),
        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 92.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        // Minimal PSP-style top header bar
        item(span = { GridItemSpan(maxLineSpan) }) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    Image(
                        painter = painterResource(R.drawable.myrom_engine_icon_1798584915378),
                        contentDescription = stringResource(R.string.cd_engine_icon),
                        contentScale = ContentScale.Crop,
                        modifier = Modifier
                            .size(38.dp)
                            .clip(RoundedCornerShape(10.dp))
                            .border(1.dp, EmeraldPrimary.copy(alpha = 0.4f), RoundedCornerShape(10.dp)),
                    )
                    Column {
                        Text(
                            text = stringResource(R.string.app_name),
                            color = TextPrimary,
                            fontSize = 19.sp,
                            fontWeight = FontWeight.Bold,
                            maxLines = 1,
                        )
                        Text(
                            text = if (isImporting) "Mengimpor .myrom..." else "${romList.size} game tersedia",
                            color = if (isImporting) EmeraldPrimary else TextSecondary,
                            fontSize = 12.sp,
                            maxLines = 1,
                        )
                    }
                }
                OutlinedButton(
                    onClick = onAddRom,
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
                    modifier = Modifier
                        .height(48.dp)
                        .testTag("pick_external_myrom_button"),
                ) {
                    Icon(Icons.Rounded.Add, contentDescription = null, tint = EmeraldPrimary, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(4.dp))
                    Text("Tambah", color = EmeraldPrimary, fontSize = 12.sp, maxLines = 1)
                }
            }
        }

        // Featured Last Played Banner (PSP/PPSSPP vibe)
        if (featured != null) {
            item(span = { GridItemSpan(maxLineSpan) }) {
                FeaturedRomBanner(
                    item = featured,
                    onPlay = { onLaunchRom(featured) },
                )
            }
        }

        // Section label
        item(span = { GridItemSpan(maxLineSpan) }) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                Text(
                    text = "Daftar ROM",
                    color = TextPrimary,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Surface(
                    shape = CircleShape,
                    color = if (EngineBridge.isNativeLoaded) EmeraldPrimary.copy(alpha = 0.14f) else AmberTertiary.copy(alpha = 0.14f),
                ) {
                    Text(
                        text = if (EngineBridge.isNativeLoaded) "ENGINE READY" else "PREVIEW",
                        color = if (EngineBridge.isNativeLoaded) EmeraldPrimary else AmberTertiary,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.Bold,
                        fontFamily = FontFamily.Monospace,
                        modifier = Modifier.padding(horizontal = 9.dp, vertical = 4.dp),
                    )
                }
            }
        }

        if (romList.isEmpty()) {
            item(span = { GridItemSpan(maxLineSpan) }) {
                EmptyLibraryCard(onAddRom = onAddRom, onRestoreDemo = onRestoreDemo)
            }
        } else {
            items(romList, key = { it.path }) { item ->
                RomCartridgeTile(
                    item = item,
                    onPlay = { onLaunchRom(item) },
                    onInspect = { onInspectRom(item) },
                    onRemove = { onRemoveRom(item) },
                )
            }
        }
    }
}

@Composable
private fun FeaturedRomBanner(item: SavedRomItem, onPlay: () -> Unit) {
    val palette = romPaletteFor(item.romId.ifBlank { item.title })
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(22.dp))
            .background(
                Brush.linearGradient(listOf(palette.first, palette.second, SlateSurfaceHigh))
            )
            .border(1.dp, EmeraldPrimary.copy(alpha = 0.35f), RoundedCornerShape(22.dp))
            .clickable(onClick = onPlay)
            .testTag("featured_rom_banner")
    ) {
        // Subtle geometric console decoration
        Canvas(modifier = Modifier.matchParentSize()) {
            drawCircle(
                color = Color.White.copy(alpha = 0.06f),
                radius = size.height * 0.85f,
                center = Offset(size.width * 0.92f, size.height * 0.18f),
            )
            drawCircle(
                color = Color.White.copy(alpha = 0.04f),
                radius = size.height * 0.45f,
                center = Offset(size.width * 0.78f, size.height * 0.95f),
            )
        }

        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(18.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Surface(
                    shape = RoundedCornerShape(6.dp),
                    color = Color.Black.copy(alpha = 0.32f),
                ) {
                    Text(
                        text = if (item.isDevMode) "DEV MODE · TERAKHIR" else "MYROM1 · TERAKHIR",
                        color = if (item.isDevMode) AmberTertiary else EmeraldPrimary,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.Bold,
                        fontFamily = FontFamily.Monospace,
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                    )
                }
                Text(
                    text = item.title,
                    color = Color.White,
                    fontSize = 20.sp,
                    fontWeight = FontWeight.Bold,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(
                    text = "${item.resolution} · ${item.entryCount} aset · ${formatBytes(item.sizeBytes)}",
                    color = Color.White.copy(alpha = 0.82f),
                    fontSize = 11.sp,
                    fontFamily = FontFamily.Monospace,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            Button(
                onClick = onPlay,
                colors = ButtonDefaults.buttonColors(containerColor = EmeraldPrimary, contentColor = EmeraldOnPrimary),
                shape = RoundedCornerShape(14.dp),
                contentPadding = PaddingValues(horizontal = 16.dp, vertical = 12.dp),
                modifier = Modifier.testTag("launch_myrom_button"),
            ) {
                Icon(Icons.Rounded.PlayArrow, contentDescription = null, modifier = Modifier.size(20.dp))
                Spacer(Modifier.width(4.dp))
                Text("MAIN", fontWeight = FontWeight.ExtraBold, fontSize = 13.sp, maxLines = 1)
            }
        }
    }
}

@Composable
private fun RomCartridgeTile(
    item: SavedRomItem,
    onPlay: () -> Unit,
    onInspect: () -> Unit,
    onRemove: () -> Unit,
) {
    val palette = romPaletteFor(item.romId.ifBlank { item.title })
    var menuExpanded by remember { mutableStateOf(false) }

    Surface(
        shape = RoundedCornerShape(16.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(16.dp))
            .clip(RoundedCornerShape(16.dp))
            .clickable(onClick = onPlay)
            .testTag("rom_tile_${item.id.lowercase().take(16)}"),
    ) {
        Column {
            // Stylized handheld cover artwork
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .aspectRatio(16f / 10f)
                    .background(Brush.linearGradient(listOf(palette.first, palette.second))),
            ) {
                Canvas(modifier = Modifier.fillMaxSize()) {
                    drawCircle(
                        color = Color.White.copy(alpha = 0.08f),
                        radius = size.minDimension * 0.65f,
                        center = Offset(size.width * 0.85f, size.height * 0.25f),
                    )
                }
                Text(
                    text = item.title.take(2).uppercase(),
                    color = Color.White.copy(alpha = 0.26f),
                    fontSize = 38.sp,
                    fontWeight = FontWeight.Black,
                    fontFamily = FontFamily.Monospace,
                    modifier = Modifier.align(Alignment.Center),
                )
                Surface(
                    shape = RoundedCornerShape(6.dp),
                    color = Color.Black.copy(alpha = 0.45f),
                    modifier = Modifier
                        .align(Alignment.TopStart)
                        .padding(8.dp),
                ) {
                    Text(
                        text = if (item.isDevMode) "DEV" else "ROM",
                        color = if (item.isDevMode) AmberTertiary else EmeraldPrimary,
                        fontSize = 9.sp,
                        fontWeight = FontWeight.Bold,
                        fontFamily = FontFamily.Monospace,
                        modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp),
                    )
                }
                Box(
                    modifier = Modifier
                        .align(Alignment.BottomEnd)
                        .padding(8.dp)
                        .size(30.dp)
                        .clip(CircleShape)
                        .background(Color.Black.copy(alpha = 0.5f)),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(
                        imageVector = Icons.Rounded.PlayArrow,
                        contentDescription = stringResource(R.string.cd_launch_rom),
                        tint = EmeraldPrimary,
                        modifier = Modifier.size(18.dp),
                    )
                }
            }

            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(start = 10.dp, top = 8.dp, bottom = 8.dp, end = 0.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = item.title,
                        color = TextPrimary,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = "${item.resolution} · ${formatBytes(item.sizeBytes)}",
                        color = TextMuted,
                        fontSize = 10.sp,
                        fontFamily = FontFamily.Monospace,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                Box {
                    IconButton(onClick = { menuExpanded = true }) {
                        Icon(
                            imageVector = Icons.Rounded.MoreVert,
                            contentDescription = stringResource(R.string.cd_rom_options),
                            tint = TextSecondary,
                            modifier = Modifier.size(18.dp),
                        )
                    }
                    DropdownMenu(
                        expanded = menuExpanded,
                        onDismissRequest = { menuExpanded = false },
                    ) {
                        DropdownMenuItem(
                            text = { Text("Mainkan") },
                            leadingIcon = { Icon(Icons.Rounded.PlayArrow, null) },
                            onClick = {
                                menuExpanded = false
                                onPlay()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text("Info & Aset") },
                            leadingIcon = { Icon(Icons.Rounded.Info, null) },
                            onClick = {
                                menuExpanded = false
                                onInspect()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text("Hapus", color = RoseError) },
                            leadingIcon = { Icon(Icons.Rounded.DeleteOutline, null, tint = RoseError) },
                            onClick = {
                                menuExpanded = false
                                onRemove()
                            },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun EmptyLibraryCard(onAddRom: () -> Unit, onRestoreDemo: () -> Unit) {
    Surface(
        shape = RoundedCornerShape(18.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(
            modifier = Modifier.padding(24.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Icon(
                imageVector = Icons.Rounded.SportsEsports,
                contentDescription = null,
                tint = EmeraldPrimary,
                modifier = Modifier.size(44.dp),
            )
            Text("Daftar ROM masih kosong", color = TextPrimary, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
            Text(
                "Tambahkan file .myrom dari penyimpanan HP atau pulihkan demo bawaan.",
                color = TextSecondary,
                fontSize = 12.sp,
            )
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Button(onClick = onAddRom, colors = ButtonDefaults.buttonColors(containerColor = EmeraldPrimary)) {
                    Text("Tambah .myrom", color = EmeraldOnPrimary, fontWeight = FontWeight.Bold)
                }
                OutlinedButton(onClick = onRestoreDemo) {
                    Text("Demo Bawaan", color = TextPrimary)
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DevToolsTab(
    sampleDevDir: File?,
    devHeader: MyRomHeaderInfo?,
    onAddRom: () -> Unit,
    onLaunchDev: () -> Unit,
) {
    val context = LocalContext.current
    val snippet = """
        val intent = GamePlayerActivity.createIntent(
            context = this,
            romPath = "/path/to/game.myrom",
            isDevMode = false
        )
        startActivity(intent)
    """.trimIndent()

    LazyColumn(
        modifier = Modifier.fillMaxSize(),
        contentPadding = PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        item {
            Text("Developer Tools", color = TextPrimary, fontSize = 20.sp, fontWeight = FontWeight.Bold)
            Text("Jalankan folder mentah, inspeksi TOC MYROM1, dan integrasi vendor.", color = TextSecondary, fontSize = 12.sp)
        }
        item {
            Surface(
                shape = RoundedCornerShape(18.dp),
                color = SlateSurface,
                modifier = Modifier
                    .fillMaxWidth()
                    .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
            ) {
                Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Text("Mode Pengembang", color = TextPrimary, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                    Text(
                        "Jalankan proyek mentah (main.lua + rom.json) dengan reload cepat dan overlay error Lua di layar tanpa Force Close.",
                        color = TextSecondary,
                        fontSize = 12.sp,
                    )
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Button(
                            onClick = onLaunchDev,
                            enabled = sampleDevDir != null,
                            colors = ButtonDefaults.buttonColors(containerColor = AmberTertiary),
                            modifier = Modifier
                                .weight(1f)
                                .testTag("launch_dev_button"),
                        ) {
                            Icon(Icons.Rounded.FolderOpen, null, tint = Color(0xFF1F1600), modifier = Modifier.size(18.dp))
                            Spacer(Modifier.width(6.dp))
                            Text("Buka Dev Mode", color = Color(0xFF1F1600), fontWeight = FontWeight.Bold, maxLines = 1)
                        }
                        OutlinedButton(onClick = onAddRom, modifier = Modifier.weight(1f)) {
                            Icon(Icons.Rounded.Add, null, tint = CyanSecondary, modifier = Modifier.size(18.dp))
                            Spacer(Modifier.width(4.dp))
                            Text("Tes .myrom", color = CyanSecondary, maxLines = 1)
                        }
                    }
                }
            }
        }

        if (devHeader != null) {
            item {
                Surface(
                    shape = RoundedCornerShape(16.dp),
                    color = SlateSurfaceHigh,
                    modifier = Modifier
                        .fillMaxWidth()
                        .border(1.dp, SlateBorder, RoundedCornerShape(16.dp)),
                ) {
                    Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Text(
                            text = "Inspektor MYROM1 · ${devHeader.entryCount} aset",
                            color = EmeraldPrimary,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.Bold,
                            fontFamily = FontFamily.Monospace,
                        )
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(16.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            MetricMini("Header", "64 B")
                            MetricMini("TOC", "${devHeader.tocSize} B")
                            MetricMini("Data", "${devHeader.dataOffset} B")
                            MetricMini("Total", formatBytes(devHeader.romSize))
                        }
                    }
                }
            }
            items(devHeader.entries, key = { it.path }) { entry ->
                TocRow(entry)
            }
        }

        item {
            Surface(
                shape = RoundedCornerShape(18.dp),
                color = SlateSurface,
                modifier = Modifier
                    .fillMaxWidth()
                    .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
            ) {
                Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.SpaceBetween,
                    ) {
                        Text("Integrasi Vendor Kotlin", color = TextPrimary, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
                        IconButton(
                            onClick = {
                                val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                cm.setPrimaryClip(ClipData.newPlainText("Engine Snippet", snippet))
                                Toast.makeText(context, "Kode integrasi disalin", Toast.LENGTH_SHORT).show()
                            },
                            modifier = Modifier.testTag("copy_snippet_button"),
                        ) {
                            Icon(Icons.Rounded.ContentCopy, stringResource(R.string.cd_copy_snippet), tint = EmeraldPrimary, modifier = Modifier.size(18.dp))
                        }
                    }
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(10.dp))
                            .background(Color(0xFF060A0E))
                            .padding(12.dp),
                    ) {
                        Text(snippet, color = EmeraldPrimary, fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                    }
                }
            }
        }
    }
}

@Composable
private fun SettingsTab(
    settings: EngineSettings,
    romList: List<SavedRomItem>,
    onUpdateSettings: (EngineSettings) -> Unit,
    onRestoreDemo: () -> Unit,
    onClearCache: () -> Unit,
) {
    val totalBytes = romList.filterNot { it.isDevMode }.sumOf { it.sizeBytes }

    LazyColumn(
        modifier = Modifier
            .fillMaxSize()
            .widthIn(max = 720.dp),
        contentPadding = PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        item {
            Text("Pengaturan", color = TextPrimary, fontSize = 20.sp, fontWeight = FontWeight.Bold)
            Text("Preferensi kontrol, tampilan runtime, dan pustaka ROM.", color = TextSecondary, fontSize = 12.sp)
        }

        item {
            SettingsSectionCard("Kontrol & Layar") {
                SettingToggleRow(
                    icon = Icons.Rounded.Gamepad,
                    title = "Gamepad Virtual Default",
                    subtitle = "Tampilkan tombol sentuh otomatis saat game dibuka",
                    checked = settings.showVirtualGamepad,
                    tag = "setting_gamepad_toggle",
                    onCheckedChange = { onUpdateSettings(settings.copy(showVirtualGamepad = it)) },
                )
                SettingToggleRow(
                    icon = Icons.Rounded.Speed,
                    title = "HUD FPS & Memori",
                    subtitle = "Tampilkan penghitung FPS, RAM, dan resolusi di pojok atas",
                    checked = settings.showTelemetryHud,
                    tag = "setting_hud_toggle",
                    onCheckedChange = { onUpdateSettings(settings.copy(showTelemetryHud = it)) },
                )
                SettingToggleRow(
                    icon = Icons.Rounded.Vibration,
                    title = "Getaran Haptic Tombol",
                    subtitle = "Beri getaran singkat saat menekan tombol virtual",
                    checked = settings.hapticsEnabled,
                    tag = "setting_haptics_toggle",
                    onCheckedChange = { onUpdateSettings(settings.copy(hapticsEnabled = it)) },
                )
            }
        }

        item {
            SettingsSectionCard("Penyimpanan Pustaka") {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    Icon(Icons.Rounded.Storage, null, tint = CyanSecondary, modifier = Modifier.size(22.dp))
                    Column(modifier = Modifier.weight(1f)) {
                        Text("${romList.size} Item di Pustaka", color = TextPrimary, fontSize = 14.sp, fontWeight = FontWeight.Medium)
                        Text("Ukuran arsip .myrom: ${formatBytes(totalBytes)}", color = TextSecondary, fontSize = 12.sp)
                    }
                }
                Spacer(Modifier.height(6.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    OutlinedButton(onClick = onRestoreDemo, modifier = Modifier.weight(1f)) {
                        Icon(Icons.Rounded.Refresh, null, tint = EmeraldPrimary, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp))
                        Text("Pulihkan Demo", color = EmeraldPrimary, maxLines = 1, fontSize = 12.sp)
                    }
                    OutlinedButton(onClick = onClearCache, modifier = Modifier.weight(1f)) {
                        Icon(Icons.Rounded.DeleteSweep, null, tint = AmberTertiary, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp))
                        Text("Hapus Cache", color = AmberTertiary, maxLines = 1, fontSize = 12.sp)
                    }
                }
            }
        }

        item {
            SettingsSectionCard("Tentang Engine") {
                InfoRow("Native Runtime", if (EngineBridge.isNativeLoaded) "libmyengine.so Aktif" else "Preview Mode (tanpa .so)")
                InfoRow("Arsitektur", "ARM64 (arm64-v8a) · minSdk 26")
                InfoRow("Grafis", "OpenGL ES 3.0 · 3-Pass FBO + CAS + LUT")
                InfoRow("Skrip", "LuaJIT 2.1 GC64 + FFI Instancing")
                InfoRow("Audio & Model", "miniaudio stream · cgltf GLB · KTX ETC2/ASTC")
            }
        }
    }
}

@Composable
private fun SettingsSectionCard(title: String, content: @Composable () -> Unit) {
    Surface(
        shape = RoundedCornerShape(18.dp),
        color = SlateSurface,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, SlateBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(title, color = EmeraldPrimary, fontSize = 12.sp, fontWeight = FontWeight.Bold, fontFamily = FontFamily.Monospace)
            content()
        }
    }
}

@Composable
private fun SettingToggleRow(
    icon: ImageVector,
    title: String,
    subtitle: String,
    checked: Boolean,
    tag: String,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .clickable { onCheckedChange(!checked) }
            .padding(vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Icon(icon, null, tint = if (checked) EmeraldPrimary else TextSecondary, modifier = Modifier.size(22.dp))
        Column(modifier = Modifier.weight(1f)) {
            Text(title, color = TextPrimary, fontSize = 14.sp, fontWeight = FontWeight.Medium)
            Text(subtitle, color = TextSecondary, fontSize = 11.sp, lineHeight = 15.sp)
        }
        Switch(
            checked = checked,
            onCheckedChange = onCheckedChange,
            colors = SwitchDefaults.colors(
                checkedThumbColor = EmeraldOnPrimary,
                checkedTrackColor = EmeraldPrimary,
            ),
            modifier = Modifier.testTag(tag),
        )
    }
}

@Composable
private fun InfoRow(label: String, value: String) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, color = TextSecondary, fontSize = 12.sp)
        Text(value, color = TextPrimary, fontSize = 12.sp, fontFamily = FontFamily.Monospace, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun MetricMini(label: String, value: String) {
    Column {
        Text(label, color = TextMuted, fontSize = 10.sp)
        Text(value, color = TextPrimary, fontSize = 12.sp, fontFamily = FontFamily.Monospace, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
private fun TocRow(entry: MyRomTocEntry) {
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
            Surface(shape = RoundedCornerShape(6.dp), color = CyanSecondary.copy(alpha = 0.14f)) {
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
                Text(entry.path, color = TextPrimary, fontSize = 12.sp, fontFamily = FontFamily.Monospace, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(
                    text = "${formatBytes(entry.compressedSize)} · ${entry.compressionLabel}",
                    color = TextMuted,
                    fontSize = 10.sp,
                    fontFamily = FontFamily.Monospace,
                )
            }
        }
    }
}

@Composable
private fun RomInspectDialog(
    item: SavedRomItem,
    header: MyRomHeaderInfo,
    onDismiss: () -> Unit,
    onPlay: () -> Unit,
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = SlateSurface,
        title = {
            Text(item.title, color = TextPrimary, fontWeight = FontWeight.Bold)
        },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                InfoRow("Format", "${header.magic} v${header.version}")
                InfoRow("Jumlah Aset", "${header.entryCount}")
                InfoRow("Resolusi", item.resolution)
                InfoRow("Ukuran File", formatBytes(header.romSize))
                InfoRow("CRC32 ROM ID", "0x${header.romIdCrc32.toString(16).uppercase()}")
                Text(
                    text = header.entries.take(6).joinToString("\n") { "• ${it.path} (${it.typeLabel})" } +
                        if (header.entries.size > 6) "\n… +${header.entries.size - 6} aset lainnya" else "",
                    color = TextSecondary,
                    fontSize = 11.sp,
                    fontFamily = FontFamily.Monospace,
                    lineHeight = 16.sp,
                    modifier = Modifier.padding(top = 6.dp),
                )
            }
        },
        confirmButton = {
            Button(onClick = onPlay, colors = ButtonDefaults.buttonColors(containerColor = EmeraldPrimary)) {
                Text("Mainkan", color = EmeraldOnPrimary, fontWeight = FontWeight.Bold)
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text("Tutup", color = TextSecondary)
            }
        },
    )
}

private fun romPaletteFor(seed: String): Pair<Color, Color> {
    val palettes = listOf(
        Color(0xFF0F4C5C) to Color(0xFF0B2530),
        Color(0xFF1F4E3D) to Color(0xFF0B221B),
        Color(0xFF3A3059) to Color(0xFF18142B),
        Color(0xFF5C2D3B) to Color(0xFF241219),
        Color(0xFF4B3D1B) to Color(0xFF201A0D),
        Color(0xFF1E3A5F) to Color(0xFF0D1B2D),
    )
    return palettes[abs(seed.hashCode()) % palettes.size]
}

private fun formatBytes(bytes: Long): String = when {
    bytes >= 1_048_576L -> "%.1f MB".format(bytes / 1_048_576.0)
    bytes >= 1024L -> "%.0f KB".format(bytes / 1024.0)
    else -> "$bytes B"
}

private fun queryDisplayName(context: Context, uri: Uri): String? =
    runCatching {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0) else null
        }
    }.getOrNull()
