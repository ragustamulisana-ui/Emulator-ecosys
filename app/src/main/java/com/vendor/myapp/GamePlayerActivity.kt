package com.vendor.myapp

import android.annotation.SuppressLint
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.view.InputDevice
import android.widget.Toast
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.BugReport
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.ContentCopy
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Terminal
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.example.R
import kotlinx.coroutines.delay
import java.io.File

/**
 * Isolated Game Player Activity decoupled from Vendor Launcher / Store UI.
 *
 * Accepts strictly two Intent extras:
 *   - [EXTRA_ROM_PATH]: absolute path to `.myrom` archive OR raw Dev Mode folder
 *   - [EXTRA_IS_DEV_MODE]: true for raw folder mode (live reload + on-screen Lua error console)
 */
class GamePlayerActivity : ComponentActivity() {
    private lateinit var engineBridge: EngineBridge
    private var romPath: String = ""
    private var isDevMode: Boolean = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        hideSystemBars()

        romPath = intent.getStringExtra(EXTRA_ROM_PATH).orEmpty()
        isDevMode = intent.getBooleanExtra(EXTRA_IS_DEV_MODE, false)

        engineBridge = EngineBridge(this)
        if (romPath.isNotBlank()) {
            engineBridge.start(romPath, isDevMode)
        } else {
            engineBridge.reportPreviewError("Missing EXTRA_ROM_PATH intent parameter.")
        }

        val initialInspect = if (!isDevMode && romPath.isNotBlank()) {
            MyRomInspector.inspect(File(romPath)).getOrNull()
        } else null

        val initialSettings = RomLibraryStore.loadSettings(this)
        setContent {
            MaterialTheme {
                PlayerScreen(
                    bridge = engineBridge,
                    romPath = romPath,
                    isDevMode = isDevMode,
                    romHeader = initialInspect,
                    initialSettings = initialSettings,
                    onExit = { finish() },
                )
            }
        }
    }

    override fun onResume() {
        super.onResume()
        hideSystemBars()
        engineBridge.setPaused(false)
    }

    override fun onPause() {
        engineBridge.setPaused(true)
        super.onPause()
    }

    override fun onDestroy() {
        engineBridge.stop()
        super.onDestroy()
    }

    private var hardwareGamepadDetected = false

    override fun onKeyDown(keyCode: Int, event: KeyEvent?): Boolean {
        engineBridge.sendKey(keyCode, true)
        val mask = mapGamepadKey(keyCode)
        if (mask != 0) {
            hardwareGamepadDetected = true
            engineBridge.setButtonState(mask, true)
            return true
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent?): Boolean {
        engineBridge.sendKey(keyCode, false)
        val mask = mapGamepadKey(keyCode)
        if (mask != 0) {
            engineBridge.setButtonState(mask, false)
            return true
        }
        return super.onKeyUp(keyCode, event)
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if ((event.source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK &&
            event.action == MotionEvent.ACTION_MOVE
        ) {
            val lx = event.getAxisValue(MotionEvent.AXIS_X)
            val ly = event.getAxisValue(MotionEvent.AXIS_Y)
            val rx = event.getAxisValue(MotionEvent.AXIS_Z)
            val ry = event.getAxisValue(MotionEvent.AXIS_RZ)
            if (!hardwareGamepadDetected &&
                (kotlin.math.abs(lx) > 0.15f || kotlin.math.abs(ly) > 0.15f ||
                    kotlin.math.abs(rx) > 0.15f || kotlin.math.abs(ry) > 0.15f)
            ) {
                hardwareGamepadDetected = true
            }
            engineBridge.setAxis(lx, ly, rx, ry)
            return true
        }
        return super.onGenericMotionEvent(event)
    }

    private fun mapGamepadKey(keyCode: Int): Int = when (keyCode) {
        KeyEvent.KEYCODE_BUTTON_A -> GameButtonMask.A
        KeyEvent.KEYCODE_BUTTON_B -> GameButtonMask.B
        KeyEvent.KEYCODE_BUTTON_X -> GameButtonMask.X
        KeyEvent.KEYCODE_BUTTON_Y -> GameButtonMask.Y
        KeyEvent.KEYCODE_DPAD_UP -> GameButtonMask.UP
        KeyEvent.KEYCODE_DPAD_DOWN -> GameButtonMask.DOWN
        KeyEvent.KEYCODE_DPAD_LEFT -> GameButtonMask.LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> GameButtonMask.RIGHT
        KeyEvent.KEYCODE_BUTTON_L1 -> GameButtonMask.L1
        KeyEvent.KEYCODE_BUTTON_R1 -> GameButtonMask.R1
        KeyEvent.KEYCODE_BUTTON_START -> GameButtonMask.START
        KeyEvent.KEYCODE_BUTTON_SELECT -> GameButtonMask.SELECT
        else -> 0
    }

    fun isHardwareGamepadActive(): Boolean = hardwareGamepadDetected

    private fun hideSystemBars() {
        val controller = WindowCompat.getInsetsController(window, window.decorView)
        controller.systemBarsBehavior =
            WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        controller.hide(WindowInsetsCompat.Type.systemBars())
    }

    companion object {
        const val EXTRA_ROM_PATH = "com.vendor.myapp.EXTRA_ROM_PATH"
        const val EXTRA_IS_DEV_MODE = "com.vendor.myapp.EXTRA_IS_DEV_MODE"

        fun createIntent(context: Context, romPath: String, isDevMode: Boolean): Intent =
            Intent(context, GamePlayerActivity::class.java).apply {
                putExtra(EXTRA_ROM_PATH, romPath)
                putExtra(EXTRA_IS_DEV_MODE, isDevMode)
            }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@SuppressLint("ClickableViewAccessibility")
@Composable
private fun PlayerScreen(
    bridge: EngineBridge,
    romPath: String,
    isDevMode: Boolean,
    romHeader: MyRomHeaderInfo?,
    initialSettings: EngineSettings,
    onExit: () -> Unit,
) {
    val context = LocalContext.current
    val luaError by bridge.luaError.collectAsStateWithLifecycle()
    val controlsLayout by bridge.controlsLayout.collectAsStateWithLifecycle()
    val overlayConfig by bridge.overlayConfig.collectAsStateWithLifecycle()
    val engineLogs by bridge.engineLogs.collectAsStateWithLifecycle()
    val telemetry by bridge.telemetry.collectAsStateWithLifecycle()
    var showControls by remember { mutableStateOf(initialSettings.showVirtualGamepad) }
    var userToggledControls by remember { mutableStateOf(false) }
    var showConsole by remember { mutableStateOf(false) }
    var lastPressedButton by remember { mutableStateOf("NONE") }
    var copiedError by remember(luaError) { mutableStateOf(false) }

    val activity = context as? GamePlayerActivity
    var autoHiddenByGamepad by remember { mutableStateOf(false) }

    BackHandler(onBack = onExit)

    LaunchedEffect(controlsLayout.autoHideOnGamepad) {
        while (true) {
            bridge.pollTelemetry()
            if (controlsLayout.autoHideOnGamepad && !userToggledControls && activity != null) {
                val hasPad = activity.isHardwareGamepadActive()
                if (hasPad && !autoHiddenByGamepad) {
                    autoHiddenByGamepad = true
                    showControls = false
                }
            }
            delay(500L)
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0xFF05080B))
    ) {
        // 1. Native OpenGL ES 3.0 SurfaceView bound to ANativeWindow
        if (bridge.isNativeAvailable) {
            AndroidView(
                modifier = Modifier.fillMaxSize(),
                factory = { ctx ->
                    SurfaceView(ctx).apply {
                        holder.addCallback(object : SurfaceHolder.Callback {
                            override fun surfaceCreated(holder: SurfaceHolder) {
                                bridge.onSurfaceCreated(holder.surface, width, height)
                            }

                            override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
                                bridge.onSurfaceChanged(width, height)
                            }

                            override fun surfaceDestroyed(holder: SurfaceHolder) {
                                bridge.onSurfaceDestroyed()
                            }
                        })
                        setOnTouchListener { _, ev ->
                            when (ev.actionMasked) {
                                MotionEvent.ACTION_MOVE -> {
                                    for (i in 0 until ev.pointerCount) {
                                        bridge.sendTouch(
                                            ev.getPointerId(i),
                                            MotionEvent.ACTION_MOVE,
                                            ev.getX(i),
                                            ev.getY(i),
                                        )
                                    }
                                }
                                else -> {
                                    val idx = ev.actionIndex
                                    bridge.sendTouch(
                                        ev.getPointerId(idx),
                                        ev.actionMasked,
                                        ev.getX(idx),
                                        ev.getY(idx),
                                    )
                                }
                            }
                            true
                        }
                    }
                },
            )
        } else {
            // Honest preview diagnostics when NDK/libluajit.a are not yet compiled into this APK
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .windowInsetsPadding(WindowInsets.safeDrawing)
                    .padding(
                        start = if (showControls) 168.dp else 20.dp,
                        end = if (showControls) 168.dp else 20.dp,
                        top = 56.dp,
                        bottom = if (showControls) 58.dp else 20.dp,
                    ),
                contentAlignment = Alignment.Center,
            ) {
                Surface(
                    shape = RoundedCornerShape(18.dp),
                    color = Color(0xFF0F1821).copy(alpha = 0.94f),
                    modifier = Modifier
                        .fillMaxWidth()
                        .widthIn(max = 520.dp)
                        .border(1.dp, Color(0xFF1E3A4C), RoundedCornerShape(18.dp)),
                ) {
                    Column(
                        modifier = Modifier
                            .padding(20.dp)
                            .verticalScroll(rememberScrollState()),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            Icon(
                                imageVector = Icons.Rounded.Terminal,
                                contentDescription = null,
                                tint = Color(0xFF34D399),
                                modifier = Modifier.size(20.dp),
                            )
                            Text(
                                text = "NATIVE RUNTIME PREVIEW (libmyengine.so NOT LINKED)",
                                color = Color(0xFF34D399),
                                fontSize = 12.sp,
                                fontWeight = FontWeight.Bold,
                                fontFamily = FontFamily.Monospace,
                            )
                        }
                        Text(
                            text = "SurfaceView, EngineBridge, OkHttp NetBridge, local JSON saves, and virtual gamepad overlay are active. Build with NDK + CMake + third_party/luajit/arm64-v8a/libluajit.a using -PenableNativeBuild=true to activate EGL/GLES 3.0 rendering.",
                            color = Color(0xFFCBD5E1),
                            fontSize = 12.sp,
                            lineHeight = 18.sp,
                        )
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(14.dp),
                            verticalArrangement = Arrangement.spacedBy(4.dp),
                        ) {
                            Text(
                                text = "MODE: ${if (isDevMode) "DEV FOLDER" else "MYROM1"}",
                                color = Color(0xFF38BDF8),
                                fontSize = 11.sp,
                                fontFamily = FontFamily.Monospace,
                            )
                            Text(
                                text = "PAD INPUT: $lastPressedButton",
                                color = Color(0xFFFBBF24),
                                fontSize = 11.sp,
                                fontFamily = FontFamily.Monospace,
                            )
                            if (romHeader != null) {
                                Text(
                                    text = "TOC: ${romHeader.entryCount} entries",
                                    color = Color(0xFF34D399),
                                    fontSize = 11.sp,
                                    fontFamily = FontFamily.Monospace,
                                )
                            }
                        }
                        Text(
                            text = "PATH: $romPath",
                            color = Color(0xFF94A3B8),
                            fontSize = 11.sp,
                            fontFamily = FontFamily.Monospace,
                            maxLines = 2,
                        )
                    }
                }
            }
        }

        // 2. Virtual Gamepad Overlay driven by rom.json
        if (showControls) {
            VirtualGamepadOverlay(
                layout = controlsLayout,
                onButtonChanged = { mask, pressed ->
                    bridge.setButtonState(mask, pressed)
                    if (pressed) {
                        if (initialSettings.hapticsEnabled) bridge.vibrate(14)
                        lastPressedButton = "0x${mask.toString(16).uppercase()}"
                    }
                },
                onAxisChanged = { lx, ly ->
                    bridge.setLeftAxis(lx, ly)
                },
                onRightAxisChanged = { rx, ry ->
                    bridge.setRightAxis(rx, ry)
                },
            )
        }

        // 3. Top Runtime HUD & Controls Bar
        val showStatsPill = initialSettings.showTelemetryHud &&
            overlayConfig.showStats &&
            overlayConfig.statsCorner != "hidden"

        Row(
            modifier = Modifier
                .fillMaxWidth()
                .windowInsetsPadding(WindowInsets.safeDrawing)
                .padding(horizontal = 12.dp, vertical = 6.dp)
                .align(Alignment.TopCenter),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                IconButton(
                    onClick = onExit,
                    modifier = Modifier
                        .clip(RoundedCornerShape(12.dp))
                        .background(Color(0xFF0E1720).copy(alpha = 0.8f))
                        .testTag("player_exit_button"),
                ) {
                    Icon(
                        imageVector = Icons.AutoMirrored.Rounded.ArrowBack,
                        contentDescription = stringResource(R.string.cd_exit_runtime),
                        tint = Color.White,
                        modifier = Modifier.size(20.dp),
                    )
                }

                if (showStatsPill && overlayConfig.statsCorner == "top_left") {
                    StatsPill(isDevMode = isDevMode, telemetry = telemetry)
                }
            }

            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                if (showStatsPill && overlayConfig.statsCorner == "top_right") {
                    StatsPill(isDevMode = isDevMode, telemetry = telemetry)
                }

                if (isDevMode) {
                    IconButton(
                        onClick = { bridge.reloadScript() },
                        modifier = Modifier
                            .clip(RoundedCornerShape(12.dp))
                            .background(Color(0xFF0E1720).copy(alpha = 0.8f))
                            .testTag("player_reload_button"),
                    ) {
                        Icon(
                            imageVector = Icons.Rounded.Refresh,
                            contentDescription = stringResource(R.string.cd_reload_script),
                            tint = Color(0xFF34D399),
                            modifier = Modifier.size(20.dp),
                        )
                    }
                    IconButton(
                        onClick = {
                            bridge.reportPreviewError(
                                "Lua runtime error:\n@main.lua:42: attempt to index global 'hero' (a nil value)\nstack traceback:\n\t@main.lua:42: in function 'on_update'"
                            )
                        },
                        modifier = Modifier
                            .clip(RoundedCornerShape(12.dp))
                            .background(Color(0xFF0E1720).copy(alpha = 0.8f))
                            .testTag("player_test_error_button"),
                    ) {
                        Icon(
                            imageVector = Icons.Rounded.BugReport,
                            contentDescription = stringResource(R.string.cd_dev_error_log),
                            tint = Color(0xFFFBBF24),
                            modifier = Modifier.size(20.dp),
                        )
                    }
                }

                IconButton(
                    onClick = { showConsole = !showConsole },
                    modifier = Modifier
                        .clip(RoundedCornerShape(12.dp))
                        .background(Color(0xFF0E1720).copy(alpha = 0.8f))
                        .testTag("player_toggle_console"),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Terminal,
                        contentDescription = stringResource(R.string.cd_engine_console),
                        tint = if (showConsole) Color(0xFF34D399) else Color(0xFF94A3B8),
                        modifier = Modifier.size(20.dp),
                    )
                }

                IconButton(
                    onClick = {
                        userToggledControls = true
                        showControls = !showControls
                    },
                    modifier = Modifier
                        .clip(RoundedCornerShape(12.dp))
                        .background(Color(0xFF0E1720).copy(alpha = 0.8f))
                        .testTag("player_toggle_gamepad"),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Gamepad,
                        contentDescription = stringResource(R.string.cd_toggle_controls),
                        tint = if (showControls) Color(0xFF38BDF8) else Color(0xFF64748B),
                        modifier = Modifier.size(20.dp),
                    )
                }
            }
        }

        // 3b. Live Engine Console Overlay (print(), load_font, GLSL diagnostics)
        AnimatedVisibility(
            visible = showConsole,
            modifier = Modifier
                .align(Alignment.TopStart)
                .windowInsetsPadding(WindowInsets.safeDrawing)
                .padding(start = 12.dp, top = 58.dp, end = 12.dp),
        ) {
            Surface(
                shape = RoundedCornerShape(14.dp),
                color = Color(0xFF0A1219).copy(alpha = 0.90f),
                modifier = Modifier
                    .widthIn(max = 520.dp)
                    .fillMaxWidth(0.82f)
                    .border(1.dp, Color(0xFF233544), RoundedCornerShape(14.dp))
                    .testTag("engine_console_overlay"),
            ) {
                Column(modifier = Modifier.padding(12.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = "ENGINE CONSOLE (${engineLogs.size})",
                            color = Color(0xFF34D399),
                            fontSize = 11.sp,
                            fontWeight = FontWeight.Bold,
                            fontFamily = FontFamily.Monospace,
                        )
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            OutlinedButton(
                                onClick = {
                                    val allLogs = engineLogs.joinToString("\n")
                                    val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                    cm.setPrimaryClip(ClipData.newPlainText("MyRom Console", allLogs))
                                    Toast.makeText(context, context.getString(R.string.toast_logs_copied), Toast.LENGTH_SHORT).show()
                                },
                                modifier = Modifier.heightIn(min = 48.dp),
                            ) {
                                Text(stringResource(R.string.action_copy_logs), fontSize = 11.sp, color = Color(0xFF38BDF8))
                            }
                            OutlinedButton(
                                onClick = { bridge.clearLogs() },
                                modifier = Modifier.heightIn(min = 48.dp),
                            ) {
                                Text(stringResource(R.string.action_clear_logs), fontSize = 11.sp, color = Color(0xFFCBD5E1))
                            }
                        }
                    }
                    Spacer(Modifier.height(6.dp))
                    Text(
                        text = if (engineLogs.isEmpty()) "(Belum ada output log / print())" else engineLogs.joinToString("\n"),
                        color = Color(0xFFE2E8F0),
                        fontSize = 10.5.sp,
                        lineHeight = 15.sp,
                        fontFamily = FontFamily.Monospace,
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(max = 160.dp)
                            .verticalScroll(rememberScrollState()),
                    )
                }
            }
        }

        // 4. Dev Mode On-Screen Lua Error Overlay (prevents Force Close)
        AnimatedVisibility(
            visible = !luaError.isNullOrBlank(),
            modifier = Modifier
                .align(Alignment.Center)
                .windowInsetsPadding(WindowInsets.safeDrawing)
                .padding(24.dp),
        ) {
            Surface(
                shape = RoundedCornerShape(16.dp),
                color = Color(0xFF220E12).copy(alpha = 0.96f),
                modifier = Modifier
                    .fillMaxWidth(0.86f)
                    .border(1.5.dp, Color(0xFFF43F5E), RoundedCornerShape(16.dp))
                    .testTag("lua_error_overlay"),
            ) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = "LUAJIT RUNTIME ERROR (NO CRASH)",
                            color = Color(0xFFFDA4AF),
                            fontSize = 12.sp,
                            fontWeight = FontWeight.Bold,
                            fontFamily = FontFamily.Monospace,
                        )
                        IconButton(onClick = { bridge.clearError() }) {
                            Icon(
                                imageVector = Icons.Rounded.Close,
                                contentDescription = stringResource(R.string.action_clear_error),
                                tint = Color(0xFFFDA4AF),
                            )
                        }
                    }
                    Spacer(Modifier.height(6.dp))
                    Text(
                        text = luaError.orEmpty(),
                        color = Color(0xFFFFE4E6),
                        fontSize = 11.sp,
                        fontFamily = FontFamily.Monospace,
                        lineHeight = 16.sp,
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(max = 170.dp)
                            .verticalScroll(rememberScrollState()),
                    )
                    Spacer(Modifier.height(12.dp))
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(10.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Button(
                            onClick = { bridge.reloadScript() },
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF10B981)),
                            modifier = Modifier.testTag("error_reload_button"),
                        ) {
                            Text(stringResource(R.string.action_reload_lua), color = Color(0xFF052E16), fontWeight = FontWeight.Bold)
                        }
                        OutlinedButton(
                            onClick = {
                                val textToCopy = luaError.orEmpty()
                                val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                cm.setPrimaryClip(ClipData.newPlainText("MyRom LuaJIT Error", textToCopy))
                                copiedError = true
                                Toast.makeText(context, context.getString(R.string.toast_error_copied), Toast.LENGTH_SHORT).show()
                            },
                            modifier = Modifier.testTag("error_copy_button"),
                        ) {
                            Icon(
                                imageVector = Icons.Rounded.ContentCopy,
                                contentDescription = null,
                                tint = Color(0xFF38BDF8),
                                modifier = Modifier.size(16.dp),
                            )
                            Spacer(Modifier.width(6.dp))
                            Text(
                                text = if (copiedError) stringResource(R.string.action_copied) else stringResource(R.string.action_copy_error),
                                color = Color(0xFF38BDF8),
                            )
                        }
                        OutlinedButton(
                            onClick = { bridge.clearError() },
                            modifier = Modifier.testTag("error_dismiss_button"),
                        ) {
                            Text(stringResource(R.string.action_clear_error), color = Color.White)
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun StatsPill(isDevMode: Boolean, telemetry: EngineTelemetry) {
    Surface(
        shape = RoundedCornerShape(10.dp),
        color = Color(0xFF0E1720).copy(alpha = 0.82f),
        modifier = Modifier.border(1.dp, Color(0xFF233544), RoundedCornerShape(10.dp)),
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = if (isDevMode) "DEV" else "ROM",
                color = if (isDevMode) Color(0xFFFBBF24) else Color(0xFF34D399),
                fontSize = 10.sp,
                fontWeight = FontWeight.Bold,
                fontFamily = FontFamily.Monospace,
            )
            Text(
                text = "${telemetry.fps.toInt()} FPS · ${telemetry.memoryKb / 1024} MB · ${telemetry.internalWidth}x${telemetry.internalHeight}",
                color = Color(0xFFE2E8F0),
                fontSize = 11.sp,
                fontFamily = FontFamily.Monospace,
            )
        }
    }
}
