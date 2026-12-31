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

    private val _declarativeScreen = MutableStateFlow<DeclarativeNode?>(null)
    val declarativeScreen: StateFlow<DeclarativeNode?> = _declarativeScreen.asStateFlow()

    private val _keepScreenOn = MutableStateFlow(true)
    val keepScreenOn: StateFlow<Boolean> = _keepScreenOn.asStateFlow()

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
        _keepScreenOn.value = true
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
        _declarativeScreen.value = null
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

    fun sendUiEvent(id: String, event: String, value: String = "") {
        if (isNativeLoaded) nativeSendUiEvent(id, event, value)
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
                texVramKb = arr.getOrElse(6) { 0f }.toInt().coerceAtLeast(0),
                meshVramKb = arr.getOrElse(7) { 0f }.toInt().coerceAtLeast(0),
                fboVramKb = arr.getOrElse(8) { 0f }.toInt().coerceAtLeast(0),
                luaHeapKb = arr.getOrElse(9) { 0f }.toInt().coerceAtLeast(0),
                triangles = arr.getOrElse(10) { 0f }.toInt().coerceAtLeast(0),
                shadowTriangles = arr.getOrElse(11) { 0f }.toInt().coerceAtLeast(0),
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

    fun deleteSave(romId: String, key: String): Boolean =
        onNativeDeleteSave(romId, key)

    fun listSaves(romId: String): List<String> =
        onNativeListSaves(romId).toList()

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
        runCatching {
            val safeMs = durationMs.coerceIn(10, 500).toLong()
            val vibrator: Vibrator? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                appContext.getSystemService(VibratorManager::class.java)?.defaultVibrator
            } else {
                @Suppress("DEPRECATION")
                appContext.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
            }
            vibrator?.vibrate(VibrationEffect.createOneShot(safeMs, VibrationEffect.DEFAULT_AMPLITUDE))
        }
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
    private fun onNativeDeleteSave(romId: String, key: String): Boolean = runCatching {
        val safeRom = romId.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val safeKey = key.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val file = File(appContext.filesDir, "saves/$safeRom/$safeKey.json")
        !file.exists() || file.delete()
    }.getOrDefault(false)

    @Suppress("unused")
    private fun onNativeListSaves(romId: String): Array<String> = runCatching {
        val safeRom = romId.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val dir = File(appContext.filesDir, "saves/$safeRom")
        if (!dir.isDirectory) return@runCatching emptyArray()
        dir.listFiles { f -> f.isFile && f.name.endsWith(".json") }
            ?.map { it.name.removeSuffix(".json") }
            ?.sorted()
            ?.toTypedArray()
            ?: emptyArray()
    }.getOrDefault(emptyArray())

    @Suppress("unused")
    private fun onNativeSetKeepScreenOn(keepOn: Boolean) {
        _keepScreenOn.value = keepOn
    }

    @Suppress("unused")
    private fun onNativeHttpRequest(requestId: Int, method: String, url: String, body: String) {
        netBridge.execute(requestId, method, url, body)
    }

    @Suppress("unused")
    private fun onNativeControlsLayout(controlsJson: String) {
        runCatching {
            val obj = org.json.JSONObject(controlsJson)
            if (!obj.optBoolean("_patch", false)) {
                _controlsLayout.value = MyRomInspector.parseControlsLayout(controlsJson)
                return@runCatching
            }

            var cur = _controlsLayout.value
            val labels = cur.buttonLabels.toMutableMap()
            val slots = cur.layoutSlots.toMutableMap()
            val customList = cur.customButtons.toMutableList()

            obj.optJSONObject("labels")?.let { lObj ->
                val keys = lObj.keys()
                while (keys.hasNext()) {
                    val k = keys.next()
                    labels[k] = lObj.optString(k)
                }
            }

            obj.optJSONObject("layout")?.let { layoutObj ->
                val keys = layoutObj.keys()
                while (keys.hasNext()) {
                    val k = keys.next()
                    val slot = layoutObj.optJSONObject(k) ?: continue
                    val prev = slots[k] ?: ControlSlotLayout()
                    val x = if (slot.has("x")) slot.optDouble("x").toFloat().coerceIn(0.03f, 0.97f) else prev.x
                    val y = if (slot.has("y")) slot.optDouble("y").toFloat().coerceIn(0.06f, 0.95f) else prev.y
                    val sz = when {
                        slot.has("size") -> slot.optDouble("size").toFloat()
                        slot.has("size_dp") -> slot.optDouble("size_dp").toFloat()
                        else -> prev.sizeDp
                    }
                    val lbl = if (slot.has("label")) slot.optString("label") else prev.label
                    val vis = if (slot.has("visible")) slot.optBoolean("visible", true) else prev.visible
                    slots[k] = ControlSlotLayout(x = x, y = y, sizeDp = sz, label = lbl, visible = vis)
                }
            }

            obj.optJSONArray("custom_buttons")?.let { customArr ->
                customList.clear()
                for (i in 0 until customArr.length()) {
                    val b = customArr.optJSONObject(i) ?: continue
                    val id = b.optString("id", "BTN_$i")
                    customList.add(
                        CustomHudButton(
                            id = id,
                            label = b.optString("label", id),
                            x = b.optDouble("x", 0.85).toFloat().coerceIn(0.05f, 0.95f),
                            y = b.optDouble("y", 0.70).toFloat().coerceIn(0.10f, 0.92f),
                            sizeDp = b.optDouble("size", 54.0).toFloat().coerceIn(48f, 92f),
                            colorHex = b.optString("color", "#2EE6A6"),
                            mask = b.optInt("mask", 1 shl (i % 16)),
                            visible = b.optBoolean("visible", true),
                        )
                    )
                }
            }

            var showDpad = if (obj.has("show_dpad")) obj.optBoolean("show_dpad", cur.showDpad) else cur.showDpad
            var showAnalog = if (obj.has("show_analog_stick")) obj.optBoolean("show_analog_stick", cur.showAnalogStick) else cur.showAnalogStick
            var showRight = if (obj.has("show_right_stick")) obj.optBoolean("show_right_stick", cur.showRightStick) else cur.showRightStick
            var showFace = if (obj.has("show_face_buttons")) obj.optBoolean("show_face_buttons", cur.showFaceButtons) else cur.showFaceButtons
            var showStartSelect = if (obj.has("show_start_select")) obj.optBoolean("show_start_select", cur.showStartSelect) else cur.showStartSelect
            val rightMode = if (obj.has("right_stick_mode")) obj.optString("right_stick_mode", cur.rightStickMode).lowercase() else cur.rightStickMode
            val rightX = if (obj.has("right_stick_x")) obj.optDouble("right_stick_x").toFloat().coerceIn(0.05f, 0.95f) else slots["right_stick"]?.x ?: cur.rightStickX
            val rightY = if (obj.has("right_stick_y")) obj.optDouble("right_stick_y").toFloat().coerceIn(0.08f, 0.94f) else slots["right_stick"]?.y ?: cur.rightStickY
            val rightSize = if (obj.has("right_stick_size")) obj.optDouble("right_stick_size").toFloat().coerceIn(72f, 180f) else slots["right_stick"]?.sizeDp ?: cur.rightStickSizeDp
            val autoHide = if (obj.has("auto_hide_on_gamepad")) obj.optBoolean("auto_hide_on_gamepad", cur.autoHideOnGamepad) else cur.autoHideOnGamepad
            val opacity = if (obj.has("opacity")) obj.optDouble("opacity").toFloat().coerceIn(0.25f, 1.0f) else cur.opacity

            obj.optJSONObject("set_visible")?.let { visObj ->
                val rawId = visObj.optString("id").trim()
                val vis = visObj.optBoolean("visible", true)
                when (rawId.lowercase()) {
                    "dpad" -> {
                        showDpad = vis
                        slots["dpad"] = (slots["dpad"] ?: ControlSlotLayout()).copy(visible = vis)
                    }
                    "left_stick", "analog_stick" -> {
                        showAnalog = vis
                        slots["left_stick"] = (slots["left_stick"] ?: ControlSlotLayout()).copy(visible = vis)
                    }
                    "right_stick" -> {
                        showRight = vis
                        slots["right_stick"] = (slots["right_stick"] ?: ControlSlotLayout()).copy(visible = vis)
                    }
                    "face_buttons" -> showFace = vis
                    "start_select" -> showStartSelect = vis
                    "a", "b", "x", "y", "start", "select" -> {
                        val key = rawId.uppercase()
                        slots[key] = (slots[key] ?: ControlSlotLayout()).copy(visible = vis)
                    }
                    else -> {
                        for (i in customList.indices) {
                            if (customList[i].id.equals(rawId, ignoreCase = true)) {
                                customList[i] = customList[i].copy(visible = vis)
                            }
                        }
                    }
                }
            }

            obj.optJSONObject("set_label")?.let { lblObj ->
                val rawId = lblObj.optString("id").trim()
                val lbl = lblObj.optString("label")
                val upper = rawId.uppercase()
                if (upper in setOf("A", "B", "X", "Y", "START", "SELECT")) {
                    labels[upper] = lbl
                    slots[upper]?.let { slots[upper] = it.copy(label = lbl) }
                } else {
                    for (i in customList.indices) {
                        if (customList[i].id.equals(rawId, ignoreCase = true)) {
                            customList[i] = customList[i].copy(label = lbl)
                        }
                    }
                }
            }

            obj.optJSONObject("add_button")?.let { b ->
                val id = b.optString("id", "BTN_${customList.size}")
                val newBtn = CustomHudButton(
                    id = id,
                    label = b.optString("label", id),
                    x = b.optDouble("x", 0.85).toFloat().coerceIn(0.05f, 0.95f),
                    y = b.optDouble("y", 0.70).toFloat().coerceIn(0.10f, 0.92f),
                    sizeDp = b.optDouble("size", 54.0).toFloat().coerceIn(48f, 92f),
                    colorHex = b.optString("color", "#2EE6A6"),
                    mask = b.optInt("mask", 1 shl (customList.size % 16)),
                    visible = b.optBoolean("visible", true),
                )
                val idx = customList.indexOfFirst { it.id.equals(id, ignoreCase = true) }
                if (idx >= 0) customList[idx] = newBtn else customList.add(newBtn)
            }

            if (obj.has("remove_button")) {
                val remId = obj.optString("remove_button").trim()
                customList.removeAll { it.id.equals(remId, ignoreCase = true) }
            }

            cur = cur.copy(
                showDpad = showDpad,
                showAnalogStick = showAnalog,
                showRightStick = showRight,
                rightStickMode = rightMode,
                rightStickX = rightX,
                rightStickY = rightY,
                rightStickSizeDp = rightSize,
                showFaceButtons = showFace,
                showStartSelect = showStartSelect,
                autoHideOnGamepad = autoHide,
                opacity = opacity,
                buttonLabels = labels,
                layoutSlots = slots,
                customButtons = customList,
            )
            _controlsLayout.value = cur
        }
    }

    @Suppress("unused")
    private fun onNativeOverlayConfig(overlayJson: String) {
        runCatching {
            val obj = org.json.JSONObject(overlayJson)
            val prev = _overlayConfig.value
            val showStats = if (obj.has("show_stats")) obj.optBoolean("show_stats", prev.showStats) else prev.showStats
            val rawCorner = if (obj.has("stats_corner")) {
                obj.optString("stats_corner", prev.statsCorner).lowercase()
            } else {
                if (showStats && prev.statsCorner == "hidden") "top_left" else prev.statsCorner
            }
            val safeCorner = if (rawCorner in setOf("top_left", "top_right", "hidden")) rawCorner else "top_left"
            val safeArea = if (obj.has("safe_area_padding")) obj.optBoolean("safe_area_padding", prev.safeAreaPadding) else prev.safeAreaPadding
            _overlayConfig.value = OverlayHudConfig(
                showStats = showStats,
                statsCorner = safeCorner,
                safeAreaPadding = safeArea,
            )
        }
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
                        "gold", "day", "time", "season", "tool", "weather", "location",
                        "position", "compact", "scale", "alpha", "theme"
                    )
                    val extra = linkedMapOf<String, String>()
                    val keys = obj.keys()
                    while (keys.hasNext()) {
                        val k = keys.next()
                        if (k !in knownKeys && !obj.isNull(k)) {
                            extra[k] = obj.opt(k)?.toString().orEmpty()
                        }
                    }
                    val pos = obj.optString("position", "top_center").lowercase().ifBlank { "top_center" }
                    val theme = obj.optString("theme", "dark").lowercase().ifBlank { "dark" }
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
                        position = pos,
                        compact = obj.optBoolean("compact", false),
                        scale = obj.optDouble("scale", 1.0).toFloat().coerceIn(0.6f, 1.6f),
                        alpha = obj.optDouble("alpha", 0.86).toFloat().coerceIn(0.2f, 1.0f),
                        theme = theme,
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
            "screen_clear" -> {
                _declarativeScreen.value = null
            }
            "screen_set" -> {
                runCatching {
                    val obj = org.json.JSONObject(json)
                    _declarativeScreen.value = parseDeclarativeNode(obj)
                }
            }
            "screen_patch" -> {
                runCatching {
                    val obj = org.json.JSONObject(json)
                    val id = obj.optString("id").trim()
                    val props = obj.optJSONObject("props")
                    val cur = _declarativeScreen.value
                    if (cur != null && id.isNotBlank() && props != null) {
                        _declarativeScreen.value = patchDeclarativeNode(cur, id, props)
                    }
                }
            }
            "screen_remove" -> {
                runCatching {
                    val obj = org.json.JSONObject(json)
                    val id = obj.optString("id").trim()
                    val cur = _declarativeScreen.value
                    if (cur != null && id.isNotBlank()) {
                        _declarativeScreen.value = removeDeclarativeNode(cur, id)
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
    private external fun nativeSendUiEvent(id: String, event: String, value: String)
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
