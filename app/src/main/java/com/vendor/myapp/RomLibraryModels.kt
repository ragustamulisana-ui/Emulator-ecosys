package com.vendor.myapp

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

data class SavedRomItem(
    val id: String,
    val title: String,
    val romId: String,
    val path: String,
    val isDevMode: Boolean,
    val sizeBytes: Long,
    val entryCount: Int,
    val resolution: String,
    val coverPath: String = "",
    val lastPlayedMs: Long = 0L,
    val addedAtMs: Long = System.currentTimeMillis(),
)

data class EngineSettings(
    val showVirtualGamepad: Boolean = true,
    val showTelemetryHud: Boolean = true,
    val hapticsEnabled: Boolean = true,
    val autoCopyErrorNote: Boolean = false,
)

/**
 * Lightweight local store for the vendor ROM Library and player preferences.
 * Kept strictly in SharedPreferences JSON with zero broad storage permissions.
 */
object RomLibraryStore {
    private const val PREFS_NAME = "myrom_engine_library_v1"
    private const val KEY_ROMS = "saved_roms_json"
    private const val KEY_SETTINGS = "engine_settings_json"

    fun loadRoms(context: Context): List<SavedRomItem> {
        val raw = prefs(context).getString(KEY_ROMS, null) ?: return emptyList()
        return runCatching {
            val arr = JSONArray(raw)
            buildList(arr.length()) {
                for (i in 0 until arr.length()) {
                    val o = arr.optJSONObject(i) ?: continue
                    val path = o.optString("path", "")
                    if (path.isBlank() || !File(path).exists()) continue
                    add(
                        SavedRomItem(
                            id = o.optString("id", path),
                            title = o.optString("title", File(path).nameWithoutExtension),
                            romId = o.optString("rom_id", ""),
                            path = path,
                            isDevMode = o.optBoolean("is_dev_mode", false),
                            sizeBytes = o.optLong("size_bytes", 0L),
                            entryCount = o.optInt("entry_count", 0),
                            resolution = o.optString("resolution", "960x540"),
                            coverPath = o.optString("cover_path", ""),
                            lastPlayedMs = o.optLong("last_played_ms", 0L),
                            addedAtMs = o.optLong("added_at_ms", 0L),
                        )
                    )
                }
            }
        }.getOrDefault(emptyList())
    }

    fun saveRoms(context: Context, items: List<SavedRomItem>) {
        val arr = JSONArray()
        items.forEach { item ->
            arr.put(
                JSONObject().apply {
                    put("id", item.id)
                    put("title", item.title)
                    put("rom_id", item.romId)
                    put("path", item.path)
                    put("is_dev_mode", item.isDevMode)
                    put("size_bytes", item.sizeBytes)
                    put("entry_count", item.entryCount)
                    put("resolution", item.resolution)
                    put("cover_path", item.coverPath)
                    put("last_played_ms", item.lastPlayedMs)
                    put("added_at_ms", item.addedAtMs)
                }
            )
        }
        prefs(context).edit().putString(KEY_ROMS, arr.toString()).apply()
    }

    fun upsertRom(context: Context, item: SavedRomItem): List<SavedRomItem> {
        val existing = loadRoms(context).filterNot { it.path == item.path }
        val updated = listOf(item) + existing
        saveRoms(context, updated)
        return updated
    }

    fun markPlayed(context: Context, path: String): List<SavedRomItem> {
        val now = System.currentTimeMillis()
        val updated = loadRoms(context).map {
            if (it.path == path) it.copy(lastPlayedMs = now) else it
        }.sortedByDescending { maxOf(it.lastPlayedMs, it.addedAtMs) }
        saveRoms(context, updated)
        return updated
    }

    fun removeRom(context: Context, item: SavedRomItem, deleteFile: Boolean = false): List<SavedRomItem> {
        val updated = loadRoms(context).filterNot { it.path == item.path }
        saveRoms(context, updated)
        if (item.coverPath.isNotBlank()) {
            runCatching {
                val cf = File(item.coverPath)
                val coversDir = File(context.filesDir, "rom_covers").canonicalPath
                if (cf.exists() && cf.isFile && cf.canonicalPath.startsWith(coversDir)) {
                    cf.delete()
                }
            }
        }
        if (deleteFile) {
            runCatching {
                val f = File(item.path)
                val romsDir = File(context.filesDir, "roms").canonicalPath
                if (f.exists() && f.isFile && f.canonicalPath.startsWith(romsDir)) {
                    f.delete()
                }
            }
        }
        return updated
    }

    fun loadSettings(context: Context): EngineSettings {
        val raw = prefs(context).getString(KEY_SETTINGS, null) ?: return EngineSettings()
        return runCatching {
            val o = JSONObject(raw)
            EngineSettings(
                showVirtualGamepad = o.optBoolean("show_virtual_gamepad", true),
                showTelemetryHud = o.optBoolean("show_telemetry_hud", true),
                hapticsEnabled = o.optBoolean("haptics_enabled", true),
                autoCopyErrorNote = o.optBoolean("auto_copy_error_note", false),
            )
        }.getOrDefault(EngineSettings())
    }

    fun saveSettings(context: Context, settings: EngineSettings) {
        val obj = JSONObject().apply {
            put("show_virtual_gamepad", settings.showVirtualGamepad)
            put("show_telemetry_hud", settings.showTelemetryHud)
            put("haptics_enabled", settings.hapticsEnabled)
            put("auto_copy_error_note", settings.autoCopyErrorNote)
        }
        prefs(context).edit().putString(KEY_SETTINGS, obj.toString()).apply()
    }

    private fun prefs(context: Context) =
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
}
