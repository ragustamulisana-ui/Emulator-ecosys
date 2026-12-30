package com.vendor.myapp

import android.content.Context
import android.os.Build
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.view.Surface
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.io.File

/**
 * SINGLE BRIDGE CLASS between Vendor Kotlin UI and the native C++20 runtime engine (`libmyengine.so`).
 *
 * Vendor applications should launch [GamePlayerActivity] with:
 *   - [GamePlayerActivity.EXTRA_ROM_PATH]
 *   - [GamePlayerActivity.EXTRA_IS_DEV_MODE]
 * and never call internal C++ classes directly.
 */
class EngineBridge(context: Context) {
    private val appContext = context.applicationContext

    private val netBridge = NetBridge { reqId, code, body, error ->
        if (isNativeLoaded) {
            nativeDeliverNetResponse(reqId, code, body, error)
        }
    }

    private val _luaError = MutableStateFlow<String?>(null)
    val luaError: StateFlow<String?> = _luaError.asStateFlow()

    private val _controlsLayout = MutableStateFlow(VirtualControlsLayout())
    val controlsLayout: StateFlow<VirtualControlsLayout> = _controlsLayout.asStateFlow()

    private val _overlayConfig = MutableStateFlow(OverlayHudConfig())
    val overlayConfig: StateFlow<OverlayHudConfig> = _overlayConfig.asStateFlow()

    private val _engineLogs = MutableStateFlow<List<String>>(emptyList())
    val engineLogs: StateFlow<List<String>> = _engineLogs.asStateFlow()

    private val _telemetry = MutableStateFlow(EngineTelemetry())
    val telemetry: StateFlow<EngineTelemetry> = _telemetry.asStateFlow()

    private val _nativeHud = MutableStateFlow<NativeHudState?>(null)
    val nativeHud: StateFlow<NativeHudState?> = _nativeHud.asStateFlow()

    private val _nativeToast = MutableStateFlow<NativeToastState?>(null)
    val nativeToast: StateFlow<NativeToastState?> = _nativeToast.asStateFlow()

    private val _nativePrompt = MutableStateFlow<String?>(null)
    val nativePrompt: StateFlow<String?> = _nativePrompt.asStateFlow()

    private val _nativeDialog = MutableStateFlow<NativeDialogState?>(null)
    val nativeDialog: StateFlow<NativeDialogState?> = _nativeDialog.asStateFlow()

    private var toastSeq = 0L
    private var currentRomPath: String = ""
    private var currentIsDevMode: Boolean = false

    private var cachedLx = 0f
    private var cachedLy = 0f
    private var cachedRx = 0f
    private var cachedRy = 0f

    val isNativeAvailable: Boolean
        get() = isNativeLoaded

    fun start(romPath: String, isDevMode: Boolean): Boolean {
        currentRomPath = romPath
        currentIsDevMode = isDevMode
        _luaError.value = null
        _engineLogs.value = emptyList()
        _overlayConfig.value = OverlayHudConfig()
        _controlsLayout.value = VirtualControlsLayout()
        clearNativeUi()
        // Pre-load rom.json controls & overlay config on Kotlin side when in Dev Mode
        if (isDevMode) {
            val manifestFile = File(romPath, "rom.json")
            if (manifestFile.isFile) {
                runCatching {
                    val obj = org.json.JSONObject(manifestFile.readText())
                    obj.optJSONObject("controls")?.let {
                        _controlsLayout.value = MyRomInspector.parseControlsLayout(it.toString())
                    }
                    obj.optJSONObject("overlay")?.let {
                        _overlayConfig.value = MyRomInspector.parseOverlayConfig(it.toString())
                    }
                }
            }
        }

        if (!isNativeLoaded) {
            return false
        }
        return nativeStart(romPath, isDevMode)
    }

    fun stop() {
        if (isNativeLoaded) {
            nativeStop()
        }
    }

    fun onSurfaceCreated(surface: Surface, width: Int, height: Int) {
        if (isNativeLoaded) nativeSetSurface(surface, width, height)
    }

    fun onSurfaceChanged(width: Int, height: Int) {
        if (isNativeLoaded) nativeResizeSurface(width, height)
    }

    fun onSurfaceDestroyed() {
        if (isNativeLoaded) nativeDestroySurface()
    }

    fun setPaused(paused: Boolean) {
        if (isNativeLoaded) nativeSetPaused(paused)
    }

    fun reloadScript() {
        _luaError.value = null
        clearNativeUi()
        if (isNativeLoaded) nativeReloadScript()
    }

    fun clearError() {
        _luaError.value = null
    }

    fun clearNativeUi() {
        _nativeHud.value = null
        _nativeToast.value = null
        _nativePrompt.value = null
        _nativeDialog.value = null
    }

    fun dismissToast(id: Long) {
        if (_nativeToast.value?.id == id) {
            _nativeToast.value = null
        }
    }

    fun dismissDialog() {
        _nativeDialog.value = null
    }

    fun readRomAsset(relPath: String): ByteArray? {
        if (relPath.isBlank()) return null
        if (isNativeLoaded) {
            val nativeBytes = nativeReadAsset(relPath)
            if (nativeBytes != null && nativeBytes.isNotEmpty()) return nativeBytes
        }
        if (currentIsDevMode && currentRomPath.isNotBlank()) {
            val clean = relPath.trimStart('/')
            val f = File(currentRomPath, clean)
            if (f.isFile) return runCatching { f.readBytes() }.getOrNull()
        }
        return null
    }

    fun reportPreviewError(message: String) {
        _luaError.value = message
    }

    fun sendTouch(pointerId: Int, action: Int, x: Float, y: Float) {
        if (isNativeLoaded) nativeOnTouch(pointerId, action, x, y)
    }

    fun sendKey(keyCode: Int, down: Boolean) {
        if (isNativeLoaded) nativeOnKey(keyCode, down)
    }

    fun setButtonState(mask: Int, pressed: Boolean) {
        if (isNativeLoaded) nativeSetButtonState(mask, pressed)
    }

    fun setLeftAxis(lx: Float, ly: Float) {
        cachedLx = lx
        cachedLy = ly
        if (isNativeLoaded) nativeSetAxis(cachedLx, cachedLy, cachedRx, cachedRy)
    }

    fun setRightAxis(rx: Float, ry: Float) {
        cachedRx = rx
        cachedRy = ry
        if (isNativeLoaded) nativeSetAxis(cachedLx, cachedLy, cachedRx, cachedRy)
    }

    fun setAxis(lx: Float, ly: Float, rx: Float, ry: Float) {
        cachedLx = lx
        cachedLy = ly
        cachedRx = rx
        cachedRy = ry
        if (isNativeLoaded) nativeSetAxis(lx, ly, rx, ry)
    }

    fun clearLogs() {
        _engineLogs.value = emptyList()
    }

    fun pollTelemetry(): EngineTelemetry {
        val t = if (isNativeLoaded) {
            val arr = nativeGetTelemetry()
            EngineTelemetry(
                fps = arr.getOrElse(0) { 0f },
                memoryKb = arr.getOrElse(1) { 0f }.toInt(),
                drawCalls = arr.getOrElse(2) { 0f }.toInt(),
                instances = arr.getOrElse(3) { 0f }.toInt(),
                internalWidth = arr.getOrElse(4) { 960f }.toInt().coerceAtLeast(160),
                internalHeight = arr.getOrElse(5) { 540f }.toInt().coerceAtLeast(90),
            )
        } else {
            val rt = Runtime.getRuntime()
            val usedKb = ((rt.totalMemory() - rt.freeMemory()) / 1024L).toInt()
            EngineTelemetry(
                fps = 0f,
                memoryKb = usedKb,
                drawCalls = 0,
                instances = 0,
                internalWidth = 960,
                internalHeight = 540,
            )
        }
        _telemetry.value = t
        return t
    }

    // --- Local per-rom_id JSON save/load (usable by Kotlin UI and native sys.* callbacks) ---
    fun saveJson(romId: String, key: String, json: String): Boolean =
        onNativeSaveJson(romId, key, json)

    fun loadJson(romId: String, key: String): String? =
        onNativeLoadJson(romId, key)

    fun vibrate(durationMs: Int) {
        onNativeVibrate(durationMs)
    }

    // =========================================================================
    // Callbacks invoked from native C++ JNI thread (jni/jni_bridge.cpp)
    // =========================================================================
    @Suppress("unused")
    private fun onNativeLuaError(error: String) {
        _luaError.value = error
    }

    @Suppress("unused")
    private fun onNativeVibrate(durationMs: Int) {
        val safeMs = durationMs.coerceIn(10, 500).toLong()
        val vibrator: Vibrator? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            appContext.getSystemService(VibratorManager::class.java)?.defaultVibrator
        } else {
            @Suppress("DEPRECATION")
            appContext.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
        }
        vibrator?.vibrate(VibrationEffect.createOneShot(safeMs, VibrationEffect.DEFAULT_AMPLITUDE))
    }

    @Suppress("unused")
    private fun onNativeSaveJson(romId: String, key: String, json: String): Boolean = runCatching {
        val safeRom = romId.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val safeKey = key.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val dir = File(appContext.filesDir, "saves/$safeRom").apply { mkdirs() }
        File(dir, "$safeKey.json").writeText(json, Charsets.UTF_8)
        true
    }.getOrDefault(false)

    @Suppress("unused")
    private fun onNativeLoadJson(romId: String, key: String): String? = runCatching {
        val safeRom = romId.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val safeKey = key.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val file = File(appContext.filesDir, "saves/$safeRom/$safeKey.json")
        if (file.isFile) file.readText(Charsets.UTF_8) else null
    }.getOrNull()

    @Suppress("unused")
    private fun onNativeHttpRequest(requestId: Int, method: String, url: String, body: String) {
        netBridge.execute(requestId, method, url, body)
    }

    @Suppress("unused")
    private fun onNativeControlsLayout(controlsJson: String) {
        _controlsLayout.value = MyRomInspector.parseControlsLayout(controlsJson)
    }

    @Suppress("unused")
    private fun onNativeOverlayConfig(overlayJson: String) {
        _overlayConfig.value = MyRomInspector.parseOverlayConfig(overlayJson)
    }

    @Suppress("unused")
    private fun onNativeEngineLog(line: String) {
        val current = _engineLogs.value
        val trimmed = if (current.size >= 90) current.drop(current.size - 89) else current
        _engineLogs.value = trimmed + line
    }

    @Suppress("unused")
    private fun onNativeUiEvent(type: String, json: String) {
        when (type) {
            "reset" -> clearNativeUi()
            "hud_clear" -> _nativeHud.value = null
            "prompt_clear" -> _nativePrompt.value = null
            "dialog_clear" -> _nativeDialog.value = null
            "hud" -> {
                runCatching {
                    val obj = org.json.JSONObject(json)
                    val knownKeys = setOf(
                        "energy", "max_energy", "hp", "max_hp",
                        "gold", "day", "time", "season", "tool", "weather", "location"
                    )
                    val extra = linkedMapOf<String, String>()
                    val keys = obj.keys()
                    while (keys.hasNext()) {
                        val k = keys.next()
                        if (k !in knownKeys && !obj.isNull(k)) {
                            extra[k] = obj.opt(k)?.toString().orEmpty()
                        }
                    }
                    _nativeHud.value = NativeHudState(
                        energy = if (obj.has("energy") && !obj.isNull("energy")) obj.optDouble("energy").toFloat() else null,
                        maxEnergy = obj.optDouble("max_energy", 100.0).toFloat().coerceAtLeast(1f),
                        hp = if (obj.has("hp") && !obj.isNull("hp")) obj.optDouble("hp").toFloat() else null,
                        maxHp = obj.optDouble("max_hp", 100.0).toFloat().coerceAtLeast(1f),
                        gold = if (obj.has("gold") && !obj.isNull("gold")) obj.optInt("gold") else null,
                        day = if (obj.has("day") && !obj.isNull("day")) obj.optInt("day") else null,
                        time = obj.optString("time").takeIf { it.isNotBlank() },
                        season = obj.optString("season").takeIf { it.isNotBlank() },
                        tool = obj.optString("tool").takeIf { it.isNotBlank() },
                        weather = obj.optString("weather").takeIf { it.isNotBlank() },
                        location = obj.optString("location").takeIf { it.isNotBlank() },
                        extra = extra,
                    )
                }
            }
            "toast" -> {
                runCatching {
                    val obj = org.json.JSONObject(json)
                    val text = obj.optString("text")
                    if (text.isNotBlank()) {
                        val durMs = (obj.optDouble("duration", 2.5) * 1000.0).toLong().coerceIn(500L, 10000L)
                        toastSeq += 1L
                        _nativeToast.value = NativeToastState(id = toastSeq, text = text, durationMs = durMs)
                    }
                }
            }
            "prompt" -> {
                runCatching {
                    val obj = org.json.JSONObject(json)
                    _nativePrompt.value = obj.optString("text").takeIf { it.isNotBlank() }
                }
            }
            "dialog" -> {
                runCatching {
                    val obj = org.json.JSONObject(json)
                    val text = obj.optString("text")
                    if (text.isNotBlank()) {
                        _nativeDialog.value = NativeDialogState(
                            speaker = obj.optString("speaker"),
                            text = text,
                            portraitPath = obj.optString("portrait"),
                            hint = obj.optString("hint"),
                        )
                    } else {
                        _nativeDialog.value = null
                    }
                }
            }
        }
    }

    // =========================================================================
    // Native C++20 JNI Declarations (matched in src/main/cpp/jni/jni_bridge.cpp)
    // =========================================================================
    private external fun nativeStart(romPath: String, isDevMode: Boolean): Boolean
    private external fun nativeStop()
    private external fun nativeSetSurface(surface: Surface, width: Int, height: Int)
    private external fun nativeResizeSurface(width: Int, height: Int)
    private external fun nativeDestroySurface()
    private external fun nativeSetPaused(paused: Boolean)
    private external fun nativeReloadScript()
    private external fun nativeOnTouch(pointerId: Int, action: Int, x: Float, y: Float)
    private external fun nativeOnKey(keyCode: Int, down: Boolean)
    private external fun nativeSetButtonState(mask: Int, pressed: Boolean)
    private external fun nativeSetAxis(lx: Float, ly: Float, rx: Float, ry: Float)
    private external fun nativeDeliverNetResponse(requestId: Int, statusCode: Int, body: String, error: String)
    private external fun nativeGetTelemetry(): FloatArray
    private external fun nativeReadAsset(relPath: String): ByteArray?

    companion object {
        private const val ENGINE_LIB_NAME = "myengine"

        val isNativeLoaded: Boolean = runCatching {
            System.loadLibrary(ENGINE_LIB_NAME)
            true
        }.getOrDefault(false)
    }
}
