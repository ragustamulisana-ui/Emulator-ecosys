package com.vendor.myapp

object GameButtonMask {
    const val A = 1 shl 0
    const val B = 1 shl 1
    const val X = 1 shl 2
    const val Y = 1 shl 3
    const val UP = 1 shl 4
    const val DOWN = 1 shl 5
    const val LEFT = 1 shl 6
    const val RIGHT = 1 shl 7
    const val L1 = 1 shl 8
    const val R1 = 1 shl 9
    const val START = 1 shl 10
    const val SELECT = 1 shl 11
}

data class MyRomHeaderInfo(
    val magic: String,
    val version: Int,
    val flags: Int,
    val entryCount: Int,
    val tocOffset: Long,
    val tocSize: Long,
    val dataOffset: Long,
    val romSize: Long,
    val romIdCrc32: Long,
    val headerCrc32: Long,
    val entries: List<MyRomTocEntry>,
)

data class MyRomTocEntry(
    val hash64: Long,
    val offset: Long,
    val compressedSize: Long,
    val rawSize: Long,
    val compression: Int,
    val assetType: Int,
    val path: String,
) {
    val compressionLabel: String
        get() = when (compression) {
            0 -> "RAW"
            1 -> "LZ4"
            else -> "UNK($compression)"
        }

    val typeLabel: String
        get() = when (assetType) {
            1 -> "LUA"
            2 -> "JSON"
            3 -> "GLB"
            4 -> "KTX"
            5 -> "IMG"
            6 -> "AUDIO"
            7 -> "SHDR"
            else -> "BIN"
        }
}

data class CustomHudButton(
    val id: String,
    val label: String,
    val x: Float,         // normalized 0.0..1.0 across safeDrawing width
    val y: Float,         // normalized 0.0..1.0 across safeDrawing height
    val sizeDp: Float = 54f,
    val colorHex: String = "#2EE6A6",
    val mask: Int = GameButtonMask.A,
    val visible: Boolean = true,
)

data class ControlSlotLayout(
    val x: Float? = null,         // normalized 0.0..1.0 across safeDrawing width
    val y: Float? = null,         // normalized 0.0..1.0 across safeDrawing height
    val sizeDp: Float? = null,
    val label: String? = null,
    val visible: Boolean = true,
)

data class OverlayHudConfig(
    val showStats: Boolean = true,
    val statsCorner: String = "top_left", // "top_left" | "top_right" | "hidden"
    val safeAreaPadding: Boolean = true,
)

data class VirtualControlsLayout(
    val showDpad: Boolean = true,
    val showAnalogStick: Boolean = false,
    val showRightStick: Boolean = false,
    val rightStickMode: String = "analog", // "analog" | "trackpad"
    val rightStickX: Float? = null,
    val rightStickY: Float? = null,
    val rightStickSizeDp: Float = 112f,
    val showFaceButtons: Boolean = true,
    val showStartSelect: Boolean = true,
    val autoHideOnGamepad: Boolean = false,
    val opacity: Float = 0.78f,
    val buttonLabels: Map<String, String> = mapOf(
        "A" to "A",
        "B" to "B",
        "X" to "X",
        "Y" to "Y",
        "START" to "START",
        "SELECT" to "SELECT",
    ),
    val layoutSlots: Map<String, ControlSlotLayout> = emptyMap(),
    val customButtons: List<CustomHudButton> = emptyList(),
)

data class EngineTelemetry(
    val fps: Float = 0f,
    val memoryKb: Int = 0,
    val drawCalls: Int = 0,
    val instances: Int = 0,
    val internalWidth: Int = 960,
    val internalHeight: Int = 540,
    val texVramKb: Int = 0,
    val meshVramKb: Int = 0,
    val fboVramKb: Int = 0,
    val luaHeapKb: Int = 0,
    val triangles: Int = 0,
    val shadowTriangles: Int = 0,
)

data class NativeHudState(
    val energy: Float? = null,
    val maxEnergy: Float = 100f,
    val hp: Float? = null,
    val maxHp: Float = 100f,
    val gold: Int? = null,
    val day: Int? = null,
    val time: String? = null,
    val season: String? = null,
    val tool: String? = null,
    val weather: String? = null,
    val location: String? = null,
    val position: String = "top_center",
    val compact: Boolean = false,
    val scale: Float = 1f,
    val alpha: Float = 0.86f,
    val theme: String = "dark",
    val extra: Map<String, String> = emptyMap(),
)

data class NativeToastState(
    val id: Long,
    val text: String,
    val durationMs: Long,
)

data class NativeDialogState(
    val speaker: String,
    val text: String,
    val portraitPath: String = "",
    val hint: String = "",
)
